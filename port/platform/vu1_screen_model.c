/* VU1's MSCAL 0x678 in C (vu1_insn.h): a model's overlay drawn over the screen (ScreenFx_DrawModelOverlay, a
   model's kagg records): each triangle that faces away from the light, with its edges drawn out along it (a shadow
   volume's sides), each side kicked as a packet.

   At TOP the triangles, three qwords each (12.4 positions, w the bone: its matrix at 24 + 4 * bone); at TOP + 0x121
   and TOP + 0x132 two buffers of a 17-qword packet, used in turn, each a GIF tag the game puts there, then (the first)
   the triangle count less one (1.x), the screen's centre (2) and scale (4), the colours (3, 5) and the light's
   direction (16). Fixed memory: the clip matrix 4-7, the screen matrix 8-11; 0x115's set-up runs first.

   What does not wait (vu1_insn.h's top), as the interpreter has it: the clip flag 0x710's FCGET reads is 0x70B's
   and 0x70C's CLIPs; the MAC flag each FMAND reads is the one an FMAC instruction four or more cycles before set
   (an MADD's read of ACC does not wait), named where it is read. */
#include <stdint.h>

#include "port/draw_record.h"
#include "vu1_insn.h"

/* ---- 0x702: a point and its extrusion, clipped and to the screen -------------------------------- */
/* 0x746: vf27 and vf28 (clip space) to the screen, scaled about its centre, in 12.4 */
static void to_screen(Vu *v) {
    static const int screen[4] = {20, 21, 22, 23};

    transform(v, 27, screen, 27, bc(v, 27, FW)); /* 746-749 */
    fop(v, ACC, M_ALL, A_MUL, v->vf[20], bc(v, 28, FX)); /* 74A */
    div_q(v, v->vf[0][3], v->vf[27][3]);
    fmadd(v, ACC, M_ALL, v->vf[21], bc(v, 28, FY)); /* 74B-74D */
    fmadd(v, ACC, M_ALL, v->vf[22], bc(v, 28, FZ));
    fmadd(v, 28, M_ALL, v->vf[23], bc(v, 28, FW));
    fop(v, 27, M_ALL, A_MUL, v->vf[27], v4_splat(v->q)); /* 74E waitq, 74F */
    div_q(v, v->vf[0][3], v->vf[28][3]);  /* 750 */
    fop(v, 28, M_ALL, A_MUL, v->vf[28], v4_splat(v->q)); /* 751 waitq, 752 */
    fop(v, 27, M_ALL, A_SUB, v->vf[27], v->vf[16]); /* 753-758 */
    fop(v, 28, M_ALL, A_SUB, v->vf[28], v->vf[16]);
    fop(v, 27, M_ALL, A_MUL, v->vf[27], v->vf[17]);
    fop(v, 28, M_ALL, A_MUL, v->vf[28], v->vf[17]);
    fop(v, 27, M_ALL, A_ADD, v->vf[27], v->vf[16]);
    fop(v, 28, M_ALL, A_ADD, v->vf[28], v->vf[16]);
    ftoi(v, 27, M_ALL, 27, 4);            /* 759-75A */
    ftoi(v, 28, M_ALL, 28, 4);
}

/* 0x71F-0x73F, one axis: how far along the edge vf28 crosses the plane it is outside (vf31's field), from the sums
   of the distances to the planes (vf05 the + plane's, vf29 the - plane's) */
static void plane_fraction(Vu *v, int field) {
    uint16_t plus = (uint16_t)(1u << (2 * field));
    int mask = 8 >> field;
    uint16_t out_plus;

    v->vi[10] = plus;                     /* 71F / 72A / 735 */
    v->vi[1] = v->vi[4] & v->vi[10];
    v->vi[10] = (uint16_t)(plus << 1);
    out_plus = v->vi[1];                  /* 722 / 72D / 738 ibne */
    v->vi[1] = v->vi[4] & v->vi[10];      /* its delay slot */
    if (out_plus == 0) {
        fop(v, 5, mask, A_MUL, v->vf[29], bc(v, 0, FW)); /* 724 / 72F / 73A */
        fop(v, 3, mask, A_MUL, v->vf[4], bc(v, 0, FW));  /* 725 / 730 / 73B ibeq */
        if (v->vi[1] == 0) {
            return;                       /* inside both */
        }
    }
    div_q(v, v->vf[0][3], v->vf[5][field]); /* 727 / 732 / 73D */
    fop(v, 31, mask, A_MUL, v->vf[3], v4_splat(v->q)); /* 728 waitq, 729 / 734 / 73F */
}

