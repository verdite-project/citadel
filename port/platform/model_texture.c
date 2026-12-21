/* Static model textures, read directly from the game file. A TTIX entry (game/texture.h) references
   the linear image and CLUT in two transfer records. Only the original tightly packed layouts are accepted.
   The texture table and the file can move between building the draw and running its chain. Keep only RGBA. */
#include "port/model_texture.h"

#include <stdlib.h>
#include <string.h>

#define SLOTS 256u /* texture.c: tex_slots */
#define ENTRY_SIZE 80u
#define TTIX_HEADER 16u
#define UPLOAD_HEADER 128u

typedef struct Image {
    PortModelTexture texture;
    struct Image *next;
    uint64_t frame;
    uint32_t pixels[];
} Image;

static Image *slots[SLOTS], *retired;
static uint64_t frame;

static uint32_t word(const uint8_t *data) {
    uint32_t value;
    memcpy(&value, data, sizeof(value));
    return value;
}

/* A TTIX level or palette: the transfer starts at the origin, has one IMAGE payload, and is already
   in the texture's format. Reject split, truncated, or differently sized transfers. */
static const uint8_t *pixels(const uint8_t *table, size_t size, uint32_t offset, uint32_t w, uint32_t h,
                             uint32_t bits) {
    uint32_t qwords = (w * h * bits + 127u) / 128u;

    if (!offset || offset > size || qwords >= 0x8000 || size - offset < UPLOAD_HEADER + 16u * qwords) {
        return NULL;
    }
    const uint8_t *p = table + offset;
    if (word(p) >> 16 != 0x6000 || (word(p) & 0xFFFFu) < 7u + qwords ||
        word(p + 28) >> 16 != 0x5100 || (word(p + 28) & 0xFFFFu) < 6u + qwords ||
        word(p + 32) != 4 || word(p + 36) != 0x10000000 || word(p + 40) != 0xE ||
        word(p + 56) != 0x3F || word(p + 64) || word(p + 68) || word(p + 72) != 0x51 ||
        word(p + 80) != w || word(p + 84) != h || word(p + 88) != 0x52 ||
        word(p + 96) || word(p + 104) != 0x53 || (word(p + 112) & 0x7FFFu) != qwords ||
        word(p + 116) != 0x08000000) {
        return NULL;
    }
    return p + UPLOAD_HEADER;
}

static uint64_t image_key(const Image *image) {
    const PortModelTexture *t = &image->texture;
    uint64_t h = 0xCBF29CE484222325ull ^ ((uint64_t)t->width << 32) ^ t->height;

    for (size_t i = 0; i < t->width * t->height; i++) {
        h = (h ^ image->pixels[i]) * 0x100000001B3ull;
        h ^= h >> 29;
    }
    return h ^ (h >> 32);
}

static Image *decode(const uint8_t *table, size_t bytes, uint32_t index, uint64_t tex0) {
    if (!table || bytes < TTIX_HEADER || word(table) != 0x58495454u) {
        return NULL;
    }
    uint32_t size = word(table + 4), count = word(table + 8);
    if (size > bytes || size < TTIX_HEADER || count > (size - TTIX_HEADER) / ENTRY_SIZE || index >= count) {
        return NULL;
    }
    const uint8_t *entry = table + TTIX_HEADER + ENTRY_SIZE * index;
    uint32_t width = 1u << ((tex0 >> 26) & 15u), height = 1u << ((tex0 >> 30) & 15u);
    uint32_t psm = (tex0 >> 20) & 63u;
    uint32_t bits = psm == 0x13 ? 8 : psm == 0x14 ? 4 : 32;
    if (width > 1024 || height > 1024 || (psm != 0 && bits == 32) || ((word(entry + 44) >> 24) & 63u) != psm) {
        return NULL;
    }
    const uint8_t *src = pixels(table, size, word(entry + 8), width, height, bits);
    if (!src) {
        return NULL;
    }
    const uint8_t *palette = NULL;
    if (bits != 32) {
        /* CPSM32, CSM1, CSA zero. In particular, a 16-bit CLUT needs the GS TEXA state. */
        if (((tex0 >> 51) & 0x3FFu) || ((word(entry + 52) >> 24) & 63u)) {
            return NULL;
        }
        palette = pixels(table, size, word(entry + 36), bits == 8 ? 16 : 8, bits == 8 ? 16 : 2, 32);
        if (!palette) {
            return NULL;
        }
    }
    size_t n = (size_t)width * height;
    Image *out = malloc(sizeof(*out) + n * sizeof(*out->pixels));
    if (!out) {
        return NULL;
    }
    out->texture = (PortModelTexture){0, tex0, width, height, out->pixels};
    if (bits == 32) {
        memcpy(out->pixels, src, n * sizeof(*out->pixels));
    } else {
        uint32_t colours[256];
        for (uint32_t i = 0; i < (1u << bits); i++) {
            /* CSM1 lays indices 8..15 below 0..7, 16..23 beside them. A 4-bit CLUT has just two rows. */
            uint32_t at = bits == 4 ? i : (i & ~24u) | ((i & 8u) << 1) | ((i & 16u) >> 1);
            colours[i] = word(palette + at * 4);
        }
        for (size_t i = 0; i < n; i++) {
            uint32_t ci = bits == 8 ? src[i] : (src[i / 2] >> (4 * (i & 1))) & 15u;
            out->pixels[i] = colours[ci];
        }
    }
    out->texture.key = image_key(out);
    return out;
}

const PortModelTexture *port_model_texture(uint32_t slot, const void *table, size_t bytes, uint32_t index, uint64_t tex0) {
    if (slot >= SLOTS) {
        return NULL;
    }
    Image *image = slots[slot];
    if (!image) {
        image = slots[slot] = decode(table, bytes, index, tex0);
        if (!image) {
            return NULL;
        }
    }
    image->frame = frame;
    return &image->texture;
}

void port_model_texture_replace(uint32_t slot) {
    if (slot < SLOTS && slots[slot]) {
        Image *old = slots[slot];
        slots[slot] = NULL;
        old->frame = frame;
        old->next = retired;
        retired = old;
    }
}

void port_model_texture_frame(void) {
    frame++;
    Image **link = &retired;
    while (*link) {
        Image *old = *link;
        if (frame - old->frame > 2) {
            *link = old->next;
            free(old);
        } else {
            link = &old->next;
        }
    }
    if (frame % 60 == 0) {
        for (uint32_t i = 0; i < SLOTS; i++) {
            if (slots[i] && frame - slots[i]->frame > 600) {
                free(slots[i]);
                slots[i] = NULL;
            }
        }
    }
}

void port_model_texture_clear(void) {
    for (uint32_t i = 0; i < SLOTS; i++) {
        free(slots[i]);
        slots[i] = NULL;
    }
    while (retired) {
        Image *old = retired;
        retired = old->next;
        free(old);
    }
    frame = 0;
}
