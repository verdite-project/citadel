/* VU1's billboard programs in C (vu1_insn.h): the effects' particles, each a square turned to face the screen.

   MSCAL 0x4EE (vu1_billboard_addr; SfxDraw's particles, one at a time): at TOP an offset (z 200 for a raised
   particle), at TOP + 1 a GIF tag (NLOOP the particles, NREG 10), then three qwords a particle: its position
   (w the cosine of its turn), its S T (x y one corner, z w the other), and its size (x y), colour (z) and flags
   (w: 0x800 drawn, 0x1000 its S T turned over, 0x1FF8 the GIF tag's bits). Each particle in view becomes ten
   qwords from TOP + 0x42: a tag, RGBAQ, then S T and XYZ2 for its four corners as a strip, the square turned
   by its angle; the drawn ones are kicked after a copy of the tag at TOP + 0x41 (NLOOP how many, EOP).
   MSCAL 0x4E2 (vu1_entry_2710_addr, which nothing in the game calls): the same without the offset or the turn,
   its tag at TOP, six qwords a particle (a sprite: two corners) from TOP + 0x3B.
   Fixed memory: the screen matrix 0-3, the clip matrix 4-7, the size's rows 12-13.

   The clip flag each FCGET/FCAND reads is that particle's own CLIP's (0x51E or 0x56C, 5 cycles and more before),
   Q each MULQ reads its own DIV's, P the MFP its ESQRT's (13 cycles on, 12 due). */
#include <stdint.h>

#include "port/draw_record.h"
#include "vu1_insn.h"

#define ENTRY_SPRITES 0x4E2

/* 0x4FB / 0x53F: the counts and matrices; vi12 the first particle, vi04 the output before it */
static void billboard_setup(Vu *v, uint16_t output_offset, uint16_t output_step) {
    fop(v, 19, M_ALL, A_SUB, v->vf[0], v->vf[0]); /* 4FB / 53F */
    v->vi[12] = (uint16_t)(v->vi[5] + 1);
    v->vi[4] = (uint16_t)(v->vi[5] + output_offset);
    v->vi[11] = ilw(v, v->vi[5], FX);     /* 4FD / 541 ilwr */
    v->vi[3] = 0x7FFF;
    v->vi[11] = v->vi[3] & v->vi[11];
    v->vi[3] = (uint16_t)(v->vi[3] + 1);
    v->vi[2] = 1;
    v->vi[8] = output_step;               /* 502 / 546: 6 or 4, the XYZ2 register's id in the corner tag */
    lq(v, 20, 0);                         /* 503-50C / 547-550 */
    lq(v, 21, 1);
    lq(v, 22, 2);
    lq(v, 23, 3);
    lq(v, 27, 4);
    lq(v, 28, 5);
    lq(v, 29, 6);
    lq(v, 30, 7);
    lq(v, 25, 12);
    lq(v, 26, 13);
}

/* 0x537: the drawn ones' tag (NLOOP how many, EOP) at TOP + 0x40 after the program's own; returns 0 when none
   was drawn (the program ends at 0x5B7, nothing kicked) */
static int billboard_tag(Vu *v) {
    uint16_t drawn;

    lq(v, 24, AT(5, 0));                  /* 537 */
    v->vi[4] = (uint16_t)(v->vi[5] + 0x40);
    drawn = v->vi[9];
    v->vi[9] |= v->vi[3];                 /* 53A, the delay slot of 539's ibeq */
    if (drawn == 0) {
        return 0;
    }
    sq(v, M_ALL, 24, AT(4, 0));           /* 53B */
    isw(v, AT(4, 0), FX, v->vi[9]);
    return 1;                             /* 53D jr */
}

