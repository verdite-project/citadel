/* Static model textures, read directly from the game file. A TTIX entry (game/texture.h) references
   the linear image and CLUT in two transfer records. Only the original tightly packed layouts are accepted.
   The texture table and the file can move between building the draw and running its chain. Keep only RGBA. */
#include "port/model_texture.h"
#include "draw_state.h"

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

static Image *slots[SLOTS], *retired, *animation, *light_maps;
static uint32_t animation_slot;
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
    /* The effect named A_NULL is a one-pixel placeholder. The file deliberately supplies neither
       image data nor palette. Its particles modulate by zero. Give it an explicit transparent texel. */
    if (width == 1 && height == 1 && bits == 4 && !word(entry + 36) && !memcmp(entry, "A_NULL\0", 8)) {
        Image *empty = calloc(1, sizeof(*empty) + sizeof(uint32_t));
        if (empty) {
            empty->texture = (PortModelTexture){0, tex0, 1, 1, empty->pixels, PORT_TEXTURE_EMPTY};
            empty->texture.key = image_key(empty);
        }
        return empty;
    }
    const uint8_t *src = pixels(table, size, word(entry + 8), width, height, bits);
    if (!src) {
        return NULL;
    }
    const uint8_t *palette = NULL;
    if (bits != 32) {
        /* The game's RGB555 palettes use TCC=RGB and never sample TEXA. Keep alpha-bearing
           16-bit palettes on the compatibility path. */
        uint32_t cpsm = (uint32_t)(tex0 >> 51) & 15u;
        if (((tex0 >> 55) & 63u) || ((word(entry + 52) >> 24) & 63u) != cpsm ||
            (cpsm != 0 && (cpsm != 2 || ((tex0 >> 34) & 1u)))) {
            return NULL;
        }
        palette = pixels(table, size, word(entry + 36), bits == 8 ? 16 : 8, bits == 8 ? 16 : 2, cpsm ? 16 : 32);
        if (!palette) {
            return NULL;
        }
    }
    size_t n = (size_t)width * height;
    Image *out = malloc(sizeof(*out) + n * sizeof(*out->pixels));
    if (!out) {
        return NULL;
    }
    out->texture = (PortModelTexture){0, tex0, width, height, out->pixels, PORT_TEXTURE_FILE};
    if (bits == 32) {
        memcpy(out->pixels, src, n * sizeof(*out->pixels));
    } else {
        uint32_t colours[256];
        for (uint32_t i = 0; i < (1u << bits); i++) {
            /* CSM1 lays indices 8..15 below 0..7, 16..23 beside them. A 4-bit CLUT has just two rows. */
            uint32_t at = bits == 4 ? i : (i & ~24u) | ((i & 8u) << 1) | ((i & 16u) >> 1);
            if (((tex0 >> 51) & 15u) == 2) {
                uint16_t c;
                memcpy(&c, palette + at * 2, sizeof(c));
                colours[i] = 0x80000000u | ((c & 31u) << 3) | ((c & 992u) << 6) | ((c & 31744u) << 9);
                out->texture.kind = PORT_TEXTURE_PALETTE16;
            } else {
                colours[i] = word(palette + at * 4);
            }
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

const PortModelTexture *port_model_texture_resident(uint32_t slot) {
    Image *p = slot < SLOTS ? slots[slot] : NULL;
    return p && p->frame == frame && p->texture.kind == PORT_TEXTURE_ANIMATED ? &p->texture : NULL;
}

/* Copy the 16x16 image out of the game's double-buffered light cache. */
const PortModelTexture *port_model_light_map(const uint32_t *rgba) {
    if (!rgba) {
        return NULL;
    }
    for (Image *p = light_maps; p; p = p->next) {
        if (!memcmp(p->pixels, rgba, 256 * sizeof(*rgba))) {
            p->frame = frame;
            return &p->texture;
        }
    }
    Image *p = malloc(sizeof(*p) + 256 * sizeof(*rgba));
    if (!p) {
        return NULL;
    }
    memcpy(p->pixels, rgba, 256 * sizeof(*rgba));
    p->texture = (PortModelTexture){0, 0x510004000ull, 16, 16, p->pixels, PORT_TEXTURE_LIGHT_MAP};
    p->texture.key = image_key(p);
    p->frame = frame;
    p->next = light_maps;
    light_maps = p;
    return &p->texture;
}

void port_texture_animation_begin(uint32_t slot, uint64_t tex0, uint32_t width, uint32_t height) {
    free(animation);
    animation = NULL;
    port_model_texture_replace(slot);
    if (slot >= SLOTS || !width || !height || width > 1024 || height > 1024) {
        return;
    }
    animation_slot = slot;
    animation = calloc(1, sizeof(*animation) + width * height * sizeof(uint32_t));
    if (animation) {
        animation->texture = (PortModelTexture){0, tex0, width, height, animation->pixels, PORT_TEXTURE_ANIMATED};
        animation->frame = frame;
    }
}

static int component(uint32_t rgba, int lane) {
    return (rgba >> (8 * lane)) & 255u;
}

static uint32_t saturate(int v) {
    return v < 0 ? 0 : v > 255 ? 255 : (uint32_t)v;
}

/* TexAnim_DrawFrame emits one rectangle, or a 4x4 grid for a wave. The game supplies
   each scroll and wave offset, already applied to the rectangle's source coordinates. */
void port_texture_animation_rect(const PortTextureLayer *layer, int x0, int y0, int x1, int y1,
                                 int u0, int v0, int u1, int v1) {
    if (!animation) {
        return;
    }
    const PortModelTexture *src = layer->source;
    if (!src || !src->rgba || !src->width || !src->height || x0 < 0 || y0 < 0 || x1 <= x0 || y1 <= y0 ||
        (uint32_t)x1 > animation->texture.width || (uint32_t)y1 > animation->texture.height ||
        layer->a > 2 || layer->b > 2 || layer->c > 2 || layer->d > 2 || ((src->tex0 >> 35) & 3u)) {
        free(animation);
        animation = NULL;
        return;
    }
    const uint32_t mx = src->width - 1, my = src->height - 1;
    const int offset = layer->linear ? 8 : 0;
    const int tcc = (int)(src->tex0 >> 34) & 1;
    const int du = (u1 & 0x3FFF) - (u0 & 0x3FFF), dv = (v1 & 0x3FFF) - (v0 & 0x3FFF);
    for (int y = y0; y < y1; y++) {
        int v = (v0 & 0x3FFF) - offset + (y - y0) * dv / (y1 - y0);
        uint32_t row = ((uint32_t)(v >> 4) & my) * src->width;
        uint32_t next = ((uint32_t)((v >> 4) + 1) & my) * src->width;
        for (int x = x0; x < x1; x++) {
            int u = (u0 & 0x3FFF) - offset + (x - x0) * du / (x1 - x0);
            uint32_t col = (uint32_t)(u >> 4) & mx, right = (col + 1) & mx;
            int fx = u & 15, fy = v & 15;
            uint32_t *dst = &animation->pixels[(size_t)y * animation->texture.width + x];
            uint32_t colour = 0;
            for (int lane = 3; lane >= 0; lane--) {
                int texel = component(src->rgba[row + col], lane);
                if (layer->linear) {
                    int a = texel * (16 - fx) + component(src->rgba[row + right], lane) * fx;
                    int b = component(src->rgba[next + col], lane) * (16 - fx) + component(src->rgba[next + right], lane) * fx;
                    texel = (a * (16 - fy) + b * fy) / 256;
                }
                int f = component(layer->colour, lane);
                if (lane != 3 || tcc) {
                    f = (int)saturate(texel * f / 128);
                }
                if (lane != 3 && layer->blend && (!layer->pabe || (colour >> 31))) {
                    int values[] = {f, component(*dst, lane), 0};
                    int factor[] = {component(colour, 3), component(*dst, 3), layer->fix};
                    f = values[layer->d] + (((values[layer->a] - values[layer->b]) * factor[layer->c]) >> 7);
                }
                colour |= saturate(f) << (8 * lane);
            }
            *dst = colour;
        }
    }
}

int port_texture_animation_end(void) {
    if (!animation) {
        return 0;
    }
    animation->texture.key = image_key(animation);
    slots[animation_slot] = animation;
    animation = NULL;
    return 1;
}

static void release_old(Image **link, int all) {
    while (*link) {
        Image *old = *link;
        if (all || frame - old->frame > 2) {
            *link = old->next;
            free(old);
        } else {
            link = &old->next;
        }
    }
}

void port_model_texture_frame(void) {
    frame++;
    release_old(&retired, 0);
    release_old(&light_maps, 0);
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
    release_old(&retired, 1);
    release_old(&light_maps, 1);
    free(animation);
    animation = NULL;
    frame = 0;
}

/* An image is named once per state, even when hundreds of batches share
   it. A file still installed in the game's table is decoded from restored
   game memory. The animation system frees its slots before sending the
   layer chain, so keep the pending composite, light map or displaced file
   image until the same lifetime boundary as an ordinary retired image. */
int port_pending_image(PendingDrawState *s, const PortModelTexture **ref) {
    PortStateIo *io = s->io;
    uint32_t index = UINT32_MAX;
    if (!io->loading && *ref) {
        for (index = 0; index < s->count && s->images[index] != *ref; ++index) {}
    }
    PORT_STATE(io, index);
    if (index == UINT32_MAX) {
        if (io->loading) *ref = NULL;
        return 1;
    }
    if (index < s->count) {
        if (io->loading) *ref = s->images[index];
        return 1;
    }
    if (index != s->count) return 0;
    if (s->count == s->capacity) {
        uint32_t capacity = s->capacity ? s->capacity * 2 : 64;
        const PortModelTexture **images = realloc(s->images, capacity * sizeof(*images));
        if (!images) return 0;
        s->images = images;
        s->capacity = capacity;
    }

    uint32_t slot = SLOTS;
    uint64_t key = io->loading ? 0 : (*ref)->key;
    if (!io->loading && (*ref)->kind != PORT_TEXTURE_ANIMATED && (*ref)->kind != PORT_TEXTURE_LIGHT_MAP) {
        for (uint32_t i = 0; i < SLOTS; ++i) {
            if (slots[i] && *ref == &slots[i]->texture) {
                slot = i;
                break;
            }
        }
    }
    PORT_STATE(io, key);
    PORT_STATE(io, slot);
    if (slot < SLOTS) {
        if (io->loading) {
            const PortModelTexture *t = s->file_slot ? s->file_slot(slot) : NULL;
            *ref = t && t->key == key ? t : NULL;
            if (!*ref) s->missing = 1;
        }
    } else if (slot == SLOTS) {
        PortModelTexture t = io->loading ? (PortModelTexture){0} : **ref;
        PORT_STATE(io, t.tex0);
        PORT_STATE(io, t.width);
        PORT_STATE(io, t.height);
        PORT_STATE(io, t.kind);
        if (!t.width || !t.height || t.width > 1024 || t.height > 1024) return 0;
        size_t bytes = (size_t)t.width * t.height * 4;
        if (io->loading) {
            Image *image = malloc(sizeof(*image) + bytes);
            if (!image) return 0;
            image->texture = t;
            image->texture.key = key;
            image->texture.rgba = image->pixels;
            image->frame = frame;
            image->next = retired;
            retired = image;
            port_state_bytes(io, image->pixels, bytes);
            *ref = &image->texture;
        } else {
            port_state_bytes(io, (void *)t.rgba, bytes);
        }
    } else {
        return 0;
    }
    s->images[s->count++] = *ref;
    return 1;
}
