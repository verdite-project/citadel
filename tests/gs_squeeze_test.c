/* The widescreen's 2D squeeze (port/include/port/gs_squeeze.h): the frame's 2D squeezed about its middle at 16:9,
   and left alone where Holyland and STA leave it: fills reaching an edge, other draw offsets, pictures of a frame,
   draws into a buffer narrower than the frame and pictures of one (STA's shadow mask) until an image is sent there,
   paths not 2D, runs parked off the frame, 4:3; a textured sprite or strip past an edge cut at it first, its UV
   with it, in PACKED's layout and in REGLIST's; after the game's HUD mark, each piece against the HUD area's edge
   on its own side, and after its 2D mark in the middle again. A 2D record's points (5b) squeezed as a packet's.

     gs_squeeze_test */
#include <stdint.h>
#include <stdio.h>

#include "port/gs_squeeze.h"
#include "port/widescreen.h"

enum {
    LEFT = 0x6C00,           /* the frame's draw offset X: its left edge (12.4) */
    RIGHT = LEFT + 640 * 16, /* its right edge */
    MIDDLE = (LEFT + RIGHT) / 2,
    REG_UV = 0x03,
    REG_XYZ2 = 0x05,
    REG_TEX0_1 = 0x06,
    REG_XYOFFSET_1 = 0x18,
    REG_FRAME_1 = 0x4C,
    REG_BITBLTBUF = 0x50,
    MASK_TBP = 0x2BC0, /* STA's shadow mask: a buffer 256 wide */
    PRIM_STRIP = 4,
    PRIM_SPRITE = 6,
    PRIM_TME = 0x10,
    TEXTURE_TBP = 0x1000, /* a texture's (not a frame's) */
};

static int failures = 0;

static void check(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "gs_squeeze_test: %s\n", what);
        failures++;
    }
}

static int squeezed(int x) {
    return MIDDLE + (x - MIDDLE) * 3 / 4;
}

static uint64_t tag(uint32_t nloop, int pre, uint32_t prim, uint32_t flg, uint32_t nreg) {
    return (uint64_t)nloop | 1ull << 15 | (uint64_t)(pre != 0) << 46 | (uint64_t)prim << 47 | (uint64_t)flg << 58 |
           (uint64_t)nreg << 60;
}

/* One register written through A+D */
static void write_register(GsSqueeze *s, int path, uint32_t reg, uint64_t value) {
    uint64_t q[4] = {tag(1, 0, 0, 0, 1), 0xE, value, reg};

    gs_squeeze_gif(s, path, q, 2);
}

/* A two-corner primitive in PACKED (UV, XYZ2, UV, XYZ2), given back as the X, Y and U each corner has after */
typedef struct {
    int x[2], y[2], u[2];
} Corners;

static Corners packed_pair(GsSqueeze *s, int path, uint32_t prim, const int x[2], const int u[2]) {
    uint64_t q[10] = {tag(1, 1, prim, 0, 4), (uint64_t)REG_UV | (uint64_t)REG_XYZ2 << 4 | (uint64_t)REG_UV << 8 |
                                                 (uint64_t)REG_XYZ2 << 12};
    Corners out;

    for (int i = 0; i < 2; i++) {
        q[2 + i * 4] = (uint64_t)u[i] | (uint64_t)0x80 << 32;
        q[3 + i * 4] = 0;
        q[4 + i * 4] = (uint64_t)x[i] | (uint64_t)(0x7200 + i * 0x100) << 32;
        q[5 + i * 4] = 0;
    }
    gs_squeeze_gif(s, path, q, 5);
    for (int i = 0; i < 2; i++) {
        out.u[i] = (int)(q[2 + i * 4] & 0x3FFF);
        out.x[i] = (int)(q[4 + i * 4] & 0xFFFF);
        out.y[i] = (int)(q[4 + i * 4] >> 32 & 0xFFFF);
    }
    return out;
}