/* ---- MSCAL 0x4E2: sprites --------------------------------------------------------------------- */
static void sprites(Vu *v) {
    lq(v, 2, AT(12, 0));                  /* 50F-511 */
    lq(v, 3, AT(12, 1));
    lq(v, 4, AT(12, 2));
    v->vi[9] = 0;
    fop(v, ACC, M_ALL, A_MUL, v->vf[20], bc(v, 2, FX)); /* 513 */
    move(v, 19, M_XY, 0);
    fmadd(v, ACC, M_ALL, v->vf[21], bc(v, 2, FY)); /* 514 */
    v->vi[7] = 0x1FF8;
    fmadd(v, ACC, M_ALL, v->vf[22], bc(v, 2, FZ)); /* 515 */
    fmadd(v, 10, M_ALL, v->vf[23], bc(v, 0, FW)); /* 516: the first position on the screen */
    /* 517-532, pipelined: the next position is placed as this one is judged; the stores are a particle behind */
    do {
        fop(v, ACC, M_ALL, A_MUL, v->vf[27], bc(v, 2, FX)); /* 517 */
        lq(v, 4, AT(12, 2));
        fmadd(v, ACC, M_ALL, v->vf[28], bc(v, 2, FY)); /* 518 */
        lq(v, 3, AT(12, 1));
        fmadd(v, ACC, M_ALL, v->vf[29], bc(v, 2, FZ)); /* 519 */
        sq(v, M_ALL, 15, AT(4, 3));
        fmadd(v, 8, M_ALL, v->vf[30], bc(v, 0, FW)); /* 51A: in clip space */
        div_q(v, v->vf[0][3], v->vf[10][3]);
        fop(v, ACC, M_ALL, A_MUL, v->vf[25], bc(v, 4, FX)); /* 51B: the size */
        sq(v, M_ALL, 18, AT(4, 5));
        fop(v, 14, M_X, A_ADD, v->vf[0], bc(v, 3, FZ)); /* 51C */
        v->vi[12] = (uint16_t)(v->vi[12] + 3);
        fmadd(v, 6, M_ALL, v->vf[26], bc(v, 4, FY)); /* 51D */
        lq(v, 2, AT(12, 0));
        clipw(v, 8);                      /* 51E */
        v->vi[10] = mtir(v, 4, FW);
        fop(v, 19, M_X, A_ADD, v->vf[0], bc(v, 4, FZ)); /* 51F */
        move(v, 11, M_XY, 3);
        fop(v, 14, M_Y, A_ADD, v->vf[0], bc(v, 3, FW)); /* 520 */
        v->vi[11]--;
        fop(v, 7, M_ALL, A_MUL, v->vf[10], v4_splat(v->q)); /* 521 */
        mfir(v, 19, M_Z, v->vi[2]);
        fop(v, 5, M_ALL, A_MUL, v->vf[6], v4_splat(v->q)); /* 522 */
        v->vi[10] = v->vi[7] & v->vi[10];
        fop(v, ACC, M_ALL, A_MUL, v->vf[20], bc(v, 2, FX)); /* 523: the next position */
        v->vi[1] = (uint16_t)(v->clip & 0xFFF); /* fcget */
        fmadd(v, ACC, M_ALL, v->vf[21], bc(v, 2, FY)); /* 524 */
        v->vi[1] = (v->clip & 0x3Fu) != 0; /* fcand 0x3F: outside a plane */
        fmadd(v, ACC, M_ALL, v->vf[22], bc(v, 2, FZ)); /* 525 */
        v->vi[13] = 0x800;
        fmadd(v, 10, M_ALL, v->vf[23], bc(v, 0, FW)); /* 526 ibne vi01 */
        v->vi[13] = v->vi[10] & v->vi[13]; /* 527, the delay slot */
        if (v->vi[1] == 0) {
            uint16_t shown = v->vi[13];   /* 529 ibeq vi13 */

            v->vi[10] = v->vi[8] | v->vi[10]; /* 52A, the delay slot */
            if (shown != 0) {
                fop(v, 15, M_ALL, A_SUB, v->vf[7], v->vf[5]); /* 52B: the corners */
                sq(v, M_ALL, 12, AT(4, 2));
                fop(v, 18, M_ALL, A_ADD, v->vf[7], v->vf[5]); /* 52C */
                sq(v, M_ALL, 13, AT(4, 4));
                ftoi(v, 12, M_ALL, 11, 4); /* 52D */
                v->vi[9]++;
                ftoi(v, 13, M_ALL, 14, 4); /* 52E */
                v->vi[4] = (uint16_t)(v->vi[4] + 6);
                ftoi(v, 15, M_ALL, 15, 4); /* 52F */
                isw(v, AT(4, 0), FX, v->vi[10]);
                ftoi(v, 18, M_ALL, 18, 4); /* 530 */
                sq(v, M_ALL, 19, AT(4, 1));
            }
        }
        sq(v, M_ALL, 12, AT(4, 2));       /* 532, the delay slot of 531's ibne */
    } while (v->vi[11] != 0);
    sq(v, M_ALL, 13, AT(4, 4));           /* 533-535 */
    sq(v, M_ALL, 15, AT(4, 3));
    sq(v, M_ALL, 18, AT(4, 5));
}