/* 0x702: vf24 (from TOP's space) and vf24 + the light's direction, into clip space (vf27, vf28) and to the screen.
   Returns 0 (after 0x714, its delay slot) when vf27 is outside: the triangle is dropped, the program going on at
   0x6FE. Behind the camera, vf28 is moved to the plane z = 1 (0x71A-0x71E) until it is not; outside the screen,
   back along the edge to it (0x71F-0x745). */
static int extrude(Vu *v) {
    static const int clip[4] = {12, 13, 14, 15};

    fop(v, 28, M_XYZ, A_ADD, v->vf[24], v->vf[30]); /* 702 */
    transform(v, 27, clip, 24, bc(v, 0, FW)); /* 703-706 */
    transform(v, 28, clip, 28, bc(v, 0, FW)); /* 707-70A */
    for (;;) {
        unsigned mac_713;
        uint16_t outside;

        clipw(v, 27);                     /* 70B-70C */
        clipw(v, 28);
        fop(v, 5, M_XYZ, A_SUB, v->vf[27], bc(v, 27, FW)); /* 70D-710 */
        fop(v, 3, M_XYZ, A_SUB, v->vf[28], bc(v, 28, FW));
        fop(v, 29, M_XYZ, A_ADD, v->vf[27], bc(v, 27, FW));
        v->vi[10] = 0xFC0;
        fop(v, 4, M_XYZ, A_ADD, v->vf[28], bc(v, 28, FW));
        v->vi[4] = (uint16_t)(v->clip & 0xFFF); /* 710 fcget: 70B's (bits 6-11) and 70C's */
        vabs(v, 5, M_XYZ, 5);             /* 711 */
        v->vi[1] = v->vi[4] & v->vi[10];
        vabs(v, 3, M_XYZ, 3);             /* 712 */
        v->vi[10] = 0x3F;
        fop(v, 31, M_W, A_MUL, v->vf[28], bc(v, 0, FW)); /* 713 ibne vi01 */
        mac_713 = mac_flag(v);
        outside = v->vi[1];
        vabs(v, 29, M_XYZ, 29);           /* 714, the delay slot */
        v->vi[1] = v->vi[4] & v->vi[10];
        if (outside != 0) {
            return 0;
        }
        vabs(v, 4, M_XYZ, 4);             /* 715 */
        v->vi[10] = 0x10;
        fop(v, 31, M_Z, A_SUB, v->vf[27], bc(v, 28, FZ)); /* 716 ibeq vi01 */
        outside = v->vi[1];
        fop(v, 31, M_X, A_ADD, v->vf[2], bc(v, 27, FZ)); /* 717, the delay slot */
        v->vi[10] = (uint16_t)(mac_713 & v->vi[10]); /* fmand: 713's S.w, 4 cycles on (716's not yet) */
        if (outside == 0) {
            to_screen(v);                 /* 746 */
            return 1;
        }
        fop(v, 31, M_Y, A_SUB, v->vf[1], bc(v, 28, FZ)); /* 718 ibeq vi10 */
        if (v->vi[10] == 0) {
            break;                        /* 71F: in front of the camera */
        }
        div_q(v, v->vf[0][3], v->vf[31][2]); /* 71A */
        fop(v, 31, M_XY, A_MUL, v->vf[31], v4_splat(v->q)); /* 71B waitq, 71C */
        fop(v, ACC, M_ALL, A_MUL, v->vf[27], bc(v, 31, FY)); /* 71D b 0x70B */
        fmadd(v, 28, M_ALL, v->vf[28], bc(v, 31, FX)); /* 71E, the delay slot */
    }
    fop(v, 5, M_XYZ, A_ADD, v->vf[3], v->vf[5]); /* 71F */
    fop(v, 29, M_XYZ, A_ADD, v->vf[4], v->vf[29]); /* 720 */
    fop(v, 31, M_ALL, A_SUB, v->vf[0], v->vf[0]); /* 723, the delay slot of 722's ibne */
    plane_fraction(v, FX);
    plane_fraction(v, FY);
    plane_fraction(v, FZ);
    vmax(v, 31, M_ALL, v->vf[31], bc(v, 31, FX)); /* 740-742: the farthest */
    vmax(v, 31, M_ALL, v->vf[31], bc(v, 31, FY));
    vmax(v, 31, M_ALL, v->vf[31], bc(v, 31, FZ));
    fop(v, 3, M_ALL, A_SUB, v->vf[1], bc(v, 31, FX)); /* 743 */
    fop(v, ACC, M_ALL, A_MUL, v->vf[27], bc(v, 31, FZ)); /* 744 */
    fmadd(v, 28, M_ALL, v->vf[28], bc(v, 3, FZ)); /* 745 */
    to_screen(v);
    return 1;
}

