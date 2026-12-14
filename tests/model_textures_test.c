/* A model's texture decoded from its file's upload chains (port/platform/model_textures.c): the texels of 8-bit,
   4-bit and 32-bit textures with their palettes as the GS's CLUT takes them (an 8-bit palette's CSM1 swap), a
   texture's levels, chains and formats it does not decode, and the decodes kept by their bytes: found again in a
   frame by where they are, in the next by their hash (another place with the same bytes the same decode, a byte
   changed another), dropped when unused. A light map as the game's light texture cache holds it (3e): decoded the
   same way, dropped sooner. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/model_textures.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

#define PSMCT32 0x00u
#define PSMT8 0x13u
#define PSMT4 0x14u

/* ---- A TTIX table's chains, as the game's files lay them out ------------------------------------------------- */
static uint8_t table[1 << 16]; /* (16-byte aligned enough: read through memcpy) */
static uint32_t table_used = 16;

static void put_word(uint8_t *at, uint32_t v) {
    memcpy(at, &v, 4);
}

static void put_qword(uint8_t *q, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3) {
    put_word(q, w0);
    put_word(q + 4, w1);
    put_word(q + 8, w2);
    put_word(q + 12, w3);
}

/* a chain sending `bytes` of texels as a width x height transfer: its offset in the table */
static uint32_t add_chain(uint32_t width, uint32_t height, const uint8_t *texels, uint32_t bytes) {
    uint32_t image_qwords = (bytes + 15) / 16;
    uint32_t direct = 1 + 4 + 1 + image_qwords;
    uint32_t offset = table_used;
    uint8_t *q = table + offset;

    put_qword(q, 0x60000000u | (1 + direct), 0, 0, 0);             /* RET; VIF NOP NOP */
    put_qword(q + 16, 0, 0, 0, 0x51000000u | direct);               /* VIF NOP NOP NOP DIRECTHL */
    put_qword(q + 32, 4, 0x10000000u, 0xE, 0);                      /* GIF: 4 A+D */
    put_qword(q + 48, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x3F, 0);           /* (BITBLTBUF's place) */
    put_qword(q + 64, 0, 0, 0x51, 0);                               /* TRXPOS */
    put_qword(q + 80, width, height, 0x52, 0);                      /* TRXREG */
    put_qword(q + 96, 0, 0, 0x53, 0);                               /* TRXDIR */
    put_qword(q + 112, 0x8000u | image_qwords, 0x08000000u, 0, 0); /* GIF: IMAGE, EOP */
    memset(q + 128, 0, image_qwords * 16);
    memcpy(q + 128, texels, bytes);
    table_used += 16 * (2 + direct);
    return offset;
}

static uint64_t tex0(uint32_t psm, uint32_t tw, uint32_t th, uint32_t csa) {
    return (uint64_t)psm << 20 | (uint64_t)tw << 26 | (uint64_t)th << 30 | (uint64_t)csa << 56;
}

static PortDrawTexture texture_of(uint32_t psm, uint32_t tw, uint32_t th, uint32_t level0, uint32_t palette) {
    PortDrawTexture t;

    memset(&t, 0, sizeof(t));
    t.table_sent = table;
    t.level_offset[0] = level0;
    t.palette_offset = palette;
    t.image_psm = psm;
    t.palette_psm = PSMCT32;
    t.tex0 = tex0(psm, tw, th, 0);
    return t;
}

/* an 8-bit palette's 256 colours, raster entry i holding 0xC0000000 + i */
static uint32_t add_palette(uint32_t count) {
    uint32_t colours[256];

    for (uint32_t i = 0; i < count; i++) {
        colours[i] = 0xC0000000u + i;
    }
    return count == 256 ? add_chain(16, 16, (const uint8_t *)colours, 1024) : add_chain(8, 2, (const uint8_t *)colours, 64);
}

static uint32_t texels[PORT_MODEL_TEXTURE_MOST_TEXELS];

/* ---- The decode ---------------------------------------------------------------------------------------------- */
static void test_8bit(void) {
    uint8_t index[16 * 16];
    uint32_t w = 0, h = 0, levels = 0;
    uint32_t palette = add_palette(256);

    for (uint32_t i = 0; i < 256; i++) {
        index[i] = (uint8_t)i;
    }
    PortDrawTexture t = texture_of(PSMT8, 4, 4, add_chain(16, 16, index, 256), palette);
    CHECK(port_model_texture_read(&t, texels, PORT_MODEL_TEXTURE_MOST_TEXELS, &w, &h, &levels) == 256);
    CHECK(w == 16 && h == 16 && levels == 1);
    /* (CSM1: the CLUT's entries 8-15 are the palette's 16-23 and the other way, in each 32) */
    CHECK(texels[0] == 0xC0000000u && texels[7] == 0xC0000007u);
    CHECK(texels[8] == 0xC0000010u && texels[15] == 0xC0000017u);
    CHECK(texels[16] == 0xC0000008u && texels[23] == 0xC000000Fu);
    CHECK(texels[24] == 0xC0000018u && texels[40] == 0xC0000030u && texels[255] == 0xC00000FFu);
}