/* ---- MSCAL 0x4EE: billboards ------------------------------------------------------------------ */
/* 0x581-0x592: a corner (x y) turned by (cos, sin): x = c.x cos - c.y sin (the sum of vf05's x and y), y = c.x sin
   + c.y cos (vf06's) */
static void corner_x(Vu *v, int corner) {
    fop(v, corner, M_X, A_ADD, v->vf[5], bc(v, 5, FY));
}

static void corner_y(Vu *v, int corner) {
    fop(v, corner, M_Y, A_ADD, v->vf[6], bc(v, 6, FX));
}

/* 0x5A5-0x5B0: the corners' S T (vf11-vf14, turned over or not) and XYZ2s */
static void store_corners(Vu *v) {
    static const int st[2][4] = {{14, 13, 12, 11}, {11, 12, 13, 14}};
    const int *order = st[v->vi[7] != 0]; /* 5A3 ibne vi07: 0x1000 */
    int k;

    for (k = 0; k < 4; k++) {
        sq(v, M_ALL, order[k], AT(4, 2 + 2 * k));
    }
    sq(v, M_ALL, 18, AT(4, 9));
}

static void billboards(Vu *v, uint32_t top) {
    int c;

    fop(v, 7, M_ALL, A_SUB, v->vf[0], v->vf[0]); /* 553 */
    lq(v, 2, v->vi[12]++);
    lq(v, 3, v->vi[12]++);                /* 554-555 lqi */
    lq(v, 4, v->vi[12]++);
    move(v, 19, M_XY, 0);                 /* 556 */
    fop(v, 8, M_ALL, A_SUB, v->vf[0], v->vf[0]); /* 557 */
    move(v, 7, M_W, 2);
    v->vi[9] = 0;                         /* 558 */
    v->vi[6] = 0x1FF8;
    fop(v, 7, M_X, A_ADD, v->vf[0], bc(v, 7, FW)); /* 55B: cos */
    fop(v, 7, M_W, A_MUL, v->vf[7], v->vf[7]); /* 55C */
    fop(v, 7, M_W, A_SUB, v->vf[0], v->vf[7]); /* 560: 1 - cos^2 */
    /* 561-5B2, pipelined: the next particle is loaded as this one is placed */
    do {
        fop(v, ACC, M_ALL, A_MUL, v->vf[20], bc(v, 2, FX)); /* 561 */
        v->vi[7] = 0x1000;
        fmadd(v, ACC, M_ALL, v->vf[21], bc(v, 2, FY)); /* 562 */
        fmadd(v, ACC, M_ALL, v->vf[22], bc(v, 2, FZ)); /* 563 */
        v->vi[10] = mtir(v, 4, FW);
        fmadd(v, 10, M_ALL, v->vf[23], bc(v, 0, FW)); /* 564: on the screen */
        v->p = vf_sqrt(v->vf[7][3]);      /* esqrt: sin */
        fop(v, ACC, M_ALL, A_MUL, v->vf[27], bc(v, 2, FX)); /* 565 */
        fmadd(v, ACC, M_ALL, v->vf[28], bc(v, 2, FY)); /* 566 */
        mfir(v, 19, M_Z, v->vi[2]);
        fmadd(v, ACC, M_ALL, v->vf[29], bc(v, 2, FZ)); /* 567 */
        fmadd(v, 8, M_ALL, v->vf[30], bc(v, 0, FW)); /* 568: in clip space */
        div_q(v, v->vf[0][3], v->vf[10][3]);
        fop(v, ACC, M_ALL, A_MUL, v->vf[25], bc(v, 4, FX)); /* 569: the size */
        lq(v, 2, v->vi[12]++);
        fmadd(v, 6, M_ALL, v->vf[26], bc(v, 4, FY)); /* 56A */
        move(v, 11, M_XY, 3);
        fop(v, 19, M_X, A_ADD, v->vf[0], bc(v, 4, FZ)); /* 56B */
        move(v, 12, M_X, 3);
        clipw(v, 8);                      /* 56C */
        move(v, 13, M_Y, 3);
        ftoi(v, 11, M_ALL, 11, 4);        /* 56D */
        move(v, 7, M_W, 2);
        fop(v, 14, M_X, A_ADD, v->vf[0], bc(v, 3, FZ)); /* 56E */
        v->vi[7] &= v->vi[10];
        fop(v, 10, M_ALL, A_MUL, v->vf[10], v4_splat(v->q)); /* 56F */
        fop(v, 5, M_ALL, A_MUL, v->vf[6], v4_splat(v->q)); /* 570 */
        v->vi[11]--;
        fop(v, 12, M_Y, A_ADD, v->vf[0], bc(v, 3, FW)); /* 571 */
        put(v, 7, M_Y, v4_splat(v->p));   /* mfp */
        fop(v, 13, M_X, A_ADD, v->vf[0], bc(v, 3, FZ)); /* 572 */
        move(v, 8, M_XY, 7);              /* (cos, sin) */
        fop(v, 14, M_Y, A_ADD, v->vf[0], bc(v, 3, FW)); /* 573 */
        move(v, 17, M_X, 5);
        fop(v, 7, M_X, A_ADD, v->vf[0], bc(v, 7, FW)); /* 574: the next one's cos */
        move(v, 16, M_Y, 5);
        fop(v, 7, M_W, A_MUL, v->vf[7], v->vf[7]); /* 575 */
        lq(v, 3, v->vi[12]++);
        fop(v, 15, M_ALL, A_SUB, v->vf[0], v->vf[5]); /* 576: the corners (-x -y) (x -y) (-x y) (x y) */
        lq(v, 4, v->vi[12]++);
        fop(v, 16, M_X, A_SUB, v->vf[0], bc(v, 5, FX)); /* 577 */
        v->vi[1] = (uint16_t)(v->clip & 0xFFF); /* fcget */
        fop(v, 17, M_Y, A_SUB, v->vf[0], bc(v, 5, FY)); /* 578 */
        v->vi[1] = (v->clip & 0x3Fu) != 0; /* fcand 0x3F: outside a plane */
        fop(v, 18, M_ALL, A_ADD, v->vf[0], v->vf[5]); /* 579 */
        v->vi[13] = 0x800;
        fop(v, 9, M_Y, A_ADD, v->vf[0], bc(v, 8, FX)); /* 57A: (-sin, cos) */
        v->vi[13] = v->vi[10] & v->vi[13];
        fop(v, 9, M_X, A_SUB, v->vf[0], bc(v, 8, FY)); /* 57B ibne vi01 */
        fop(v, 7, M_W, A_SUB, v->vf[0], v->vf[7]); /* 57C, the delay slot */
        if (v->vi[1] != 0) {
            continue;                     /* to 5B1 */
        }
        fop(v, 5, M_ALL, A_MUL, v->vf[15], v->vf[8]); /* 57D ibeq vi13 */
        ftoi(v, 12, M_ALL, 12, 4);        /* 57E, the delay slot */
        if (v->vi[13] == 0) {
            continue;                     /* not drawn */
        }
        fop(v, 6, M_ALL, A_MUL, v->vf[15], v->vf[9]); /* 57F */
        ftoi(v, 13, M_ALL, 13, 4);        /* 580 */
        corner_x(v, 15);                  /* 581 */
        fop(v, 5, M_ALL, A_MUL, v->vf[16], v->vf[8]); /* 582 */
        corner_y(v, 15);                  /* 583 */
        fop(v, 6, M_ALL, A_MUL, v->vf[16], v->vf[9]); /* 584 */
        ftoi(v, 14, M_ALL, 14, 4);        /* 585 */
        corner_x(v, 16);                  /* 586 */
        fop(v, 5, M_ALL, A_MUL, v->vf[17], v->vf[8]); /* 587 */
        corner_y(v, 16);                  /* 588 */
        fop(v, 6, M_ALL, A_MUL, v->vf[17], v->vf[9]); /* 589 */
        fop(v, 15, M_ALL, A_ADD, v->vf[10], v->vf[15]); /* 58A: about the particle's place */
        corner_x(v, 17);                  /* 58B */
        fop(v, 5, M_ALL, A_MUL, v->vf[18], v->vf[8]); /* 58C */
        corner_y(v, 17);                  /* 58D */
        fop(v, 6, M_ALL, A_MUL, v->vf[18], v->vf[9]); /* 58E */
        fop(v, 16, M_ALL, A_ADD, v->vf[10], v->vf[16]); /* 58F */
        corner_x(v, 18);                  /* 590 */
        v->vi[10] = v->vi[8] | v->vi[10];
        fop(v, 17, M_ALL, A_ADD, v->vf[10], v->vf[17]); /* 591 */
        v->vi[4] = (uint16_t)(v->vi[4] + 10);
        corner_y(v, 18);                  /* 592 */
        v->vi[9]++;
        isw(v, AT(4, 0), FX, v->vi[10]);  /* 593-595: the corners' tag, RGBAQ */
        sq(v, M_ALL, 19, AT(4, 1));
        isw(v, AT(4, 3), FW, v->vi[3]);
        v->vi[13] = (uint16_t)top;        /* 596 xtop */
        lq(v, 31, AT(13, 0));             /* 597: the offset */
        for (c = 15; c <= 18; c++) {      /* 598-59B */
            fop(v, c, M_Z, A_ADD, v->vf[c], bc(v, 31, FZ));
        }
        ftoi(v, 15, M_ALL, 15, 4);        /* 59C-59E */
        ftoi(v, 16, M_ALL, 16, 4);
        ftoi(v, 17, M_ALL, 17, 4);
        fop(v, 18, M_ALL, A_ADD, v->vf[10], v->vf[18]); /* 59F */
        isw(v, AT(4, 5), FW, v->vi[3]);
        sq(v, M_XYZ, 15, AT(4, 3));       /* 5A0-5A2 */
        sq(v, M_XYZ, 16, AT(4, 5));
        sq(v, M_ALL, 17, AT(4, 7));
        ftoi(v, 18, M_ALL, 18, 4);        /* 5A3 */
        store_corners(v);
    } while (v->vi[11] != 0);
}

