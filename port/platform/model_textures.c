/* A model's texture decoded once from the game's file (port/include/port/model_textures.h).

   A level's or a palette's chain, as the game's files hold it (the walk and the 28 areas' starts, 2026-12-13): a DMA
   tag whose quadwords follow it, VIF NOPs in its upper half and a qword of VIF codes (NOPs, DIRECT last), then
   DIRECT's GIF data: an A+D packet (a dummy register where BITBLTBUF was: Tex_Upload sends that itself, TRXPOS,
   TRXREG, TRXDIR) and an IMAGE packet with the texels. Anything else (another layout, a transfer not to 0,0, too few
   texels) and the texture is not decoded (counted).

   One thread: the game's. */
#include "port/model_textures.h"

#include <stdlib.h>
#include <string.h>

#define SWEEP_EVERY 60 /* frames between looks for decodes to drop */
#define MET_MOST 1024  /* textures found by where they are in one frame (more are hashed each time) */

#define GS_PSMCT32 0x00u
#define GS_PSMT8 0x13u
#define GS_PSMT4 0x14u
#define GS_TRXPOS 0x51u
#define GS_TRXREG 0x52u
#define GIF_A_D 0xEu
#define GIF_PACKED 0u
#define GIF_IMAGE 2u
#define VIF_DIRECT 0x50u
#define VIF_DIRECTHL 0x51u

static uint32_t field(uint64_t v, uint32_t lo, uint32_t bits) {
    return (uint32_t)(v >> lo) & ((1u << bits) - 1u);
}

static uint64_t qword_half(const uint8_t *q, uint32_t half) {
    uint64_t v;

    memcpy(&v, q + 8 * half, 8);
    return v;
}

static uint32_t read_word(const uint8_t *p) {
    uint32_t v;

    memcpy(&v, p, 4);
    return v;
}

/* ---- A chain ------------------------------------------------------------------------------------------------ */

/* What one chain sends: the transfer's rectangle and its texels */
typedef struct Transfer {
    uint32_t width, height;  /* TRXREG's RRW, RRH */
    const uint8_t *data;     /* the IMAGE packet's */
    uint32_t bytes;
    uint32_t chain_bytes;    /* the whole chain's, its tag included (what is hashed) */
} Transfer;

/* the chain at `chain` read; 0 when it is not one this reads */
static int read_chain(const uint8_t *chain, Transfer *out) {
    uint32_t qwc = (uint32_t)qword_half(chain, 0) & 0xFFFFu;
    uint32_t at = 1; /* in qwords from the tag: where the GIF data begins */
    uint32_t direct = 0;
    uint32_t end;
    uint32_t pos_x = 0, pos_y = 0;
    int has_size = 0;

    memset(out, 0, sizeof(*out));
    /* the VIF codes: the tag's upper half, then (as the game's files have it) a whole qword of them before the data,
       DIRECT last; any but NOPs and that DIRECT, and it is not one this reads */
    for (uint32_t i = 2; i < 8 && direct == 0; i++) {
        uint32_t vif = read_word(chain + 4 * i);

        if ((vif >> 24) == VIF_DIRECT || (vif >> 24) == VIF_DIRECTHL) {
            if (i % 4 != 3) {
                return 0;
            }
            direct = vif & 0xFFFFu;
            at = i / 4 + 1;
        } else if (vif != 0) {
            return 0;
        }
    }
    end = at + direct; /* (the DIRECT's GIF data; VIF codes may follow, to the tag's end) */
    if (direct == 0 || end > 1 + qwc) {
        return 0;
    }
    while (at < end) {
        uint64_t gif = qword_half(chain + 16 * at, 0);
        uint64_t regs = qword_half(chain + 16 * at, 1);
        uint32_t nloop = field(gif, 0, 15);
        uint32_t flg = field(gif, 58, 2);
        uint32_t nreg = field(gif, 60, 4);

        at++;
        if (nloop == 0) {
            /* (an empty tag: the palettes' packets end with one) */
        } else if (flg == GIF_PACKED && nreg == 1 && (regs & 0xFu) == GIF_A_D) {
            if (at + nloop > end) {
                return 0;
            }
            for (uint32_t i = 0; i < nloop; i++, at++) {
                uint64_t data = qword_half(chain + 16 * at, 0);
                uint32_t reg = (uint32_t)qword_half(chain + 16 * at, 1) & 0xFFu;

                if (reg == GS_TRXPOS) {
                    pos_x = field(data, 32, 11);
                    pos_y = field(data, 48, 11);
                } else if (reg == GS_TRXREG) {
                    out->width = field(data, 0, 12);
                    out->height = field(data, 32, 12);
                    has_size = 1;
                }
            }
        } else if (flg == GIF_IMAGE) {
            if (at + nloop > end) {
                return 0;
            }
            out->data = chain + 16 * at;
            out->bytes = nloop * 16;
            at += nloop;
        } else {
            return 0;
        }
        if (field(gif, 15, 1)) {
            break; /* (EOP: what follows is not the GS's) */
        }
    }
    out->chain_bytes = 16 * (1 + qwc);
    return has_size && pos_x == 0 && pos_y == 0 && out->data != NULL;
}