static void test_4bit(void) {
    uint8_t packed[8 * 4 / 2];
    uint32_t w = 0, h = 0, levels = 0;
    uint32_t palette = add_palette(16);

    for (uint32_t i = 0; i < sizeof(packed); i++) {
        packed[i] = (uint8_t)((2 * i) & 0xF) | (uint8_t)(((2 * i + 1) & 0xF) << 4);
    }
    PortDrawTexture t = texture_of(PSMT4, 3, 2, add_chain(8, 4, packed, sizeof(packed)), palette);
    t.tex0 = tex0(PSMT4, 3, 2, 5); /* (a CSA: loaded and read there, its own 16 colours) */
    CHECK(port_model_texture_read(&t, texels, PORT_MODEL_TEXTURE_MOST_TEXELS, &w, &h, &levels) == 32);
    CHECK(w == 8 && h == 4);
    /* (the low nibble first) */
    for (uint32_t i = 0; i < 32; i++) {
        CHECK(texels[i] == 0xC0000000u + (i & 0xF));
    }
}

static void test_32bit_levels(void) {
    uint32_t level0[8 * 8], level1[4 * 4];
    uint32_t w = 0, h = 0, levels = 0;

    for (uint32_t i = 0; i < 64; i++) {
        level0[i] = 0x80000000u | i;
    }
    for (uint32_t i = 0; i < 16; i++) {
        level1[i] = 0x40000000u | i;
    }
    PortDrawTexture t = texture_of(PSMCT32, 3, 3, add_chain(8, 8, (const uint8_t *)level0, sizeof(level0)), 0);
    t.level_offset[1] = add_chain(4, 4, (const uint8_t *)level1, sizeof(level1));
    CHECK(port_model_texture_read(&t, texels, PORT_MODEL_TEXTURE_MOST_TEXELS, &w, &h, &levels) == 80);
    CHECK(w == 8 && h == 8 && levels == 2);
    CHECK(texels[0] == 0x80000000u && texels[63] == 0x8000003Fu);
    CHECK(texels[64] == 0x40000000u && texels[79] == 0x4000000Fu);
    /* (no room for them all: none) */
    CHECK(port_model_texture_read(&t, texels, 70, &w, &h, &levels) == 0);

    /* a transfer smaller than the texture: the rest 0 */
    PortDrawTexture small = texture_of(PSMCT32, 4, 3, t.level_offset[0], 0);
    CHECK(port_model_texture_read(&small, texels, PORT_MODEL_TEXTURE_MOST_TEXELS, &w, &h, &levels) == 128);
    CHECK(w == 16 && h == 8 && texels[7] == 0x80000007u && texels[8] == 0 && texels[16] == 0x80000008u);
}