static GsSqueeze setup(void) {
    GsSqueeze s;

    gs_squeeze_init(&s, LEFT, 640, 1 << 1 | 1 << 2);
    s.shape.across = 16;
    s.shape.down = 9;
    write_register(&s, 2, REG_FRAME_1, (uint64_t)10 << 16); /* the frame: 640 wide at TBP0 0 */
    write_register(&s, 2, REG_XYOFFSET_1, (uint64_t)LEFT | (uint64_t)0x7200 << 32);
    write_register(&s, 2, REG_TEX0_1, TEXTURE_TBP);
    return s;
}

static void the_frames_2d(void) {
    GsSqueeze s = setup();
    const int inside[2] = {0x7000, 0x8800}, whole[2] = {LEFT, RIGHT}, u[2] = {0, 0x800};
    Corners c = packed_pair(&s, 1, PRIM_SPRITE | PRIM_TME, inside, u);

    check(c.x[0] == squeezed(0x7000) && c.x[1] == squeezed(0x8800), "a textured sprite on the frame not squeezed");
    check(c.u[0] == 0 && c.u[1] == 0x800 && c.y[0] == 0x7200, "a sprite on the frame has its UV or Y changed");
    c = packed_pair(&s, 1, PRIM_SPRITE, inside, u);
    check(c.x[0] == squeezed(0x7000) && c.x[1] == squeezed(0x8800), "an untextured sprite inside not squeezed");
    c = packed_pair(&s, 1, PRIM_SPRITE, whole, u);
    check(c.x[0] == LEFT && c.x[1] == RIGHT, "a fill to the frame's edges squeezed");
}

static void left_alone(void) {
    GsSqueeze s = setup();
    const int inside[2] = {0x7000, 0x8800}, parked[2] = {RIGHT + 0x100, RIGHT + 0x400}, u[2] = {0, 0x800};
    Corners c = packed_pair(&s, 3, PRIM_SPRITE | PRIM_TME, inside, u);

    check(c.x[0] == 0x7000, "a path not 2D squeezed");
    c = packed_pair(&s, 1, PRIM_SPRITE | PRIM_TME, parked, u);
    check(c.x[0] == parked[0] && c.x[1] == parked[1] && c.u[1] == 0x800, "a sprite parked off the frame moved");

    write_register(&s, 2, REG_TEX0_1, 0); /* the frame's picture */
    c = packed_pair(&s, 1, PRIM_SPRITE | PRIM_TME, inside, u);
    check(c.x[0] == 0x7000, "a picture of the frame squeezed");
    write_register(&s, 2, REG_TEX0_1, TEXTURE_TBP);

    write_register(&s, 2, REG_XYOFFSET_1, 0x7600); /* drawing into a texture */
    c = packed_pair(&s, 1, PRIM_SPRITE | PRIM_TME, inside, u);
    check(c.x[0] == 0x7000, "a draw at another offset squeezed");
    write_register(&s, 2, REG_XYOFFSET_1, LEFT);

    s.shape.across = 4;
    s.shape.down = 3;
    c = packed_pair(&s, 1, PRIM_SPRITE | PRIM_TME, inside, u);
    check(c.x[0] == 0x7000, "4:3 squeezed");
}

/* STA's shadow mask: built at the frame's draw offset in a buffer 256 wide, then laid over the whole frame */
static void the_shadow_mask(void) {
    GsSqueeze s = setup();
    const int in_mask[2] = {LEFT, LEFT + 256 * 16}, inside[2] = {0x7000, 0x8800}, u[2] = {0, 0x800};
    Corners c;

    write_register(&s, 2, REG_FRAME_1, (uint64_t)(MASK_TBP >> 5) | (uint64_t)4 << 16);
    c = packed_pair(&s, 1, PRIM_SPRITE, in_mask, u);
    check(c.x[0] == in_mask[0] && c.x[1] == in_mask[1], "a draw into the shadow mask squeezed");

    write_register(&s, 2, REG_FRAME_1, (uint64_t)10 << 16); /* the frame again */
    write_register(&s, 2, REG_TEX0_1, MASK_TBP);
    c = packed_pair(&s, 1, PRIM_SPRITE | PRIM_TME, inside, u);
    check(c.x[0] == 0x7000 && c.x[1] == 0x8800, "the shadow mask laid over the frame squeezed");

    write_register(&s, 2, REG_BITBLTBUF, (uint64_t)MASK_TBP << 32); /* the game's texture sent there */
    c = packed_pair(&s, 1, PRIM_SPRITE | PRIM_TME, inside, u);
    check(c.x[0] == squeezed(0x7000), "a texture sent where a picture was drawn not squeezed");
}