/* ---- The texels ---------------------------------------------------------------------------------------------- */

typedef struct Format {
    uint32_t psm, width, height; /* level 0's */
    uint32_t cpsm, csm, csa;
} Format;

static Format format_of(uint64_t tex0) {
    Format f;

    f.psm = field(tex0, 20, 6);
    f.width = 1u << field(tex0, 26, 4);
    f.height = 1u << field(tex0, 30, 4);
    f.cpsm = field(tex0, 51, 4);
    f.csm = field(tex0, 55, 1);
    f.csa = field(tex0, 56, 5);
    return f;
}

static int decodes(const PortDrawTexture *t, const Format *f) {
    int palette = f->psm == GS_PSMT8 || f->psm == GS_PSMT4;

    if (t->table_sent == NULL || t->level_offset[0] == 0 || t->image_psm != f->psm || f->width > 1024 ||
        f->height > 1024) {
        return 0;
    }
    if (!palette) {
        return f->psm == GS_PSMCT32;
    }
    /* (an 8-bit palette's CSA moves it within the CLUT, which the swap below does not follow) */
    return t->palette_offset != 0 && t->palette_psm == GS_PSMCT32 && f->cpsm == GS_PSMCT32 && f->csm == 0 &&
           (f->psm == GS_PSMT4 || f->csa == 0);
}

/* the palette's 256 colours as the CLUT holds them (CSM1: an 8-bit palette's entries 8-15 and 16-23 of each 32
   swapped); 0 when its chain is not one this reads */
static int read_palette(const uint8_t *chain, uint32_t *clut) {
    Transfer p;
    uint32_t count;

    if (!read_chain(chain, &p)) {
        return 0;
    }
    count = p.width * p.height;
    if (count > 256 || (size_t)count * 4 > p.bytes) {
        return 0;
    }
    memset(clut, 0, 256 * sizeof(*clut));
    for (uint32_t i = 0; i < count; i++) {
        uint32_t entry = count == 256 ? (i & 0xE7u) | ((i & 0x08u) << 1) | ((i & 0x10u) >> 1) : i;

        clut[entry] = read_word(p.data + 4 * i);
    }
    return 1;
}

/* one level's texels (width by height) from its chain; 0 when they are not all there */
static int read_level(const uint8_t *chain, const Format *f, const uint32_t *clut, uint32_t width, uint32_t height,
                      uint32_t *out) {
    Transfer l;
    uint32_t bits = f->psm == GS_PSMT4 ? 4 : f->psm == GS_PSMT8 ? 8 : 32;

    if (!read_chain(chain, &l) || l.width == 0 || l.height == 0 ||
        ((uint64_t)l.width * l.height * bits + 7) / 8 > l.bytes) {
        return 0;
    }
    memset(out, 0, (size_t)width * height * sizeof(*out));
    for (uint32_t y = 0; y < l.height && y < height; y++) {
        for (uint32_t x = 0; x < l.width && x < width; x++) {
            uint32_t n = y * l.width + x;
            uint32_t texel;

            if (bits == 32) {
                texel = read_word(l.data + 4 * n);
            } else if (bits == 8) {
                texel = clut[l.data[n]];
            } else {
                uint32_t index = (l.data[n / 2] >> (4 * (n & 1))) & 0xFu;

                texel = clut[index]; /* (loaded at CSA and read at CSA: its own 16) */
            }
            out[y * width + x] = texel;
        }
    }
    return 1;
}