static void test_not_decoded(void) {
    uint8_t index[16] = {0};
    uint32_t w = 0, h = 0, levels = 0;
    uint32_t palette = add_palette(256);
    uint32_t level0 = add_chain(4, 4, index, 16);
    PortDrawTexture t;

    /* sent in another format than the texture's */
    t = texture_of(PSMT8, 2, 2, level0, palette);
    t.image_psm = PSMCT32;
    CHECK(port_model_texture_read(&t, texels, PORT_MODEL_TEXTURE_MOST_TEXELS, &w, &h, &levels) == 0);
    /* an 8-bit palette moved by CSA, or none, or a 16-bit one */
    t = texture_of(PSMT8, 2, 2, level0, palette);
    t.tex0 = tex0(PSMT8, 2, 2, 1);
    CHECK(port_model_texture_read(&t, texels, PORT_MODEL_TEXTURE_MOST_TEXELS, &w, &h, &levels) == 0);
    t = texture_of(PSMT8, 2, 2, level0, 0);
    CHECK(port_model_texture_read(&t, texels, PORT_MODEL_TEXTURE_MOST_TEXELS, &w, &h, &levels) == 0);
    t = texture_of(PSMT8, 2, 2, level0, palette);
    t.tex0 |= (uint64_t)0x2 << 51;
    CHECK(port_model_texture_read(&t, texels, PORT_MODEL_TEXTURE_MOST_TEXELS, &w, &h, &levels) == 0);
    /* a 16-bit texture */
    t = texture_of(0x02, 2, 2, level0, 0);
    CHECK(port_model_texture_read(&t, texels, PORT_MODEL_TEXTURE_MOST_TEXELS, &w, &h, &levels) == 0);
    /* a VIF code other than NOP before the DIRECT */
    uint32_t odd = add_chain(4, 4, index, 16);
    put_word(table + odd + 16, 0x01000404u); /* STCYCL */
    t = texture_of(PSMT8, 2, 2, odd, palette);
    CHECK(port_model_texture_read(&t, texels, PORT_MODEL_TEXTURE_MOST_TEXELS, &w, &h, &levels) == 0);
    /* a transfer to another place than 0,0 */
    uint32_t moved = add_chain(4, 4, index, 16);
    put_word(table + moved + 68, 4);
    t = texture_of(PSMT8, 2, 2, moved, palette);
    CHECK(port_model_texture_read(&t, texels, PORT_MODEL_TEXTURE_MOST_TEXELS, &w, &h, &levels) == 0);
    /* fewer texels than its rectangle */
    uint32_t short_chain = add_chain(8, 8, index, 16);
    t = texture_of(PSMT8, 3, 3, short_chain, palette);
    CHECK(port_model_texture_read(&t, texels, PORT_MODEL_TEXTURE_MOST_TEXELS, &w, &h, &levels) == 0);
}

/* ---- What is kept ------------------------------------------------------------------------------------------- */
static unsigned dropped_count;
static uint64_t dropped_serial;

static void dropped(uint64_t serial, void *ctx) {
    (void)ctx;
    dropped_count++;
    dropped_serial = serial;
}

static void test_kept(void) {
    uint8_t index[16];
    uint32_t palette = add_palette(256);

    port_model_textures_clear();
    for (uint32_t i = 0; i < 16; i++) {
        index[i] = (uint8_t)(i * 3);
    }
    uint32_t level0 = add_chain(4, 4, index, 16);
    PortDrawTexture t = texture_of(PSMT8, 2, 2, level0, palette);

    PortModelTexture first = port_model_texture(&t);
    CHECK(first.serial != 0 && first.decoded_now && first.width == 4 && first.height == 4 && first.levels == 1);
    CHECK(first.texels != NULL && first.texels[1] == 0xC0000003u);
    /* in the same frame: found by where it is, not hashed */
    PortModelTexture again = port_model_texture(&t);
    CHECK(again.serial == first.serial && !again.decoded_now);
    CHECK(port_model_textures_tally().hashed == 1 && port_model_textures_tally().found == 1);

    /* the next frame: hashed again, found by its bytes */
    port_model_textures_frame(dropped, NULL);
    again = port_model_texture(&t);
    CHECK(again.serial == first.serial && !again.decoded_now && port_model_textures_tally().hashed == 2);

    /* the same bytes elsewhere (another file, or the pool moved it): the same decode */
    uint32_t copy = add_chain(4, 4, index, 16);
    PortDrawTexture elsewhere = texture_of(PSMT8, 2, 2, copy, palette);
    again = port_model_texture(&elsewhere);
    CHECK(again.serial == first.serial && !again.decoded_now);

    /* a byte changed: another decode (next frame, when its place is hashed again) */
    port_model_textures_frame(dropped, NULL);
    table[copy + 128] ^= 1;
    PortModelTexture changed = port_model_texture(&elsewhere);
    CHECK(changed.serial != 0 && changed.serial != first.serial && changed.decoded_now);
    /* the same bytes as another format: another decode */
    PortDrawTexture as_4bit = texture_of(PSMT4, 2, 2, level0, add_palette(16));
    as_4bit.image_psm = PSMT4;
    PortModelTexture other = port_model_texture(&as_4bit);
    CHECK(other.serial != first.serial && other.serial != changed.serial && other.decoded_now);

    /* not decodable: counted, and a batch without a texture of a file's is not */
    PortDrawTexture none;
    memset(&none, 0, sizeof(none));
    CHECK(port_model_texture(&none).serial == 0);
    PortDrawTexture odd = t;
    odd.image_psm = PSMCT32;
    CHECK(port_model_texture(&odd).serial == 0);
    CHECK(port_model_textures_tally().not_decoded == 1);

    /* unused long enough: dropped, the renderer told */
    for (int f = 0; f < PORT_MODEL_TEXTURES_KEPT_FRAMES + 120; f++) {
        if (f < 100) {
            port_model_texture(&t); /* (kept in use a while longer) */
        }
        port_model_textures_frame(dropped, NULL);
    }
    CHECK(dropped_count == 3);
    CHECK(port_model_textures_tally().kept == 0);
    PortModelTexture anew = port_model_texture(&t);
    CHECK(anew.decoded_now && anew.serial != first.serial);
    port_model_textures_clear();
}