static void cut_at_the_edge(void) {
    GsSqueeze s = setup();
    const int across[2] = {RIGHT - 0x400, RIGHT + 0x400}, u[2] = {0, 0x800};
    Corners c = packed_pair(&s, 1, PRIM_SPRITE | PRIM_TME, across, u);

    check(c.x[0] == squeezed(RIGHT - 0x400) && c.x[1] == squeezed(RIGHT), "a sprite past the edge not cut");
    check(c.u[0] == 0 && c.u[1] == 0x400, "a cut sprite's UV not cut in proportion");

    /* a quad as a strip, in REGLIST: (UV, XYZ2) four times; its right column past the right edge, its rows apart */
    {
        uint64_t q[10] = {tag(4, 1, PRIM_STRIP | PRIM_TME, 1, 2), (uint64_t)REG_UV | (uint64_t)REG_XYZ2 << 4};
        const int xs[4] = {RIGHT - 0x400, RIGHT - 0x400, RIGHT + 0x400, RIGHT + 0x400};
        const int ys[4] = {0x7200, 0x7400, 0x7300, 0x7500};
        const int us[4] = {0, 0, 0x800, 0x800};

        for (int i = 0; i < 4; i++) {
            q[2 + i * 2] = (uint64_t)us[i] | (uint64_t)0x80 << 16;
            q[3 + i * 2] = (uint64_t)xs[i] | (uint64_t)ys[i] << 16;
        }
        gs_squeeze_gif(&s, 1, q, 5);
        check((int)(q[7] & 0xFFFF) == squeezed(RIGHT) && (int)(q[9] & 0xFFFF) == squeezed(RIGHT),
              "a strip past the edge not cut");
        check((int)(q[7] >> 16 & 0xFFFF) == 0x7280 && (int)(q[9] >> 16 & 0xFFFF) == 0x7480,
              "a cut strip's Y not cut along its row");
        check((int)(q[6] & 0x3FFF) == 0x400 && (int)(q[6] >> 16 & 0x3FFF) == 0x80, "a cut strip's UV not cut");
        check((int)(q[3] & 0xFFFF) == squeezed(RIGHT - 0x400), "a strip's vertex on the frame not squeezed");
    }
}

static int squeezed_about(int x, int anchor) {
    return anchor + (x - anchor) * 3 / 4;
}

static void the_hud_by_side(void) {
    GsSqueeze s = setup();
    const int at_left[2] = {0x6E00, 0x7400}, at_right[2] = {0x9000, 0x9300}, u[2] = {0, 0x800};
    Corners c;

    write_register(&s, 2, PORT_GS_REG_WIDESCREEN, PORT_WIDESCREEN_HUD_SIDES); /* (on PATH2, for PATH1 too) */
    c = packed_pair(&s, 1, PRIM_SPRITE | PRIM_TME, at_left, u);
    check(c.x[0] == squeezed_about(0x6E00, LEFT) && c.x[1] == squeezed_about(0x7400, LEFT),
          "the HUD on the left not against the left edge");
    c = packed_pair(&s, 1, PRIM_SPRITE | PRIM_TME, at_right, u);
    check(c.x[0] == squeezed_about(0x9000, RIGHT) && c.x[1] == squeezed_about(0x9300, RIGHT),
          "the HUD on the right not against the right edge");

    s.hud_inset = 0x500; /* (16:9's 4:3 middle: the same as squeezed about the middle) */
    c = packed_pair(&s, 1, PRIM_SPRITE | PRIM_TME, at_left, u);
    check(c.x[0] == squeezed(0x6E00) && c.x[1] == squeezed(0x7400), "the HUD in a centred area not in the middle");
    c = packed_pair(&s, 1, PRIM_SPRITE | PRIM_TME, at_right, u);
    check(c.x[0] == squeezed(0x9000) && c.x[1] == squeezed(0x9300), "the HUD in a centred area not in the middle");

    s.hud_inset = 0;
    write_register(&s, 2, PORT_GS_REG_WIDESCREEN, PORT_WIDESCREEN_2D);
    c = packed_pair(&s, 1, PRIM_SPRITE | PRIM_TME, at_left, u);
    check(c.x[0] == squeezed(0x6E00), "the 2D after the HUD not in the middle");
}

