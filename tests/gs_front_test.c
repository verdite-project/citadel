/* The native renderer's front end (port/gs/native/gs_front.c): GIF packets in, primitives, transfers and CLUT loads
   out, through a back end that records them. */
#include <stdio.h>
#include <string.h>

#include "gs_front.h"
#include "gs_swizzle.h"

static int failures;

#define CHECK(cond)                                                                                                \
    do {                                                                                                           \
        if (!(cond)) {                                                                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                             \
            failures++;                                                                                            \
        }                                                                                                          \
    } while (0)

static struct {
    GsPrim prims[8];
    int prim_count;
    uint32_t upload_bytes, upload_first[4];
    int upload_count;
    int copies, cluts;
    uint64_t clut_tex0;
} rec;

static void draw(void *ctx, const GsPrim *prim) {
    (void)ctx;
    if (rec.prim_count < 8) {
        rec.prims[rec.prim_count] = *prim;
    }
    rec.prim_count++;
}

static void upload(void *ctx, const GsUpload *u) {
    (void)ctx;
    if (rec.upload_count < 4) {
        rec.upload_first[rec.upload_count] = u->first_byte;
    }
    rec.upload_count++;
    rec.upload_bytes += (uint32_t)u->bytes;
}

static void copy(void *ctx, uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg) {
    (void)ctx;
    (void)bitbltbuf;
    (void)trxpos;
    (void)trxreg;
    rec.copies++;
}

static void load_clut(void *ctx, uint64_t tex0, uint64_t texclut) {
    (void)ctx;
    (void)texclut;
    rec.cluts++;
    rec.clut_tex0 = tex0;
}

static uint8_t packet[64 * 16];
static size_t at;

static void qword(uint64_t lo, uint64_t hi) {
    memcpy(packet + at, &lo, 8);
    memcpy(packet + at + 8, &hi, 8);
    at += 16;
}

static uint64_t tag(uint64_t nloop, uint64_t eop, uint64_t pre, uint64_t prim, uint64_t flg, uint64_t nreg) {
    return nloop | eop << 15 | pre << 46 | prim << 47 | flg << 58 | nreg << 60;
}