/* A light map's packet as LightTex_InitPacket and LightTex_Bind lay it out (effect.h's LightTex from its DMA tag): a
   RET tag of 0x4B qwords with DIRECTHL 0x4B, an A+D packet of five (TEXFLUSH, BITBLTBUF, TRXPOS, TRXREG 16 x 16,
   TRXDIR), IMAGE 0x40, the 256 texels, then the bind's A+D of three (TEXFLUSH, TEX0_2, TEX1_2) with EOP */
static uint8_t light_tex[0x20 + 16 * 0x4C];

static PortDrawTexture light_map_of(uint32_t first) {
    static const uint32_t head[8][4] = {
        {0x6000004Bu, 0, 0, 0x5100004Bu}, {5, 0x10000000u, 0xE, 0}, {0xFFFFFFFFu, 0xFFFFFFFFu, 0x3F, 0},
        {0, 0x00012340u, 0x50, 0},        {0, 0, 0x51, 0},           {16, 16, 0x52, 0},
        {0, 0, 0x53, 0},                  {0x40, 0x08000000u, 0, 0},
    };
    static const uint32_t bind[4][4] = {
        {0x8003u, 0x10000000u, 0xE, 0}, {0xFFFFFFFFu, 0xFFFFFFFFu, 0x3F, 0}, {0x10006340u, 5, 0x07, 0}, {0x60, 0, 0x15, 0},
    };
    PortDrawTexture t;

    memcpy(light_tex + 0x20, head, sizeof(head));
    for (uint32_t i = 0; i < 256; i++) {
        put_word(light_tex + 0x20 + sizeof(head) + (size_t)4 * i, first + i);
    }
    memcpy(light_tex + 0x20 + sizeof(head) + 1024, bind, sizeof(bind));
    memset(&t, 0, sizeof(t));
    t.table_sent = light_tex;
    t.level_offset[0] = 0x20;
    t.image_psm = PSMCT32;
    t.tex0 = 0x0000000510006340ull; /* (TBP 0x2340, TBW 1, PSMCT32, 16 x 16, TCC, modulate) */
    t.tex1 = 0x60;
    return t;
}

static void test_light_map(void) {
    port_model_textures_clear();
    dropped_count = 0;
    PortDrawTexture light_map = light_map_of(0x80000000u);
    PortModelTexture lit = port_light_map_texture(&light_map);
    CHECK(lit.serial != 0 && lit.decoded_now && lit.width == 16 && lit.height == 16 && lit.levels == 1);
    CHECK(lit.texels != NULL && lit.texels[0] == 0x80000000u && lit.texels[255] == 0x800000FFu);

    /* a file's texture beside it */
    uint8_t index[16] = {0};
    PortDrawTexture file = texture_of(PSMT8, 2, 2, add_chain(4, 4, index, 16), add_palette(256));
    CHECK(port_model_texture(&file).decoded_now);

    /* both unused: the light map dropped once PORT_LIGHT_MAPS_KEPT_FRAMES have passed (at the next look, at most a
       minute later), the file's texture kept */
    for (int f = 0; f < PORT_LIGHT_MAPS_KEPT_FRAMES + 61; f++) {
        port_model_textures_frame(dropped, NULL);
    }
    CHECK(dropped_count == 1 && dropped_serial == lit.serial);
    CHECK(port_model_textures_tally().kept == 1);

    /* the camera turned: the game made it anew, other bytes in the same place: another decode */
    light_map = light_map_of(0x80010000u);
    PortModelTexture turned = port_light_map_texture(&light_map);
    CHECK(turned.decoded_now && turned.serial != lit.serial && turned.texels[0] == 0x80010000u);
    port_model_textures_clear();
}

int main(void) {
    test_8bit();
    test_4bit();
    test_32bit_levels();
    test_not_decoded();
    test_kept();
    test_light_map();
    if (failures != 0) {
        fprintf(stderr, "model_textures_test: %d failures\n", failures);
        return 1;
    }
    printf("model_textures_test: ok\n");
    return 0;
}