/* ---- MSCAL 0x678 ------------------------------------------------------------------------------- */
/* 0x6B9-0x6C6: the three corners and their extrusions into the packet (4, 6, 8, 9, 11, 12 and 1, 2, 14, 16);
   returns 0 when a corner is outside (the triangle dropped) */
static int extrude_corners(Vu *v) {
    v->vi[15] = 0x6BB;                    /* 6B9 jalr vi13 (0x702) */
    if (!extrude(v)) {
        return 0;
    }
    fop(v, 24, M_ALL, A_MUL, v->vf[25], bc(v, 0, FW)); /* 6BB */
    sq(v, M_ALL, 27, AT(6, 4));
    sq(v, M_ALL, 28, AT(6, 6));           /* 6BC */
    v->vi[15] = 0x6BF;                    /* 6BD jalr */
    sq(v, M_ALL, 28, AT(6, 14));          /* 6BE, its delay slot */
    if (!extrude(v)) {
        return 0;
    }
    fop(v, 24, M_ALL, A_MUL, v->vf[26], bc(v, 0, FW)); /* 6BF */
    sq(v, M_ALL, 27, AT(6, 8));
    sq(v, M_ALL, 27, AT(6, 1));           /* 6C0-6C1 */
    sq(v, M_ALL, 28, AT(6, 9));
    v->vi[15] = 0x6C4;                    /* 6C2 jalr */
    sq(v, M_ALL, 28, AT(6, 16));          /* 6C3, its delay slot */
    if (!extrude(v)) {
        return 0;
    }
    sq(v, M_ALL, 27, AT(6, 11));          /* 6C4-6C6 */
    sq(v, M_ALL, 27, AT(6, 2));
    sq(v, M_ALL, 28, AT(6, 12));
    return 1;
}

/* 0x6C7-0x6F6: each side's two triangles (the corners and extrusions as 12.4 on the screen) judged by their
   facing on the screen: one facing away gets the second colour (18) in place of the first (19) */