static uint32_t level_count(const PortDrawTexture *t) {
    uint32_t n = 0;

    while (n < PORT_DRAW_TEXTURE_LEVELS && t->level_offset[n] != 0) {
        n++;
    }
    return n;
}

uint32_t port_model_texture_read(const PortDrawTexture *texture, uint32_t *texels, uint32_t max_texels,
                                 uint32_t *width, uint32_t *height, uint32_t *levels) {
    Format f = format_of(texture->tex0);
    uint32_t clut[256];
    uint32_t n = level_count(texture);
    uint32_t written = 0;

    if (!decodes(texture, &f)) {
        return 0;
    }
    memset(clut, 0, sizeof(clut));
    if (f.psm != GS_PSMCT32 && !read_palette(texture->table_sent + texture->palette_offset, clut)) {
        return 0;
    }
    for (uint32_t i = 0; i < n; i++) {
        uint32_t w = f.width >> i ? f.width >> i : 1;
        uint32_t h = f.height >> i ? f.height >> i : 1;

        if (written + w * h > max_texels ||
            !read_level(texture->table_sent + texture->level_offset[i], &f, clut, w, h, texels + written)) {
            return 0;
        }
        written += w * h;
    }
    *width = f.width;
    *height = f.height;
    *levels = n;
    return written;
}

/* ---- What is kept ------------------------------------------------------------------------------------------ */

typedef struct Decode {
    uint64_t key, serial, last_used;
    uint32_t kept_frames; /* unused this long, it is dropped */
} Decode;

/* a texture met this frame, by where it is */
typedef struct Met {
    const uint8_t *level0, *palette;
    uint64_t tex0_format;
    uint64_t serial; /* 0: not one this decodes */
} Met;

static Decode *kept; /* owned */
static size_t kept_count, kept_capacity;
static Met met[MET_MOST];
static size_t met_count;
static uint64_t frame;
static uint64_t next_serial = 1;
static PortModelTexturesTally tally;

/* TEX0's fields the texels are made from: PSM, TW, TH, CPSM, CSM, CSA (not TBP, TBW, CBP: VRAM's) */
static uint64_t tex0_format(uint64_t tex0) {
    return tex0 & 0x1FFC0003FFF00000ull;
}

static uint64_t hash_bytes(const uint8_t *bytes, size_t size, uint64_t h) {
    for (size_t at = 0; at + 8 <= size; at += 8) {
        uint64_t w;

        memcpy(&w, bytes + at, 8);
        h = (h ^ w) * 0x100000001B3ull;
        h ^= h >> 29;
    }
    return h;
}

/* the texture's bytes hashed (its chains and format); 0 when a chain is not one this reads */
static uint64_t texture_key(const PortDrawTexture *t, uint64_t *bytes) {
    uint64_t h = 0xCBF29CE484222325ull ^ tex0_format(t->tex0);
    uint32_t n = level_count(t);
    Transfer c;

    *bytes = 0;
    for (uint32_t i = 0; i <= n; i++) {
        uint32_t offset = i < n ? t->level_offset[i] : t->palette_offset;

        if (offset == 0) {
            continue;
        }
        if (!read_chain(t->table_sent + offset, &c)) {
            return 0;
        }
        h = hash_bytes(t->table_sent + offset, c.chain_bytes, h);
        *bytes += c.chain_bytes;
    }
    h ^= h >> 32;
    return h != 0 ? h : 1;
}

static Decode *find(uint64_t key) {
    for (size_t i = 0; i < kept_count; i++) {
        if (kept[i].key == key) {
            return &kept[i];
        }
    }
    return NULL;
}