int main(void) {
    GsBackEnd back = {NULL, draw, upload, copy, load_clut};
    GsFront *front = gs_front_create(&back);

    CHECK(front != NULL);
    /* A+D: XYOFFSET_1 (100, 200) and FRAME_1 */
    at = 0;
    qword(tag(2, 0, 0, 0, 0, 1), 0xE);
    qword((uint64_t)(100 << 4) | (uint64_t)(200 << 4) << 32, 0x18);
    qword(0x12345, 0x4C);
    /* PACKED, a triangle strip (PRE), Gouraud: RGBAQ then XYZ2, four vertices */
    qword(tag(4, 1, 1, GS_TRIANGLE_STRIP | GS_PRIM_IIP, 0, 2), 0x1 | 0x5 << 4);
    for (uint64_t i = 0; i < 4; i++) {
        qword(0x10 + i | (0x20 + i) << 32, 0x30 | 0x80ull << 32);
        qword((100 + i) << 4 | ((200 + i * 2) << 4) << 32, 7 + i);
    }
    gs_front_gif(front, 3, packet, at);
    CHECK(rec.prim_count == 2);
    CHECK(rec.prims[0].type == GS_TRIANGLE && (rec.prims[0].flags & GS_PRIM_IIP));
    CHECK(rec.prims[0].ctx.frame == 0x12345);
    CHECK(rec.prims[0].v[0].x == 0 && rec.prims[0].v[0].y == 0 && rec.prims[0].v[0].z == 7);
    CHECK(rec.prims[0].v[2].x == 2 * 16 && rec.prims[0].v[2].y == 4 * 16);
    CHECK(rec.prims[0].v[1].rgba == (0x11u | 0x21u << 8 | 0x30u << 16 | 0x80u << 24));
    CHECK(rec.prims[1].v[0].x == 16 && rec.prims[1].v[2].x == 3 * 16);

    /* a vertex with ADC set queues without drawing: a strip of 4 with the third held back draws one */
    at = 0;
    qword(tag(4, 1, 1, GS_TRIANGLE_STRIP, 0, 1), 0x5);
    qword(0, 0);
    qword(16, 0);
    qword(32, 1ull << 47);
    qword(48, 0);
    rec.prim_count = 0;
    gs_front_gif(front, 3, packet, at);
    CHECK(rec.prim_count == 1);

    /* REGLIST: two registers a loop, three loops (6 words, padded to 4 qwords): sprites, one each loop */
    at = 0;
    qword(tag(1, 0, 0, 0, 0, 1), 0xE);
    qword(GS_SPRITE, 0x00);
    qword(tag(3, 1, 0, 0, 1, 2), 0x5 | 0x5 << 4);
    qword(0, 16 | 16ull << 16);
    qword(32, 48);
    qword(64, 80);
    rec.prim_count = 0;
    gs_front_gif(front, 2, packet, at);
    CHECK(rec.prim_count == 3);
    CHECK(rec.prims[0].type == GS_SPRITE && rec.prims[0].v[1].x == 16 - 100 * 16);

    /* SCANMSK goes with each primitive drawn while it is set: 3 (no odd line), then 0 */
    gs_front_write(front, 0x22, GS_SCANMSK_SKIP_ODD);
    gs_front_write(front, 0x00, GS_SPRITE);
    gs_front_write(front, 0x05, 0);
    gs_front_write(front, 0x05, 32 | 32ull << 16);
    gs_front_write(front, 0x22, GS_SCANMSK_NONE);
    gs_front_write(front, 0x05, 0);
    gs_front_write(front, 0x05, 32 | 32ull << 16);
    CHECK(rec.prim_count == 5);
    CHECK((rec.prims[3].flags & GS_PRIM_SCANMSK_MASK) >> GS_PRIM_SCANMSK_SHIFT == GS_SCANMSK_SKIP_ODD);
    CHECK(rec.prims[3].type == GS_SPRITE && (rec.prims[4].flags & GS_PRIM_SCANMSK_MASK) == 0);

    /* an image transfer of 8x2 32-bit pixels (64 bytes) split over two packets, the tag in the first: each packet's
       image qwords given in one call */
    at = 0;
    qword(tag(4, 0, 0, 0, 0, 1), 0xE);
    qword((uint64_t)GS_PSMCT32 << 56 | 1ull << 48, 0x50);
    qword(0, 0x51);
    qword(8 | 2ull << 32, 0x52);
    qword(0, 0x53);
    qword(tag(4, 1, 0, 0, 2, 0), 0);
    qword(1, 1);
    qword(2, 2);
    gs_front_gif(front, 3, packet, at);
    at = 0;
    qword(3, 3);
    qword(4, 4);
    gs_front_gif(front, 3, packet, at);
    CHECK(rec.upload_count == 2 && rec.upload_bytes == 64);
    CHECK(rec.upload_first[0] == 0 && rec.upload_first[1] == 32);

    /* an image of 2 qwords then a PACKED tag in the same packet: the image stops at its 2, the sprite after it drawn */
    at = 0;
    qword(tag(4, 0, 0, 0, 0, 1), 0xE);
    qword((uint64_t)GS_PSMCT32 << 56 | 1ull << 48, 0x50);
    qword(0, 0x51);
    qword(8 | 1ull << 32, 0x52);
    qword(0, 0x53);
    qword(tag(2, 0, 0, 0, 2, 0), 0);
    qword(5, 5);
    qword(6, 6);
    qword(tag(1, 1, 1, GS_SPRITE, 0, 2), 0x5 | 0x5 << 4);
    qword(0, 0);
    qword(16, 0);
    rec.upload_count = 0;
    rec.upload_bytes = 0;
    rec.prim_count = 0;
    gs_front_gif(front, 3, packet, at);
    CHECK(rec.upload_count == 1 && rec.upload_bytes == 32);
    CHECK(rec.prim_count == 1 && rec.prims[0].type == GS_SPRITE);

    /* TEX0 with CLD 1: an 8-bit texture loads the CLUT, a 32-bit one does not; CLD 4 only when CBP changes */
    gs_front_write(front, 0x06, (uint64_t)GS_PSMT8 << 20 | 5ull << 37 | 1ull << 61);
    gs_front_write(front, 0x06, (uint64_t)GS_PSMCT32 << 20 | 5ull << 37 | 1ull << 61);
    CHECK(rec.cluts == 1 && ((rec.clut_tex0 >> 37) & 0x3FFF) == 5);
    gs_front_write(front, 0x06, (uint64_t)GS_PSMT4 << 20 | 6ull << 37 | 4ull << 61);
    gs_front_write(front, 0x06, (uint64_t)GS_PSMT4 << 20 | 6ull << 37 | 4ull << 61);
    CHECK(rec.cluts == 2);

    /* TRXDIR 2 copies at once */
    gs_front_write(front, 0x53, 2);
    CHECK(rec.copies == 1);

    /* A record snapshots the requested material context, without a vertex kick. */
    {
        uint32_t serial = gs_front_vertex_serial(front);
        int draws = rec.prim_count;
        GsPrim p;
        gs_front_write(front, 0x4C, 10ull << 16);
        gs_front_write(front, 0x4D, 7ull << 16);
        gs_front_write(front, 0x19, 80ull | 160ull << 32);
        gs_front_model_state(front, GS_TRIANGLE_STRIP | GS_PRIM_TME, &p);
        CHECK(p.type == GS_TRIANGLE && p.ctx.frame == (10ull << 16) && p.flags == GS_PRIM_TME);
        gs_front_model_state(front, GS_TRIANGLE_STRIP | GS_PRIM_CTXT | GS_PRIM_ABE, &p);
        CHECK(p.ctx.frame == (7ull << 16) && (p.flags & GS_PRIM_ABE));
        CHECK(p.xyoffset[0] == 80 && p.xyoffset[1] == 160);
        CHECK(serial == gs_front_vertex_serial(front) && draws == rec.prim_count);
    }
    gs_front_destroy(front);
    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    puts("gs_front: ok");
    return 0;
}