static void colour_sides(Vu *v) {
    unsigned mac_6d7, mac_6da, mac_6dc, mac_6e5;
    int same;

    lq(v, 27, AT(6, 6));                  /* 6C7-6C9 */
    lq(v, 28, AT(6, 9));
    lq(v, 29, AT(6, 12));
    itof(v, 27, M_ALL, 27, 4);            /* 6CA */
    lq(v, 24, AT(6, 4));
    itof(v, 28, M_ALL, 28, 4);            /* 6CB */
    lq(v, 25, AT(6, 8));
    itof(v, 29, M_ALL, 29, 4);            /* 6CC */
    lq(v, 26, AT(6, 11));
    itof(v, 24, M_ALL, 24, 4);            /* 6CD */
    lq(v, 3, AT(6, 6));
    itof(v, 25, M_ALL, 25, 4);            /* 6CE */
    lq(v, 4, AT(6, 9));
    itof(v, 26, M_ALL, 26, 4);            /* 6CF */
    lq(v, 5, AT(6, 12));
    fop(v, 27, M_ALL, A_SUB, v->vf[27], v->vf[24]); /* 6D0 */
    v->vi[4] = 0x20;                      /* (S.z) */
    fop(v, 28, M_ALL, A_SUB, v->vf[28], v->vf[25]); /* 6D1 */
    sq(v, M_ALL, 19, AT(6, 7));
    fop(v, 29, M_ALL, A_SUB, v->vf[29], v->vf[26]); /* 6D2 */
    sq(v, M_ALL, 19, AT(6, 10));
    fop(v, 31, M_ALL, A_SUB, v->vf[24], v->vf[26]); /* 6D3 */
    sq(v, M_ALL, 19, AT(6, 5));
    fop(v, 24, M_ALL, A_SUB, v->vf[25], v->vf[24]); /* 6D4 */
    sq(v, M_ALL, 19, AT(6, 13));
    fop(v, 25, M_ALL, A_SUB, v->vf[26], v->vf[25]); /* 6D5 */
    sq(v, M_ALL, 19, AT(6, 15));
    opmula(v, 29, 31);                    /* 6D6 */
    sq(v, M_ALL, 19, AT(6, 3));
    opmsub(v, 29, 31, 29);                /* 6D7 */
    mac_6d7 = mac_flag(v);
    itof(v, 3, M_ALL, 3, 4);              /* 6D8 */
    opmula(v, 27, 24);                    /* 6D9 */
    lq(v, 26, AT(6, 11));
    opmsub(v, 27, 24, 27);                /* 6DA: reads vf24 before the load */
    mac_6da = mac_flag(v);
    lq(v, 24, AT(6, 4));
    opmula(v, 28, 25);                    /* 6DB */
    v->vi[1] = (uint16_t)(mac_6d7 & v->vi[4]); /* fmand: 6D7's (6D9's not yet) */
    opmsub(v, 28, 25, 28);                /* 6DC */
    mac_6dc = mac_flag(v);
    lq(v, 25, AT(6, 8));
    same = v->vi[1] == v->vi[4];          /* 6DD ibne */
    itof(v, 4, M_ALL, 4, 4);
    itof(v, 5, M_ALL, 5, 4);              /* 6DE, the delay slot */
    v->vi[1] = (uint16_t)(mac_6da & v->vi[4]); /* fmand: 6DA's */
    if (same) {
        sq(v, M_ALL, 18, AT(6, 13));      /* 6DF-6E0 */
        sq(v, M_ALL, 18, AT(6, 5));
    }
    fop(v, 3, M_ALL, A_SUB, v->vf[3], v->vf[5]); /* 6E1 ibne */
    same = v->vi[1] == v->vi[4];
    fop(v, 4, M_ALL, A_SUB, v->vf[4], v->vf[5]); /* 6E2, the delay slot */
    v->vi[1] = (uint16_t)(mac_6dc & v->vi[4]); /* fmand: 6DC's */
    if (same) {
        sq(v, M_ALL, 18, AT(6, 7));       /* 6E3 */
    }
    opmula(v, 4, 3);                      /* 6E4 ibne */
    same = v->vi[1] == v->vi[4];
    opmsub(v, 3, 3, 4);                   /* 6E5, the delay slot */
    mac_6e5 = mac_flag(v);
    if (same) {
        sq(v, M_ALL, 18, AT(6, 10));      /* 6E6 */
    }
    itof(v, 24, M_ALL, 24, 4);            /* 6E7-6E9 */
    itof(v, 25, M_ALL, 25, 4);
    itof(v, 26, M_ALL, 26, 4);
    v->vi[1] = (uint16_t)(mac_6e5 & v->vi[4]); /* 6EA fmand: 6E5's */
    fop(v, 24, M_ALL, A_SUB, v->vf[25], v->vf[24]); /* 6EB ibne */
    same = v->vi[1] == v->vi[4];
    fop(v, 26, M_ALL, A_SUB, v->vf[26], v->vf[25]); /* 6EC, the delay slot */
    if (same) {
        sq(v, M_ALL, 18, AT(6, 15));      /* 6ED */
    }
    opmula(v, 26, 24);                    /* 6EE */
    opmsub(v, 24, 24, 26);                /* 6EF */
    v->vi[1] = (uint16_t)(mac_flag(v) & v->vi[4]); /* 6F3 fmand: 6EF's */
    if (v->vi[1] != v->vi[4]) {           /* 6F4 ibeq */
        sq(v, M_ALL, 18, AT(6, 3));       /* 6F6 */
    }
}