uint32_t vu1_billboard_run(Vu *v, uint32_t pc, uint32_t top) {
    v->vi[5] = (uint16_t)top;             /* 4E2 / 4EE xtop */
    if (pc == ENTRY_SPRITES) {
        v->vi[6] = 0x4FB;                 /* 4E3 */
        v->vi[7] = 0x50F;
        v->vi[15] = 0x4E8;                /* 4E6 jalr */
        billboard_setup(v, 0x3B, 6);
        v->vi[15] = 0x4EA;                /* 4E8 jalr */
        sprites(v);
        if (!billboard_tag(v)) {
            return 0x5B9;
        }
        vu1_xgkick(v->vi[4]);             /* 4EA */
        return 0x4EE;
    }
    v->vi[5]++;                           /* 4EF */
    v->vi[6] = 0x53F;
    v->vi[7] = 0x553;
    v->vi[15] = 0x4F5;                    /* 4F3 jalr */
    billboard_setup(v, 0x37, 4);
    v->vi[15] = 0x4F7;                    /* 4F5 jalr */
    billboards(v, top);
    if (!billboard_tag(v)) {
        return 0x5B9;
    }
    if (port_draw_check_on()) {
        port_draw_check_billboard(v->data, v->vi[4]); /* (the draw records' maths: port/include/port/draw_record.h) */
    }
    vu1_xgkick(v->vi[4]);                 /* 4F7 */
    return 0x4FB;
}