static Decode *keep(uint64_t key) {
    if (kept_count == kept_capacity) {
        size_t capacity = kept_capacity ? kept_capacity * 2 : 256;
        Decode *grown = realloc(kept, capacity * sizeof(*grown));

        if (grown == NULL) {
            return NULL;
        }
        kept = grown;
        kept_capacity = capacity;
    }
    kept[kept_count].key = key;
    kept[kept_count].serial = next_serial++;
    return &kept[kept_count++];
}

static Met *met_find(const PortDrawTexture *t) {
    const uint8_t *level0 = t->table_sent + t->level_offset[0];
    const uint8_t *palette = t->palette_offset != 0 ? t->table_sent + t->palette_offset : NULL;

    for (size_t i = 0; i < met_count; i++) {
        if (met[i].level0 == level0 && met[i].palette == palette && met[i].tex0_format == tex0_format(t->tex0)) {
            return &met[i];
        }
    }
    return NULL;
}

static void met_note(const PortDrawTexture *t, uint64_t serial) {
    if (met_count == MET_MOST) {
        return;
    }
    met[met_count].level0 = t->table_sent + t->level_offset[0];
    met[met_count].palette = t->palette_offset != 0 ? t->table_sent + t->palette_offset : NULL;
    met[met_count].tex0_format = tex0_format(t->tex0);
    met[met_count].serial = serial;
    met_count++;
}

static PortModelTexture texture_kept(const PortDrawTexture *texture, uint32_t kept_frames) {
    static uint32_t texels[PORT_MODEL_TEXTURE_MOST_TEXELS]; /* (the game's thread alone) */
    PortModelTexture out;
    Format f = format_of(texture->tex0);
    const Met *seen;
    Decode *d;
    uint64_t key, bytes;

    memset(&out, 0, sizeof(out));
    if (!decodes(texture, &f)) {
        if (texture->table_sent != NULL) {
            tally.not_decoded++;
        }
        return out;
    }
    seen = met_find(texture);
    if (seen != NULL) {
        out.serial = seen->serial;
        tally.found += seen->serial != 0;
        tally.not_decoded += seen->serial == 0;
        return out; /* (its use marked when it was met) */
    }
    key = texture_key(texture, &bytes);
    tally.hashed++;
    tally.hashed_bytes += bytes;
    d = key != 0 ? find(key) : NULL;
    if (d != NULL) {
        tally.found++;
        d->last_used = frame;
        met_note(texture, d->serial);
        out.serial = d->serial;
        return out;
    }
    d = key != 0 && port_model_texture_read(texture, texels, PORT_MODEL_TEXTURE_MOST_TEXELS, &out.width, &out.height,
                                            &out.levels) != 0
            ? keep(key)
            : NULL;
    if (d == NULL) {
        tally.not_decoded++;
        met_note(texture, 0);
        return out;
    }
    tally.decoded++;
    d->kept_frames = kept_frames;
    d->last_used = frame;
    met_note(texture, d->serial);
    out.serial = d->serial;
    out.decoded_now = 1;
    out.texels = texels;
    return out;
}

PortModelTexture port_model_texture(const PortDrawTexture *texture) {
    return texture_kept(texture, PORT_MODEL_TEXTURES_KEPT_FRAMES);
}

PortModelTexture port_light_map_texture(const PortDrawTexture *light_map) {
    return texture_kept(light_map, PORT_LIGHT_MAPS_KEPT_FRAMES);
}

void port_model_textures_frame(PortModelTextureDropped dropped, void *ctx) {
    size_t to = 0;

    met_count = 0;
    frame++;
    if (frame % SWEEP_EVERY != 0) {
        return;
    }
    for (size_t i = 0; i < kept_count; i++) {
        if (frame - kept[i].last_used > kept[i].kept_frames) {
            if (dropped != NULL) {
                dropped(kept[i].serial, ctx);
            }
        } else {
            kept[to++] = kept[i];
        }
    }
    kept_count = to;
}

PortModelTexturesTally port_model_textures_tally(void) {
    PortModelTexturesTally t = tally;

    t.kept = kept_count;
    return t;
}

void port_model_textures_clear(void) {
    free(kept);
    kept = NULL;
    kept_count = kept_capacity = 0;
    met_count = 0;
    memset(&tally, 0, sizeof(tally));
}