uint32_t vu1_screen_model_run(Vu *v, uint32_t pc, uint32_t top) {
    static const int bone[4] = {6, 7, 8, 9};
    int corner, again;
    uint32_t triangle = 0;

    (void)pc;
    v->vi[4] = 0x115;                     /* 678 */
    v->vi[15] = 0x67C;                    /* 67A jalr */
    v->vi[5] = (uint16_t)top;             /* 67B, its delay slot: xtop */
    vu1_mesh_setup(v, top);
    fop(v, 1, M_XYZ, A_ADD, v->vf[0], bc(v, 0, FW)); /* 67C */
    v->vi[6] = (uint16_t)(v->vi[5] + 0x121);
    fop(v, 1, M_W, A_MUL, v->vf[0], bc(v, 0, FW)); /* 67D */
    v->vi[2] = ilw(v, AT(6, 1), FX);
    fop(v, 2, M_ALL, A_SUB, v->vf[0], bc(v, 0, FW)); /* 67E */
    v->vi[3] = 0x11;
    lq(v, 16, AT(6, 2));                  /* 67F-684 */
    lq(v, 17, AT(6, 4));
    lq(v, 30, AT(6, 16));
    v->vi[13] = 0x702;
    lq(v, 18, AT(6, 3));
    lq(v, 19, AT(6, 5));
    lq(v, 20, 8);                         /* 685-68C */
    lq(v, 21, 9);
    lq(v, 22, 10);
    lq(v, 23, 11);
    lq(v, 12, 4);
    lq(v, 13, 5);
    lq(v, 14, 6);
    lq(v, 15, 7);
    do {
        lq(v, 24, v->vi[5]++);            /* 68D-68F lqi: the triangle */
        lq(v, 25, v->vi[5]++);
        lq(v, 26, v->vi[5]++);
        /* 690-6A8: each corner by its bone, the bone's index read as the corner before is turned */
        for (corner = 0; corner < 3; corner++) {
            v->vi[1] = mtir(v, 24 + corner, FW);
            v->vi[10] = (uint16_t)(v->vi[1] + v->vi[1]);
            v->vi[10] = (uint16_t)(v->vi[10] + v->vi[10]);
            if (corner == 0) {
                itof(v, 24, M_XYZ, 24, 4); /* 690-692 */
                itof(v, 25, M_XYZ, 25, 4);
                itof(v, 26, M_XYZ, 26, 4);
            } else {
                transform(v, 24 + corner - 1, bone, 24 + corner - 1, bc(v, 0, FW)); /* 697-69A, 69E-6A1 */
            }
            lq(v, 6, AT(10, 24));         /* 693-696, 69A-69D, 6A1-6A4 */
            lq(v, 7, AT(10, 25));
            lq(v, 8, AT(10, 26));
            lq(v, 9, AT(10, 27));
        }
        transform(v, 26, bone, 26, bc(v, 0, FW)); /* 6A5-6A8 */
        fop(v, 27, M_ALL, A_SUB, v->vf[25], v->vf[24]); /* 6A9-6AA: two edges */
        fop(v, 28, M_ALL, A_SUB, v->vf[26], v->vf[24]);
        opmula(v, 27, 28);                /* 6AB-6AC: the normal */
        opmsub(v, 29, 28, 27);
        fop(v, ACC, M_X, A_MUL, v->vf[29], v->vf[30]); /* 6AD-6B1: its dot with the light */
        mr32(v, 29, 29);
        fmadd(v, ACC, M_X, v->vf[29], bc(v, 30, FY));
        mr32(v, 29, 29);
        fmadd(v, ACC, M_X, v->vf[29], bc(v, 30, FZ));
        v->vi[4] = 0x80;                  /* 6B4 */
        v->vi[1] = (uint16_t)(mac_flag(v) & v->vi[4]); /* 6B5 fmand: 6B1's S.x */
        if (v->vi[1] == v->vi[4] && extrude_corners(v)) { /* 6B7 ibne: facing away from the light */
            colour_sides(v);
            if (port_draw_check_on()) {
                PortDrawShadowKick kick = {triangle, v->vi[6]};

                port_draw_check_shadow(v->data, kick); /* (the draw records' maths: port/include/port/draw_record.h) */
            }
            vu1_xgkick(v->vi[6]);         /* 6FB */
            v->vi[6] = (uint16_t)(v->vi[6] + v->vi[3]); /* 6FC-6FD: the other buffer */
            v->vi[3] = (uint16_t)(0 - v->vi[3]);
        }
        triangle++;
        again = (int16_t)v->vi[2] > 0;    /* 6FE ibgtz */
        v->vi[2]--;                       /* 6FF, its delay slot */
    } while (again);
    return 0x702;                         /* (700's E bit, 701 its delay slot) */
}