/* (5b) A 2D record's points: squeezed as the same corners in a packet are, by the registers read; nothing at 4:3, in
   another draw offset, or with a picture of a frame as its texture; the reader's state left as it was */
static void points_as_packets(void) {
    GsSqueeze s = setup(), before;
    const int cases[3][2] = {{0x7000, 0x8800}, {LEFT - 0x200, 0x7400}, {LEFT, RIGHT}};
    const int u[2] = {0, 0x800};
    const uint32_t prims[3] = {PRIM_SPRITE | PRIM_TME, PRIM_SPRITE | PRIM_TME, PRIM_SPRITE};

    for (int hud = 0; hud < 2; hud++) {
        write_register(&s, 2, PORT_GS_REG_WIDESCREEN, hud ? PORT_WIDESCREEN_HUD_SIDES : PORT_WIDESCREEN_2D);
        for (int k = 0; k < 3; k++) {
            GsSqueezePoint p[2];
            Corners c = packed_pair(&s, 1, prims[k], cases[k], u);

            for (int i = 0; i < 2; i++) {
                p[i].x = cases[k][i];
                p[i].y = 0x7200 + i * 0x100;
                p[i].u = u[i];
                p[i].v = 0x80;
                p[i].has_uv = (prims[k] & PRIM_TME) != 0;
            }
            before = s;
            gs_squeeze_points(&s, prims[k], p, 2);
            check(p[0].x == c.x[0] && p[1].x == c.x[1] && p[0].y == c.y[0] && p[1].y == c.y[1] &&
                      p[0].u == c.u[0] && p[1].u == c.u[1],
                  "a record's points squeezed unlike the same corners in a packet");
            check(s.mark == before.mark && s.paths[1].prim == before.paths[1].prim, "the points changed the reader");
        }
    }
    {
        GsSqueezePoint p[2] = {{0x7000, 0x7200, 0, 0, 1}, {0x8800, 0x7300, 0x800, 0, 1}};

        s.shape.across = 4;
        s.shape.down = 3;
        gs_squeeze_points(&s, PRIM_SPRITE | PRIM_TME, p, 2);
        check(p[0].x == 0x7000 && p[1].x == 0x8800, "a record's points squeezed at 4:3");
        s = setup();
        write_register(&s, 2, REG_XYOFFSET_1, (uint64_t)0x7600 | (uint64_t)0x7900 << 32);
        gs_squeeze_points(&s, PRIM_SPRITE | PRIM_TME, p, 2);
        check(p[0].x == 0x7000 && p[1].x == 0x8800, "a record's points squeezed at another draw offset");
        s = setup();
        write_register(&s, 2, REG_TEX0_1, 0); /* (the frame's own TBP0: a picture the GS drew) */
        gs_squeeze_points(&s, PRIM_SPRITE | PRIM_TME, p, 2);
        check(p[0].x == 0x7000 && p[1].x == 0x8800, "a record's points squeezed textured with a picture of the frame");
        gs_squeeze_points(&s, PRIM_SPRITE, p, 2);
        check(p[0].x == squeezed(0x7000) && p[1].x == squeezed(0x8800), "an untextured record not squeezed");
    }
}

int main(void) {
    the_frames_2d();
    points_as_packets();
    the_hud_by_side();
    left_alone();
    the_shadow_mask();
    cut_at_the_edge();
    if (failures != 0) {
        return 1;
    }
    printf("gs_squeeze_test: ok\n");
    return 0;
}
