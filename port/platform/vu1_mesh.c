/* VU1's mesh programs in C (vu1_insn.h): what the interpreter (vu1.c) would compute, to the bit, without it.

   Shadow Tower Abyss uploads one microprogram (decomp/src/game/gfx/vu1_program.s; tools/vu1_disasm.py
   prints it). Its mesh code, 0x000-0x4E1 and the effects at 0x5B9-0x785, has four entry points:
   - MSCAL 0x000 (vu1_mesh_setup_addr): a model's set-up, its matrices by bone and its lights in its space;
   - MSCAL 0x096 (vu1_mesh_clip_entry): a batch of a triangle strip, unpacked from integers (or not, 42.x
     0), morphed (40.y, 40.z), moved by an effect (40.x: the texture's ripple, S T mapped from the screen,
     the positions' wave), with a clip test that marks the triangles near or past the screen's edge (or
     without one, 40.w bits 2 and 3 clear);
   - MSCAL 0x094: 0x096 with 42.z set: the batch drawn a second time, light-mapped (0x0EF);
   - MSCAL 0x372 (vu1_mesh_noclip_entry): a batch already in floats, without the test.
   They light the vertices, kick the strip, and, when the batch says some triangle needs it, clip those
   triangles against the six planes and kick each one again as a fan. 0x096 and 0x372 took 98% of VU1's
   time when interpreted (7 ms of a picture's 8 in the first area).

   The batch at TOP: a GIF tag (NLOOP n, the vertex count), then from TOP+2 four qwords a vertex:
   position (its w's low bits: the matrix index 0-3 and, bit 15, "no drawing kick" ADC), normal, ST
   and colour. The output strip is at TOP+0x82: the tag, then from TOP+0x83 three qwords a vertex:
   ST*Q, RGBA, XYZF2 (w: ADC 0x8000, "clip this triangle" 0x4000, fog << 1).
   Fixed memory: the matrices 0x00-0x0B (screen), 0x60-0x73 (view, clip, a set for each index),
   0x94-0x9F (normals), lights 0x30-0x34, 0x3C-0x45, 0xAD-, fog 0xBE; the clipper's 0x348-0x3FF.

   How. Each routine is the microcode, instruction pair by instruction pair, in the program's order
   (each pair's address in the comments), on a copy of the registers, so that what the pipelined
   loops leave in registers and memory past the batch comes out the same. On VU1 an instruction that
   reads a result not yet written waits for it, so program order gives every VF and VI value; what
   does not wait was worked out from the interpreter's timing (vu1.c's top) for each place it is read:
   - Q: each MULQ/MADDQ comes 7 (DIV) or 13 (RSQRT) cycles or more after the divide it is meant to
     read, or after a WAITQ, so it reads the newest. P: each MFP is 11 cycles after its ESADD.
   - The clip flag: FCGET/FCAND see a CLIP 4 cycles after it. In the transform they come later, so
     they see it; in the clipper (0x487-0x48D) the first FCGET sees only the first of the two CLIPs
     before it, and the second sees both (the program relies on it: one tests each end of an edge).
   - The status flag: the FSAND at 0x22B is 4 cycles after the SUB.x at 0x227, and sees its Z.
   - The branches: none reads a VI register the instruction just before it wrote.
   The flags are kept as the interpreter leaves them when micro memory reads them (this program's
   FSAND makes it queue them): the last FMAC instruction's MAC flag, and the sticky bits of them all.

   What it leaves to the interpreter (vu1_mesh_accepts, before touching anything): batches the game was
   not seen to make (n outside 3-31; TOP not between the fixed block and the clipper's memory), and 42.x 3
   or more, which stops VU1 in a loop at 0x370. Each mode word is read where the program reads it.

   With --native-draw and a renderer that takes meshes (port_gs_takes_meshes), for a batch in a mode the
   game was seen to draw that way (mode_drawn_native: 0x372, and 0x096 and 0x094 with no effect but the
   ripple, no morph, the clip test), the strip's kick hands the renderer the batch as a mesh instead
   (PortGsMesh: the vertices in object space, their colours as lit here, the matrices; 0x094's light map
   pass a second mesh, its S T from the normals), and the clipper's kicks go to it too, for the game's frame
   alone, and to the renderers that take packets: its pictures between draw the clipped triangles whole,
   moved with the mesh, or where one reaches behind the camera the pieces themselves, put back in the
   batch's own space (piece_mesh_kick). Everything else runs as before, so VU1's memory and registers are
   the same.

   Only the DMA controller's thread calls in here, through vu1.c's run. */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "port/gs_backend.h"
#include "port/platform.h"
#include "vu1_insn.h"

#define ENTRY_SETUP 0x000
#define ENTRY_LIGHT_MAP 0x094
#define ENTRY_CLIP 0x096
#define ENTRY_NOCLIP 0x372
#define N_MIN 3
#define N_MAX 31
#define TOP_MIN 0xC0     /* past the fixed block */
#define CLIPPER_MEM 0x348 /* the clipper's memory, 0x348-0x3FF */

/* the I register's values (the program's LOIs) */
#define I_255 0x437F0000u
#define I_512 0x44000000u
#define I_ONE_512TH 0x3B000000u
#define I_PI 0x40490FDBu
#define I_TENTH 0x3DCCCCCDu
#define I_1_4080TH 0x39808080u /* 1/4080 */
#define I_FOUR_FIFTHS 0x3F4CCCCDu
#define I_EIGHT_SEVENTHS 0x3F924925u
#define I_HALF 0x3F000000u
#define I_ONE 0x3F800000u

/* ---- MSCAL 0x000: a model's set-up, before its batches ---------------------------------------- */
/* 0x035: the matrix at vi03 (rows 0-3) times the bone's at vi02, into vi04 */
static void bone_matrix(Vu *v) {
    static const int rows[4] = {4, 5, 6, 7};
    int n;

    lq(v, 4, AT(3, 0));                   /* 035-039 */
    lq(v, 5, AT(3, 1));
    lq(v, 6, AT(3, 2));
    lq(v, 7, AT(3, 3));
    lq(v, 8, AT(2, 0));
    lq(v, 9, AT(2, 1));                   /* 03A-03C: each load after its pair's MULA/MADDA */
    lq(v, 10, AT(2, 2));
    lq(v, 11, AT(2, 3));
    for (n = 0; n < 4; n++) {             /* 03A-049: column n into vf12 + n */
        transform(v, 12 + n, rows, 8 + n, bc(v, 8 + n, FW));
        sq(v, M_ALL, 12 + n, AT(4, n));   /* 03E, 042, 046, 04A (jr's delay slot) */
    }
}

/* 0x04B: the inverse of the rigid matrix at vi02 (its rotation turned over, its translation turned back), into vi05;
   vf01-vf03 hold the unit vectors */
static void inverse_matrix(Vu *v) {
    fop(v, 12, M_ALL, A_MUL, v->vf[0], v->vf[0]); /* 04B: (0, 0, 0, 1) */
    lq(v, 4, AT(2, 0));
    lq(v, 5, AT(2, 1));                   /* 04C-04D */
    lq(v, 6, AT(2, 2));
    fop(v, 12, M_XYZ, A_SUB, v->vf[12], bc(v, 0, FW)); /* 04E: (-1, -1, -1, 1) */
    lq(v, 7, AT(2, 3));
    fop(v, ACC, M_ALL, A_MUL, v->vf[3], bc(v, 4, FX)); /* 04F-051 */
    fmadd(v, ACC, M_ALL, v->vf[2], bc(v, 5, FX));
    fmadd(v, 8, M_ALL, v->vf[1], bc(v, 6, FX));
    fop(v, 11, M_ALL, A_MUL, v->vf[7], v->vf[12]); /* 052 */
    fop(v, ACC, M_ALL, A_MUL, v->vf[3], bc(v, 4, FY)); /* 053-055 */
    fmadd(v, ACC, M_ALL, v->vf[2], bc(v, 5, FY));
    fmadd(v, 9, M_ALL, v->vf[1], bc(v, 6, FY));
    sq(v, M_ALL, 8, AT(5, 0));
    fop(v, ACC, M_ALL, A_MUL, v->vf[3], bc(v, 4, FZ)); /* 056-058 */
    fmadd(v, ACC, M_ALL, v->vf[2], bc(v, 5, FZ));
    fmadd(v, 10, M_ALL, v->vf[1], bc(v, 6, FZ));
    fop(v, ACC, M_ALL, A_MUL, v->vf[8], bc(v, 11, FX)); /* 059 */
    sq(v, M_ALL, 9, AT(5, 1));
    fmadd(v, ACC, M_ALL, v->vf[9], bc(v, 11, FY)); /* 05A-05B */
    fmadd(v, ACC, M_ALL, v->vf[10], bc(v, 11, FZ));
    fmadd(v, 11, M_ALL, v->vf[0], bc(v, 0, FW)); /* 05C */
    sq(v, M_ALL, 10, AT(5, 2));
    sq(v, M_ALL, 11, AT(5, 3));           /* 05E, jr's delay slot */
}

/* 0x05F: the light directions (44-47) turned by the bone's matrix at vi05, its normal matrix into vi07, and the
   default light's row into 160 */
static void normal_matrix(Vu *v) {
    int n;

    lq(v, 4, 44);                         /* 05F-063 */
    lq(v, 20, AT(5, 0));
    lq(v, 21, AT(5, 1));
    lq(v, 22, AT(5, 2));
    lq(v, 5, 45);
    for (n = 0; n < 4; n++) {             /* 064-06F: direction n by the rotation */
        fop(v, ACC, M_ALL, A_MUL, v->vf[20], bc(v, 4 + n, FX));
        if (n == 0) {
            lq(v, 6, 46);                 /* 064 */
        }
        fmadd(v, ACC, M_ALL, v->vf[21], bc(v, 4 + n, FY));
        if (n == 0) {
            lq(v, 7, 47);                 /* 065 */
        }
        fmadd(v, 4 + n, M_XYZ, v->vf[22], bc(v, 4 + n, FZ));
    }
    for (n = 0; n < 4; n++) {             /* 070-07F: the four as rows (vf03, vf02, vf01, vf00 pick a field) */
        fop(v, ACC, M_ALL, A_MUL, v->vf[3], bc(v, 4, n));
        fmadd(v, ACC, M_ALL, v->vf[2], bc(v, 5, n));
        fmadd(v, ACC, M_ALL, v->vf[1], bc(v, 6, n));
        fmadd(v, 8 + n, M_ALL, v->vf[0], bc(v, 7, n));
        if (n > 0) {
            sq(v, M_ALL, 8 + n - 1, AT(7, n - 1)); /* 07B, 07F; 077 */
        }
    }
    sq(v, M_ALL, 11, 160);                /* 081, jr's delay slot */
}

/* 0x082: the point lights (42.y of them, from 0x3C two qwords each) into the space of the matrix at vi05, from
   0xAD */
static void point_lights_to_model(Vu *v) {
    v->vi[12] = ilw(v, 42, FY);           /* 082 */
    v->vi[8] = 0x3C;
    lq(v, 4, AT(8, 0));                   /* 085, the delay slot of 084's ibeq */
    if (v->vi[12] == 0) {
        return;                           /* 092 */
    }
    lq(v, 8, AT(5, 0));                   /* 086-089 */
    lq(v, 9, AT(5, 1));
    lq(v, 10, AT(5, 2));
    lq(v, 11, AT(5, 3));
    v->vi[9] = 0xAD;
    do {
        fop(v, ACC, M_ALL, A_MUL, v->vf[8], bc(v, 4, FX)); /* 08B */
        v->vi[8] = (uint16_t)(v->vi[8] + 2);
        fmadd(v, ACC, M_ALL, v->vf[9], bc(v, 4, FY)); /* 08C */
        v->vi[12]--;
        fmadd(v, ACC, M_ALL, v->vf[10], bc(v, 4, FZ)); /* 08D */
        sq(v, M_W, 4, AT(9, 0));
        fmadd(v, 5, M_ALL, v->vf[11], bc(v, 0, FW)); /* 08E */
        lq(v, 4, AT(8, 0));
        sq(v, M_XYZ, 5, v->vi[9]++);      /* 090, the delay slot of 08F's ibne */
    } while (v->vi[12] != 0);
}

/* MSCAL 0x000: for the model's bones (the first and 40.w & 3 more, at 0x18 on), its screen and clip matrices
   (0x60, 0x70 on), their inverses (0x80 on), normal matrices (0x94 on) and the point lights in its space; ends at
   0x033, so an MSCNT would go on at 0x035 */
static void setup_program(Vu *v) {
    lq(v, 31, 89);                        /* 000 */
    v->vi[9] = 3;
    fop(v, 3, M_ALL, A_SUB, v->vf[0], v->vf[0]); /* 002 */
    v->vi[2] = 0x18;
    fop(v, 2, M_ALL, A_SUB, v->vf[0], v->vf[0]); /* 003 */
    v->vi[3] = 4;
    fop(v, 1, M_ALL, A_SUB, v->vf[0], v->vf[0]); /* 004 */
    lq(v, 4, 42);
    fop(v, 30, M_Y, A_SUB, v->vf[31], bc(v, 31, FX)); /* 005 */
    sq(v, M_ALL, 4, 145);
    fop(v, 3, M_X, A_ADD, v->vf[0], bc(v, 0, FW)); /* 006 */
    v->vi[10] = ilw(v, 40, FW);
    fop(v, 2, M_Y, A_ADD, v->vf[0], bc(v, 0, FW)); /* 007 */
    v->vi[10] &= v->vi[9];
    fop(v, 1, M_Z, A_ADD, v->vf[0], bc(v, 0, FW)); /* 008 */
    v->vi[6] = 0x35;
    fop(v, 31, M_X, A_MUL, v->vf[3], bc(v, 31, FZ)); /* 009 */
    div_q(v, v->vf[0][3], v->vf[30][1]);
    v->vi[4] = 0x70;                      /* 00A */
    v->vi[15] = 0x00D;                    /* 00B jalr */
    v->vi[3] = 4;                         /* 00C, its delay slot */
    bone_matrix(v);
    fop(v, 31, M_Z, A_MUL, v->vf[31], v4_splat(v->q)); /* 00D: 009's divide */
    lq(v, 9, 113);
    v->vi[6] = 0x35;                      /* 00E */
    v->vi[4] = 0x60;
    v->vi[15] = 0x012;                    /* 010 jalr */
    v->vi[3] = 0;
    bone_matrix(v);
    v->vi[6] = 0x4B;                      /* 012 */
    v->vi[5] = 0x80;
    v->vi[15] = 0x016;                    /* 014 jalr */
    sq(v, M_ALL, 31, 190);                /* 015, its delay slot */
    inverse_matrix(v);
    v->vi[6] = 0x5F;                      /* 016 */
    v->vi[7] = 0x94;
    v->vi[15] = 0x01A;                    /* 018 jalr */
    normal_matrix(v);
    v->vi[6] = 0x82;                      /* 01A */
    v->vi[15] = 0x01E;                    /* 01C jalr */
    point_lights_to_model(v);
    for (;;) {
        v->vi[6] = 0x35;                  /* 01F, the delay slot of 01E's ibeq */
        if (v->vi[10] == 0) {
            break;
        }
        v->vi[4] = (uint16_t)(v->vi[4] + 0x14); /* 020: the next bone's clip matrix */
        v->vi[2] = (uint16_t)(v->vi[2] + 4);
        v->vi[15] = 0x024;                /* 022 jalr */
        v->vi[3] = 4;
        bone_matrix(v);
        v->vi[6] = 0x35;                  /* 024: its screen matrix */
        v->vi[4] = (uint16_t)(v->vi[4] - 0x10);
        v->vi[15] = 0x028;                /* 026 jalr */
        v->vi[3] = 0;
        bone_matrix(v);
        v->vi[6] = 0x4B;                  /* 028 */
        v->vi[5] = (uint16_t)(v->vi[5] + 4);
        v->vi[15] = 0x02C;                /* 02A jalr */
        inverse_matrix(v);
        v->vi[6] = 0x5F;                  /* 02C */
        v->vi[7] = (uint16_t)(v->vi[7] + 3);
        v->vi[15] = 0x030;                /* 02E jalr */
        v->vi[10]--;                      /* 02F, its delay slot */
        normal_matrix(v);
    }                                     /* 030 b 0x01E */
}

/* ---- 0x115: set-up, shared by both programs (and the screen model's) ------------------------- */
void vu1_mesh_setup(Vu *v, uint32_t top) {
    v->vi[5] = (uint16_t)top;             /* 115 xtop */
    lq(v, 31, 40);                        /* 116 */
    lq(v, 24, 84);                        /* 117-11B */
    lq(v, 25, 85);
    lq(v, 26, 86);
    lq(v, 27, 87);
    lq(v, 28, 88);
    lq(v, 4, 56);                         /* 11C */
    itof(v, 14, M_ALL, 24, 12);           /* 11D */
    lq(v, 5, 57);
    itof(v, 15, M_ALL, 25, 12);           /* 11E */
    v->vi[2] = 0x7FFF;
    itof(v, 16, M_ALL, 26, 12);           /* 11F */
    v->vi[13] = ilw(v, AT(5, 0), FX);
    itof(v, 17, M_ALL, 27, 12);           /* 120 */
    v->vi[13] &= v->vi[2];
    sq(v, M_ALL, 31, 144);                /* 121-128 */
    sq(v, M_ALL, 4, 169);
    sq(v, M_ALL, 5, 170);
    sq(v, M_ALL, 14, 185);
    sq(v, M_ALL, 15, 186);
    sq(v, M_ALL, 16, 187);
    sq(v, M_ALL, 17, 188);
    sq(v, M_ALL, 28, 189);
}                                         /* 129 jr */

/* ---- 0x26C, 0x2C0, 0x325: the morphs ---------------------------------------------------------- */
/* Each vertex's first 144.z qwords (its position, then normal ...) blended in place with its morph targets' (from
   vi07, the qwords after the batch, 144.y of them a qword): the qword times 169.x plus the targets times 169.y-w and
   (eight weights, 144.y bit 2) 170.x-w. */

/* the weights' MULA and MADDs on vf14 or vf10 (the qword) and vf15-vf21 or vf02-vf08 (the targets), into vf31 */
static ALWAYS_INLINE void blend(Vu *v, int qword_reg, int first_target, int weights) {
    fop(v, ACC, M_ALL, A_MUL, v->vf[qword_reg], bc(v, 29, FX));
    fmadd(v, ACC, M_ALL, v->vf[first_target], bc(v, 29, FY));
    fmadd(v, ACC, M_ALL, v->vf[first_target + 1], bc(v, 29, FZ));
    if (weights == 4) {
        fmadd(v, 31, M_ALL, v->vf[first_target + 2], bc(v, 29, FW));
        return;
    }
    fmadd(v, ACC, M_ALL, v->vf[first_target + 2], bc(v, 29, FW));
    fmadd(v, ACC, M_ALL, v->vf[first_target + 3], bc(v, 30, FX));
    fmadd(v, ACC, M_ALL, v->vf[first_target + 4], bc(v, 30, FY));
    fmadd(v, ACC, M_ALL, v->vf[first_target + 5], bc(v, 30, FZ));
    fmadd(v, 31, M_ALL, v->vf[first_target + 6], bc(v, 30, FW));
}

/* the weights (169, and 170 for eight), the counts; vi08 is 144.y & 4 */
static void morph_start(Vu *v) {
    v->vi[10] = ilw(v, 144, FZ);          /* 277 / 28C / 2C6 / 2E2 / 32B / 347 */
    v->vi[6] = (uint16_t)(v->vi[5] + 2);
    v->vi[11] = v->vi[13];
    lq(v, 29, 169);
    if (v->vi[8] != 0) {
        lq(v, 30, 170);                   /* 290 / 2E6 / 34B */
    }
}

/* 0x26C (42.x 0: the batch already in floats): the targets in floats too */
static void morph_floats(Vu *v) {
    int weights, k;

    v->vi[9] = ilw(v, 144, FY);           /* 26C */
    v->vi[8] = 4;
    v->vi[8] &= v->vi[9];                 /* 26F, the delay slot of 26E's ibne */
    v->vi[7] = (uint16_t)(v->vi[13] + v->vi[13]); /* 271 (270 jr's delay slot when 144.y is 0) */
    if (v->vi[9] == 0) {
        return;
    }
    v->vi[7] = (uint16_t)(v->vi[7] + v->vi[7]); /* 272-274: the targets, after the batch */
    v->vi[7] = (uint16_t)(v->vi[7] + v->vi[5]);
    v->vi[7] = (uint16_t)(v->vi[7] + 2);
    weights = v->vi[8] != 0 ? 8 : 4;      /* 275 ibne */
    morph_start(v);
    do {
        v->vi[12] = 0;                    /* 27B / 291 */
        v->vi[8] = v->vi[6];
        do {
            lq(v, 10, AT(8, 0));          /* 27D / 293 */
            for (k = 0; k < weights - 1; k++) {
                lq(v, 2 + k, AT(7, k));
            }
            v->vi[12]++;
            v->vi[8]++;
            v->vi[7] = (uint16_t)(v->vi[7] + v->vi[9]);
            blend(v, 10, 2, weights);
            sq(v, M_XYZ, 31, AT(8, -1));  /* 285 / 29F, the delay slot of the ibne */
        } while (v->vi[12] != v->vi[10]);
        v->vi[11]--;                      /* 286 / 2A0 */
        v->vi[6] = (uint16_t)(v->vi[6] + 4);
    } while (v->vi[11] != 0);
}

/* 0x2C0 / 0x325 (after the unpack, 144.z set): the targets in integers, the position's ITOF0 or ITOF4, the rest's
   ITOF12 */
static void morph_ints(Vu *v, int position_shift) {
    int weights, k;

    v->vi[8] = 4;                         /* 2C0 */
    v->vi[9] = ilw(v, 144, FY);
    v->vi[8] &= v->vi[9];
    weights = v->vi[8] != 0 ? 8 : 4;      /* 2C4 ibne */
    morph_start(v);
    do {
        v->vi[12] = 0;                    /* 2CA / 2E7 */
        v->vi[8] = v->vi[6];
        do {
            int shift = v->vi[12] == 0 ? position_shift : 12; /* 2CF / 2EC ibne vi12 */

            lq(v, 10, AT(8, 0));          /* 2CC / 2E9 */
            lq(v, 2, AT(7, 0));
            lq(v, 3, AT(7, 1));
            fop(v, 14, M_ALL, A_MUL, v->vf[10], bc(v, 0, FW)); /* 2D0 / 2ED, the delay slot */
            lq(v, 4, AT(7, 2));
            for (k = 0; k < weights - 1; k++) {
                if (k >= 3) {
                    lq(v, 2 + k, AT(7, k)); /* 2EE-2F1 / 2F5-2F8: each load after its pair's ITOF */
                }
                itof(v, 15 + k, M_ALL, 2 + k, shift);
            }
            v->vi[12]++;                  /* 2D7 / 2FC */
            v->vi[8]++;
            v->vi[7] = (uint16_t)(v->vi[7] + v->vi[9]);
            blend(v, 14, 15, weights);
            sq(v, M_XYZ, 31, AT(8, -1));  /* 2DB / 304, the delay slot of the ibne */
        } while (v->vi[12] != v->vi[10]);
        v->vi[11]--;                      /* 2DC / 305 */
        v->vi[6] = (uint16_t)(v->vi[6] + 4);
    } while (v->vi[11] != 0);
}

/* ---- 0x2A6 / 0x30B: the batch's integers to floats, in place (position ITOF0 or ITOF4) --------- */
static void unpack(Vu *v, int position_shift) {
    v->vi[6] = (uint16_t)(v->vi[5] + 2);  /* 2A6 */
    v->vi[7] = (uint16_t)(v->vi[5] + 2);
    v->i = I_512;                         /* 2A8 loi 512 */
    lq(v, 10, v->vi[6]++);                /* 2A9-2AC lqi */
    lq(v, 2, v->vi[6]++);
    lq(v, 3, v->vi[6]++);
    lq(v, 4, v->vi[6]++);
    v->vi[11] = (uint16_t)(v->vi[13] + v->vi[13]); /* 2AD */
    v->vi[11] = (uint16_t)(v->vi[11] + v->vi[11]);
    itof(v, 7, M_ALL, 3, 12);             /* 2AF */
    v->vi[11] = (uint16_t)(v->vi[11] + v->vi[5]);
    v->vi[11] = (uint16_t)(v->vi[11] + 6); /* 2B0 */
    do {
        itof(v, 5, M_ALL, 10, position_shift); /* 2B1 */
        lq(v, 10, v->vi[6]++);
        itof(v, 6, M_ALL, 2, 12);         /* 2B2 */
        lq(v, 2, v->vi[6]++);
        fop(v, 7, M_ALL, A_MUL, v->vf[7], v4_splat(v->i)); /* 2B3 muli */
        lq(v, 3, v->vi[6]++);
        itof(v, 8, M_ALL, 4, 12);         /* 2B4 */
        lq(v, 4, v->vi[6]++);
        sq(v, M_XYZ, 5, v->vi[7]++);      /* 2B5-2B6 sqi */
        sq(v, M_ALL, 6, v->vi[7]++);
        sq(v, M_ALL, 7, v->vi[7]++);      /* 2B7: the store reads vf07 before the ITOF writes it */
        itof(v, 7, M_ALL, 3, 12);
        sq(v, M_ALL, 8, v->vi[7]++);      /* 2B9, the branch's delay slot */
    } while (v->vi[11] != v->vi[6]);      /* 2B8 */
    v->vi[10] = ilw(v, 144, FZ);          /* 2BA */
    if (v->vi[10] != 0) {                 /* 2BC ibne */
        morph_ints(v, position_shift);    /* 0x2C0 (ITOF0) or 0x325 (ITOF4) */
    }
}

/* ---- 0x5B9: the texture's ripple (40.x bits 0-1 set: the water) ------------------------------- */
/* Each vertex's S and T moved by sin^2 of a wave along S + T: phase (S + T) * 91.z / 512 + 91.x, the amount 91.w * 512
   (qword 91 the game's, a frame's step of the wave). Positions are left as they are. Called from 0x0BC. */
static void texture_ripple(Vu *v) {
    lq(v, 23, 91);                        /* 5B9 */
    fop(v, 1, M_W, A_MUL, v->vf[0], bc(v, 0, FW)); /* 5BA */
    v->i = I_ONE_512TH;
    fop(v, 23, M_Z, A_MUL, v->vf[23], v4_splat(v->i)); /* 5BB */
    v->vi[11] = v->vi[13];
    fop(v, 1, M_XYZ, A_ADD, v->vf[0], bc(v, 0, FW)); /* 5BC */
    v->i = I_512;
    fop(v, 23, M_W, A_MUL, v->vf[23], v4_splat(v->i)); /* 5BD */
    v->vi[6] = (uint16_t)(v->vi[5] + 2);
    do {
        lq(v, 26, AT(6, 2));              /* 5BE: the vertex's ST */
        v->vi[11]--;
        fop(v, 25, M_X, A_ADD, v->vf[26], bc(v, 26, FY)); /* 5C0 */
        fop(v, ACC, M_X, A_MUL, v->vf[25], bc(v, 23, FZ)); /* 5C1 */
        fmadd(v, 25, M_X, v->vf[23], bc(v, 0, FW)); /* 5C2 */
        ftoi(v, 25, M_X, 25, 15);         /* 5C3 */
        v->vi[7] = mtir(v, 25, FX);       /* 5C4 */
        if ((int16_t)v->vi[7] < 0) {      /* 5C6 ibgez */
            v->vi[7] = (uint16_t)(0 - v->vi[7]); /* 5C8 */
        }
        v->vi[7] = (uint16_t)(v->vi[7] - 0x4000); /* 5C9 */
        v->vf[25][3] = (uint32_t)(int32_t)(int16_t)v->vi[7]; /* 5CA mfir.w */
        itof(v, 25, M_W, 25, 15);         /* 5CB */
        v->i = I_PI;                      /* 5CC */
        fop(v, 25, M_W, A_MUL, v->vf[25], v4_splat(v->i)); /* 5CD */
        v->p = vf_esin(v->vf[25][3]);     /* 5CE esin, 5CF waitp */
        put(v, 25, M_XY, v4_splat(v->p)); /* 5D0 mfp */
        fop(v, 25, M_XY, A_MUL, v->vf[25], v->vf[25]); /* 5D1 */
        fop(v, ACC, M_XY, A_ADD, v->vf[26], v->vf[0]); /* 5D2 */
        fmadd(v, 26, M_XY, v->vf[25], bc(v, 23, FW)); /* 5D3 */
        sq(v, M_ALL, 26, AT(6, 2));       /* 5D4 */
        v->vi[6] = (uint16_t)(v->vi[6] + 4);
    } while ((int16_t)v->vi[11] > 0);     /* 5D6 ibgtz */
}                                         /* 5D8 jr */

/* ---- 0x5DA, 0x5FB, 0x63A, 0x75D: the other effects ------------------------------------------- */
/* 0x5E0-0x5E3 / 0x606-0x60A: the screen's offset (0x6C0, 0x720) as floats in vf22.xy */
static void screen_offset(Vu *v) {
    v->vi[7] = 0x6C0;
    mfir(v, 22, M_X, v->vi[7]);
    v->vi[7] = 0x720;
    mfir(v, 22, M_Y, v->vi[7]);
    itof(v, 22, M_ALL, 22, 0);
}

/* 0x5ED-0x5F5 / 0x62D-0x634: vf26 (a point before the divide) to the screen, its x and y off the screen's middle
   scaled to the texture (by 4/5 and 8/7) and by w_reg.w, into the vertex's S T (Q kept) */
static void screen_st(Vu *v, int w_reg) {
    div_q(v, v->vf[0][3], v->vf[w_reg][3]); /* 5EC / 62C */
    fop(v, 26, M_XY, A_MUL, v->vf[w_reg], v4_splat(v->q)); /* 5ED / 62D waitq */
    lq_fields(v, 26, M_Z, AT(6, 2));      /* 5EE / 62E */
    fop(v, 26, M_XY, A_SUB, v->vf[26], v->vf[22]); /* 5EF / 62F */
    v->i = I_FOUR_FIFTHS;
    fop(v, 26, M_X, A_MUL, v->vf[26], v4_splat(v->i)); /* 5F1 / 630 */
    v->i = I_EIGHT_SEVENTHS;
    fop(v, 26, M_Y, A_MUL, v->vf[26], v4_splat(v->i)); /* 5F3 / 632 */
    fop(v, 26, M_XYZ, A_MUL, v->vf[26], bc(v, w_reg, FW)); /* 5F4 / 633 */
    sq(v, M_XYZ, 26, AT(6, 2));           /* 5F5 / 634 */
    v->vi[6] = (uint16_t)(v->vi[6] + 4);
}

/* 0x5DA (40.x 0x200): S T where each vertex lands on the screen (the view matrix 96), after a kick of 92's packet */
static void screen_mapped(Vu *v) {
    static const int view[4] = {4, 5, 6, 7};

    v->vi[7] = 0x5C;                      /* 5DA */
    lq(v, 4, 96);
    lq(v, 5, 97);
    lq(v, 6, 98);
    vu1_xgkick(v->vi[7]);                 /* 5DE */
    screen_offset(v);                     /* 5DF-5E3 */
    lq(v, 7, 99);                         /* 5E3 */
    v->vi[11] = v->vi[13];
    v->vi[6] = (uint16_t)(v->vi[5] + 2);
    do {
        lq(v, 24, AT(6, 0));              /* 5E6 */
        v->vi[11]--;
        transform(v, 25, view, 24, bc(v, 0, FW)); /* 5E8-5EB */
        screen_st(v, 25);
    } while ((int16_t)v->vi[11] > 0);     /* 5F7 ibgtz */
}

/* 0x616-0x624 / 0x659-0x66A: sin^2 of a wave along the point vf24's x + y + z, into vf26.xyz (as 0x5B9's) */
static void wave(Vu *v) {
    fop(v, ACC, M_X, A_ADD, v->vf[24], bc(v, 24, FY)); /* 614 / 659 adday.x */
    fmadd(v, 25, M_X, v->vf[1], bc(v, 24, FZ)); /* 615 / 65A */
    fop(v, ACC, M_X, A_MUL, v->vf[25], bc(v, 23, FZ)); /* 616 / 65B */
    fmadd(v, 25, M_X, v->vf[23], bc(v, 0, FW)); /* 617 / 65C */
    ftoi(v, 25, M_X, 25, 15);             /* 618 / 65D */
    v->vi[7] = mtir(v, 25, FX);           /* 619 / 65E */
    if ((int16_t)v->vi[7] < 0) {          /* 61B / 660 ibgez */
        v->vi[7] = (uint16_t)(0 - v->vi[7]); /* 61D / 662 */
    }
    v->vi[7] = (uint16_t)(v->vi[7] - 0x4000); /* 61E / 663 */
    mfir(v, 25, M_W, v->vi[7]);
    itof(v, 25, M_W, 25, 15);             /* 620 / 665 */
    v->i = I_PI;
    fop(v, 25, M_W, A_MUL, v->vf[25], v4_splat(v->i)); /* 621 / 667 */
    v->p = vf_esin(v->vf[25][3]);         /* 622 / 668 esin, waitp */
    put(v, 26, M_XYZ, v4_splat(v->p));    /* 624 / 66A mfp */
    fop(v, 26, M_XYZ, A_MUL, v->vf[26], v->vf[26]); /* 625 / 66B */
    fop(v, ACC, M_XYZ, A_ADD, v->vf[24], v->vf[0]); /* 626 / 66C */
    fmadd(v, 26, M_XYZ, v->vf[26], bc(v, 23, FW)); /* 627 / 66D: the point, moved by 91.w or 94.w */
}

/* 0x5FB (40.x 0x100): 0x5DA's S T from each vertex moved by a wave (91) in the space of the matrix 128, then to the
   screen by 0-3 */
static void screen_mapped_wave(Vu *v) {
    static const int to_wave[4] = {4, 5, 6, 7}, screen[4] = {12, 13, 14, 15};

    v->vi[7] = 0x5C;                      /* 5FB */
    lq(v, 4, 128);
    lq(v, 5, 129);
    lq(v, 6, 130);
    vu1_xgkick(v->vi[7]);                 /* 5FF */
    lq(v, 7, 131);
    lq(v, 23, 91);
    v->i = I_ONE_512TH;                   /* 602 */
    fop(v, 23, M_Z, A_MUL, v->vf[23], v4_splat(v->i)); /* 603 */
    lq(v, 12, 0);
    v->i = I_512;                         /* 604 */
    fop(v, 23, M_W, A_MUL, v->vf[23], v4_splat(v->i)); /* 605 */
    lq(v, 13, 1);
    screen_offset(v);                     /* 606-60A */
    lq(v, 14, 2);                         /* 60A */
    lq(v, 15, 3);
    fop(v, 1, M_W, A_MUL, v->vf[0], bc(v, 0, FW)); /* 60C */
    v->vi[11] = v->vi[13];
    fop(v, 1, M_XYZ, A_ADD, v->vf[0], bc(v, 0, FW)); /* 60D */
    v->vi[6] = (uint16_t)(v->vi[5] + 2);
    do {
        lq(v, 24, AT(6, 0));              /* 60E */
        v->vi[11]--;
        transform(v, 24, to_wave, 24, bc(v, 0, FW)); /* 610-613 */
        wave(v);
        transform(v, 26, screen, 26, bc(v, 0, FW)); /* 628-62B */
        screen_st(v, 26);
    } while ((int16_t)v->vi[11] > 0);     /* 636 ibgtz */
}

/* 0x63A ((40.x >> 4) & 3): each vertex's position moved by a wave (94) in the space of the matrix 128, and back */
static void position_wave(Vu *v) {
    static const int to_wave[4] = {4, 5, 6, 7}, back[4] = {8, 9, 10, 11};
    int n;

    fop(v, 12, M_ALL, A_MUL, v->vf[0], v->vf[0]); /* 63A */
    lq(v, 4, 128);
    fop(v, 3, M_YZW, A_SUB, v->vf[0], v->vf[0]); /* 63B */
    lq(v, 5, 129);
    fop(v, 2, M_XZW, A_SUB, v->vf[0], v->vf[0]); /* 63C */
    lq(v, 6, 130);
    fop(v, 1, M_XYW, A_SUB, v->vf[0], v->vf[0]); /* 63D */
    lq(v, 7, 131);
    fop(v, 12, M_XYZ, A_SUB, v->vf[12], bc(v, 0, FW)); /* 63E */
    lq(v, 23, 94);
    fop(v, 3, M_X, A_ADD, v->vf[0], bc(v, 0, FW)); /* 63F-641 */
    fop(v, 2, M_Y, A_ADD, v->vf[0], bc(v, 0, FW));
    fop(v, 1, M_Z, A_ADD, v->vf[0], bc(v, 0, FW));
    /* 642-64F: the matrix's inverse into vf08-vf11, as 0x04B's */
    for (n = 0; n < 3; n++) {
        fop(v, ACC, M_ALL, A_MUL, v->vf[3], bc(v, 4, n));
        fmadd(v, ACC, M_ALL, v->vf[2], bc(v, 5, n));
        fmadd(v, 8 + n, M_ALL, v->vf[1], bc(v, 6, n));
        if (n == 0) {
            fop(v, 11, M_ALL, A_MUL, v->vf[7], v->vf[12]); /* 645 */
        }
    }
    fop(v, ACC, M_ALL, A_MUL, v->vf[8], bc(v, 11, FX)); /* 64C-64F */
    fmadd(v, ACC, M_ALL, v->vf[9], bc(v, 11, FY));
    fmadd(v, ACC, M_ALL, v->vf[10], bc(v, 11, FZ));
    fmadd(v, 11, M_ALL, v->vf[0], bc(v, 0, FW));
    fop(v, 1, M_W, A_MUL, v->vf[0], bc(v, 0, FW)); /* 650 */
    v->i = I_ONE_512TH;
    fop(v, 23, M_Z, A_MUL, v->vf[23], v4_splat(v->i)); /* 651 */
    v->vi[11] = v->vi[13];
    fop(v, 1, M_XYZ, A_ADD, v->vf[0], bc(v, 0, FW)); /* 652 */
    v->i = I_512;
    fop(v, 23, M_W, A_MUL, v->vf[23], v4_splat(v->i)); /* 653 */
    v->vi[6] = (uint16_t)(v->vi[5] + 2);
    do {
        lq(v, 24, AT(6, 0));              /* 654 */
        v->vi[11]--;                      /* 655 */
        transform(v, 24, to_wave, 24, bc(v, 0, FW)); /* 655-658 */
        wave(v);
        transform(v, 26, back, 26, bc(v, 0, FW)); /* 66E-671 */
        sq(v, M_XYZ, 26, AT(6, 0));       /* 672 */
        v->vi[6] = (uint16_t)(v->vi[6] + 4);
    } while ((int16_t)v->vi[11] > 0);     /* 674 ibgtz */
}

/* dest = the rows first_row .. + 2 times vec's x y z, plus (0, 0, 0, 1): MULAx, MADDAy, MADDAz, MADD dest, vf00, vf00 */
static void turn(Vu *v, int dest, int first_row, int vec) {
    fop(v, ACC, M_ALL, A_MUL, v->vf[first_row], bc(v, vec, FX));
    fmadd(v, ACC, M_ALL, v->vf[first_row + 1], bc(v, vec, FY));
    fmadd(v, ACC, M_ALL, v->vf[first_row + 2], bc(v, vec, FZ));
    fmadd(v, dest, M_ALL, v->vf[0], v->vf[0]);
}

/* 0x75D (the light map pass): each vertex's S T from its normal turned to the view (the matrix 128 by its index,
   then 16-19), normalised: (n.xy / |n| + 1) / 2 times 512, Q 512 */
static void light_map_st(Vu *v) {

    v->vi[9] = 3;                         /* 75D */
    fop(v, 1, M_XYZ, A_ADD, v->vf[0], bc(v, 0, FW)); /* 75E */
    v->vi[11] = v->vi[13];
    fop(v, 1, M_W, A_MUL, v->vf[0], bc(v, 0, FW)); /* 75F */
    v->vi[6] = (uint16_t)(v->vi[5] + 2);
    do {
        lq(v, 24, AT(6, 0));              /* 760-761 */
        lq(v, 25, AT(6, 1));
        v->vi[11]--;
        v->vi[10] = mtir(v, 24, FW);      /* 763-766 */
        v->vi[10] &= v->vi[9];
        v->vi[10] = (uint16_t)(v->vi[10] + v->vi[10]);
        v->vi[10] = (uint16_t)(v->vi[10] + v->vi[10]);
        lq(v, 4, AT(10, 128));            /* 767-76A */
        lq(v, 5, AT(10, 129));
        lq(v, 6, AT(10, 130));
        lq(v, 7, AT(10, 131));
        lq(v, 8, 16);                     /* 76B-76E, each after its pair's MULA/MADDA */
        lq(v, 9, 17);
        lq(v, 10, 18);
        lq(v, 11, 19);
        turn(v, 25, 4, 25);               /* 76B-76E */
        turn(v, 25, 8, 25);               /* 76F-772 */
        v->p = vf_div(f32_bits(1.0f), vf_sqrt(sum_squares(v->vf[25]))); /* 773 erleng */
        v->i = I_HALF;
        fop(v, 27, M_W, A_MUL, v->vf[1], v4_splat(v->i)); /* 775 */
        v->i = I_ONE;
        fop(v, 27, M_Z, A_MUL, v->vf[1], v4_splat(v->i)); /* 777 */
        put(v, 25, M_W, v4_splat(v->p));  /* 778 waitp, 779 mfp */
        fop(v, 27, M_XY, A_MUL, v->vf[25], bc(v, 25, FW)); /* 77A */
        fop(v, ACC, M_XY, A_MUL, v->vf[27], bc(v, 27, FW)); /* 77B */
        fmadd(v, 27, M_XY, v->vf[1], bc(v, 27, FW)); /* 77C */
        v->i = I_512;
        fop(v, 27, M_XYZ, A_MUL, v->vf[27], v4_splat(v->i)); /* 77D */
        v->i = I_ONE;
        fop(v, 27, M_X, A_MUL, v->vf[27], v4_splat(v->i)); /* 77F */
        sq(v, M_XYZ, 27, AT(6, 2));       /* 780 */
        v->vi[6] = (uint16_t)(v->vi[6] + 4);
    } while ((int16_t)v->vi[11] > 0);     /* 782 ibgtz */
}

/* ---- 0x12B: transform with the clip test ------------------------------------------------------ */
static void transform_clipped(Vu *v) {
    static const int view[4] = {20, 21, 22, 23}, clip_m[4] = {8, 9, 10, 11}, own[4] = {4, 5, 6, 7};

    v->clip_marked = v->fog_carried = 0; /* (this strip's: 0x094's light map pass transforms the batch again) */
    fop(v, 31, M_ALL, A_SUB, v->vf[0], v->vf[0]); /* 12B */
    lq(v, 3, 190);
    v->vi[2] = 0x60;                      /* 12C */
    lq(v, 20, v->vi[2]++);                /* 12D-130 */
    lq(v, 21, v->vi[2]++);
    lq(v, 22, v->vi[2]++);
    lq(v, 23, v->vi[2]++);
    lq(v, 2, 41);                         /* 131 */
    lq(v, 8, 112);                        /* 132-135 */
    lq(v, 9, 113);
    lq(v, 10, 114);
    lq(v, 11, 115);
    v->vi[11] = v->vi[13];                /* 136 */
    v->vi[6] = (uint16_t)(v->vi[5] + 2);
    v->vi[7] = (uint16_t)(v->vi[5] + 0x83);
    v->vi[2] = 0x7FFF;                    /* 139 */
    v->vi[4] = (uint16_t)(v->vi[2] + 1);
    lq(v, 24, AT(6, 0));                  /* 13B */
    lq(v, 26, AT(6, 2));
    v->vi[14] = 0;                        /* 13D */
    v->vi[8] = 0x3F;
    do {
        v->vi[6] = (uint16_t)(v->vi[6] + 4); /* 13F */
        v->vi[1] = mtir(v, 24, FW);       /* 140 */
        v->vi[3] = v->vi[1] & v->vi[9];
        v->vi[2] = v->vi[1] & v->vi[4];
        if (v->vi[3] != 0) {              /* 143 ibeq not taken */
            v->vi[3] = (uint16_t)(v->vi[3] + v->vi[3]); /* 144 (the delay slot) */
            v->vi[3] = (uint16_t)(v->vi[3] + v->vi[3]); /* 145 */
            lq(v, 4, AT(3, 96));          /* 146-149: the index's view matrix */
            lq(v, 5, AT(3, 97));
            lq(v, 6, AT(3, 98));
            lq(v, 7, AT(3, 99));
            /* 14A-14D: by it, each load after its pair's MULA/MADDA has read the old row */
            fop(v, ACC, M_ALL, A_MUL, v->vf[4], bc(v, 24, FX));
            lq(v, 4, AT(3, 112));
            fmadd(v, ACC, M_ALL, v->vf[5], bc(v, 24, FY));
            lq(v, 5, AT(3, 113));
            fmadd(v, ACC, M_ALL, v->vf[6], bc(v, 24, FZ));
            lq(v, 6, AT(3, 114));
            fmadd(v, 28, M_ALL, v->vf[7], bc(v, 0, FW));
            lq(v, 7, AT(3, 115));
            transform(v, 29, own, 24, bc(v, 0, FW)); /* 14E-151 (b 0x15A) */
        } else {
            v->vi[3] = (uint16_t)(v->vi[3] + v->vi[3]); /* 144 */
            transform(v, 28, view, 24, bc(v, 0, FW)); /* 152-155 */
            transform(v, 29, clip_m, 24, bc(v, 0, FW)); /* 156-159 */
        }
        div_q(v, v->vf[0][3], v->vf[28][3]); /* 15A */
        lq(v, 24, AT(6, 0));              /* 15B: the next position */
        /* 15C-15F: fog, clamped */
        fop(v, 30, M_Y, A_SUB, v->vf[3], bc(v, 29, FW));
        fop(v, 30, M_Y, A_MUL, v->vf[30], bc(v, 3, FZ));
        vmax(v, 30, M_Y, v->vf[30], bc(v, 3, FW));
        vmini(v, 30, M_Y, v->vf[30], bc(v, 3, FX));
        clipw(v, 29);                     /* 160 */
        v->vi[11]--;
        ftoi(v, 30, M_ALL, 30, 12);       /* 161 waitq */
        fop(v, 28, M_XYZ, A_MUL, v->vf[28], v4_splat(v->q)); /* 162 */
        v->vi[7] = (uint16_t)(v->vi[7] + 3);
        fop(v, 26, M_XYZ, A_MUL, v->vf[26], v4_splat(v->q)); /* 163 */
        v->vi[1] = (uint16_t)(v->clip & 0xFFF); /* 164 fcget */
        v->vi[8] &= v->vi[1];
        {
            uint16_t adc = v->vi[2];       /* 166 ibne vi02 */

            v->vi[1] = (v->clip & 0x03FFFFu) != 0; /* 167 fcand: this triangle's three */
            if (adc == 0 && v->vi[1] != 0) {
                v->vi[2] = v->vi[4];      /* 16B */
                sq(v, M_ALL, 1, AT(5, 130)); /* 16C: some triangle needs clipping */
                v->vi[2] = (uint16_t)(v->vi[2] + 0x4000);
                v->clip_marked |= 1u << (((uint32_t)(uint16_t)(v->vi[7] - v->vi[5] - 0x83) / 3 - 1) & 31u);
            }
        }
        ftoi(v, 28, M_XYZ, 28, 4);        /* 16E */
        sq(v, M_ALL, 26, AT(7, -3));      /* 16F */
        lq(v, 26, AT(6, 2));              /* 170: the next ST */
        v->vi[1] = mtir(v, 30, FY);       /* 171 */
        v->vi[1] = (uint16_t)(v->vi[1] + v->vi[1]);
        if (v->vi[1] & 0x8000u) {         /* (the fog's own ADC, told apart from the clipper's for mesh_kick) */
            v->fog_carried |= 1u << (((uint32_t)(uint16_t)(v->vi[7] - v->vi[5] - 0x83) / 3 - 1) & 31u);
        }
        v->vi[2] |= v->vi[1];
        isw(v, AT(7, -1), FW, v->vi[2]);  /* 174 */
        sq(v, M_XYZ, 28, AT(7, -1));
    } while ((int16_t)v->vi[11] > 0);     /* 176 ibgtz */
}

/* ---- 0x17C: transform without the clip test (40.w bits 2 and 3 clear) ------------------------- */
static void transform_unclipped(Vu *v) {
    static const int view[4] = {20, 21, 22, 23}, own[4] = {4, 5, 6, 7};

    v->clip_marked = v->fog_carried = 0;  /* (none: this transform leaves nothing to the clipper) */
    lq(v, 3, 190);                        /* 17C */
    v->vi[4] = 0x60;
    lq(v, 20, v->vi[4]++);                /* 17E-181 lqi */
    lq(v, 21, v->vi[4]++);
    lq(v, 22, v->vi[4]++);
    lq(v, 23, v->vi[4]++);
    lq(v, 2, 41);                         /* 182 */
    v->vi[11] = v->vi[13];
    v->vi[6] = (uint16_t)(v->vi[5] + 2);
    v->vi[7] = (uint16_t)(v->vi[5] + 0x83);
    lq(v, 24, AT(6, 0));                  /* 186 */
    lq(v, 26, AT(6, 2));
    do {
        v->vi[6] = (uint16_t)(v->vi[6] + 4); /* 188 */
        v->vi[10] = mtir(v, 24, FW);
        v->vi[3] = v->vi[10] & v->vi[9];
        v->vi[2] = v->vi[10] & v->vi[4];  /* 18B (vi04 is 0x64 here) */
        v->vi[8] = (uint16_t)(v->vi[3] + v->vi[3]); /* 18D, the delay slot of 18C's ibeq */
        if (v->vi[3] != 0) {
            v->vi[8] = (uint16_t)(v->vi[8] + v->vi[8]); /* 18E */
            lq(v, 4, AT(8, 96));          /* 18F-192: the index's view matrix */
            lq(v, 5, AT(8, 97));
            lq(v, 6, AT(8, 98));
            lq(v, 7, AT(8, 99));
            transform(v, 28, own, 24, bc(v, 0, FW)); /* 193-196 (195 b 0x19B) */
        } else {
            transform(v, 28, view, 24, bc(v, 0, FW)); /* 197-19A */
        }
        div_q(v, v->vf[0][3], v->vf[28][3]); /* 19B */
        fop(v, 30, M_Y, A_SUB, v->vf[3], bc(v, 28, FW)); /* 19C-19F: fog, clamped */
        fop(v, 30, M_Y, A_MUL, v->vf[30], bc(v, 3, FZ));
        vmax(v, 30, M_Y, v->vf[30], bc(v, 3, FW));
        vmini(v, 30, M_Y, v->vf[30], bc(v, 3, FX));
        ftoi(v, 30, M_ALL, 30, 12);       /* 1A0, 1A1 waitq */
        fop(v, 28, M_XYZ, A_MUL, v->vf[28], v4_splat(v->q)); /* 1A2 */
        fop(v, 26, M_XYZ, A_MUL, v->vf[26], v4_splat(v->q)); /* 1A3 */
        v->vi[7] = (uint16_t)(v->vi[7] + 3);
        v->vi[11]--;                      /* 1A4 */
        ftoi(v, 28, M_XYZ, 28, 4);        /* 1A5 */
        lq(v, 24, AT(6, 0));
        sq(v, M_ALL, 26, AT(7, -3));      /* 1A6 */
        lq(v, 26, AT(6, 2));              /* 1A7 */
        v->vi[1] = mtir(v, 30, FY);       /* 1A8 */
        v->vi[1] = (uint16_t)(v->vi[1] + v->vi[1]);
        v->vi[2] |= v->vi[1];
        isw(v, AT(7, -1), FW, v->vi[2]);  /* 1AB */
        sq(v, M_XYZ, 28, AT(7, -1));
    } while ((int16_t)v->vi[11] > 0);     /* 1AD ibgtz */
}

static void mesh_kick(Vu *v, uint32_t strip_at);

/* ---- 0x231: the light map pass's colours (42.z = 2): the vertex colours by 52, no lights; alpha from fog ---- */
static void light_map_colours(Vu *v) {
    v->i = I_255;                         /* 231 */
    lq(v, 2, 41);
    lq(v, 3, 43);
    lq(v, 4, 185);
    lq(v, 5, 186);
    lq(v, 6, 187);
    lq(v, 21, 52);
    v->vi[11] = v->vi[13];                /* 238 */
    v->vi[6] = (uint16_t)(v->vi[5] + 2);
    lq(v, 27, AT(6, 3));
    v->vi[7] = (uint16_t)(v->vi[5] + 0x83);
    lq(v, 28, AT(7, 1));
    fop(v, 13, M_XYZ, A_ADD, v->vf[0], v4_splat(v->i)); /* 23D */
    /* 23E-249, pipelined as 0x213's: its first stores are before the batch's */
    do {
        fop(v, 11, M_ALL, A_ADD, v->vf[8], v->vf[10]); /* 23E */
        v->vi[7] = (uint16_t)(v->vi[7] + 3);
        fop(v, ACC, M_ALL, A_MUL, v->vf[4], bc(v, 2, FX)); /* 23F */
        v->vi[6] = (uint16_t)(v->vi[6] + 4);
        fmadd(v, 7, M_ALL, v->vf[27], bc(v, 2, FY)); /* 240 */
        v->vi[11]--;
        ftoi(v, 30, M_ALL, 13, 0);        /* 241 */
        fop(v, ACC, M_ALL, A_MUL, v->vf[5], bc(v, 3, FX)); /* 242 */
        fmadd(v, 8, M_ALL, v->vf[27], bc(v, 3, FY)); /* 243 */
        fop(v, 12, M_ALL, A_ADD, v->vf[9], v->vf[11]); /* 244 */
        fop(v, 10, M_ALL, A_MUL, v->vf[7], v->vf[0]); /* 245 */
        sq(v, M_ALL, 30, AT(7, -8));
        fop(v, ACC, M_ALL, A_MUL, v->vf[6], bc(v, 3, FZ)); /* 246 */
        lq(v, 28, AT(7, 1));
        fmadd(v, 9, M_ALL, v->vf[27], bc(v, 3, FW)); /* 247: reads vf27 before the load */
        lq(v, 27, AT(6, 3));
        fop(v, 8, M_ALL, A_MUL, v->vf[21], v->vf[8]); /* 248 ibgtz */
        vmini(v, 13, M_W, v->vf[12], v4_splat(v->i)); /* 249, the delay slot */
    } while ((int16_t)v->vi[11] > 0);
    ftoi(v, 30, M_ALL, 13, 0);            /* 24A */
    fop(v, 11, M_ALL, A_ADD, v->vf[8], v->vf[10]); /* 24B */
    fop(v, 12, M_ALL, A_ADD, v->vf[9], v->vf[11]); /* 24C */
    vmini(v, 13, M_W, v->vf[12], v4_splat(v->i)); /* 24D */
    sq(v, M_ALL, 30, AT(7, -5));          /* 24E: the store reads vf30 before the FTOI writes it */
    ftoi(v, 30, M_ALL, 13, 0);
    sq(v, M_ALL, 30, AT(7, -2));          /* 24F */
    /* 250-25F: each vertex's alpha, its XYZF2's fog (bits 4-11) / 4080 times the alpha */
    v->vi[11] = v->vi[13];
    v->vi[7] = (uint16_t)(v->vi[5] + 0x83);
    v->vi[1] = 0xFF0;
    v->i = I_1_4080TH;                    /* 253 */
    do {
        v->vi[6] = ilw(v, AT(7, 2), FW);  /* 254 */
        v->vi[6] &= v->vi[1];
        lq_fields(v, 28, M_W, AT(7, 1));  /* 256 */
        mfir(v, 28, M_Z, v->vi[6]);
        itof(v, 28, M_ZW, 28, 0);         /* 258 */
        v->vi[11]--;
        fop(v, 28, M_Z, A_MUL, v->vf[28], v4_splat(v->i)); /* 259 */
        fop(v, 28, M_W, A_MUL, v->vf[28], bc(v, 28, FZ)); /* 25A */
        ftoi(v, 28, M_ZW, 28, 0);         /* 25B */
        sq(v, M_W, 28, AT(7, 1));         /* 25C */
        v->vi[7] = (uint16_t)(v->vi[7] + 3);
    } while ((int16_t)v->vi[11] > 0);     /* 25E ibgtz */
    v->vi[7] = (uint16_t)(v->vi[5] + 0x82); /* 260 */
    lq(v, 31, AT(5, 130));                /* 261: 1.0 when a triangle needs clipping */
    fop(v, 31, M_X, A_SUB, v->vf[31], v->vf[1]); /* 262 */
    lq(v, 30, AT(5, 0));                  /* 263-264: the tag, before the strip */
    sq(v, M_ALL, 30, AT(5, 130));
    v->vi[1] = (v->last_zuo & 0xFu) ? 1 : 0; /* 266 fsand 0x1: 262's Z */
    if (v->native) {                      /* 267 */
        mesh_kick(v, v->vi[7]);
    } else {
        vu1_xgkick(v->vi[7]);
    }
}

/* ---- 0x1B5: the light directions (from 0x1AF, 42.z not 2) ---------------------------------------- */
static void light_directions(Vu *v) {
    lq(v, 15, 160);                       /* 1B5 */
    lq(v, 16, 48);
    lq(v, 17, 49);
    lq(v, 18, 50);
    fop(v, 15, M_ALL, A_ADD, v->vf[15], bc(v, 2, FZ)); /* 1B9 */
    lq(v, 19, 51);
    v->vi[11] = v->vi[13];                /* 1BA */
    v->vi[6] = (uint16_t)(v->vi[5] + 2);
    v->vi[7] = (uint16_t)(v->vi[5] + 0x83);
    v->vi[10] = ilw(v, AT(6, 0), FW);     /* 1BD */
    lq(v, 25, AT(6, 1));
    v->vi[3] = v->vi[10] & v->vi[9];
    v->vi[8] = (uint16_t)(v->vi[3] + v->vi[3]);
    v->vi[8] = (uint16_t)(v->vi[8] + v->vi[3]);
    lq(v, 12, AT(8, 148));                /* 1C2-1C4: the index's normal matrix */
    lq(v, 13, AT(8, 149));
    lq(v, 14, AT(8, 150));
    /* 1C5-1D1, pipelined: a vertex's normal is turned while the one before is coloured */
    do {
        fmadd(v, 30, M_ALL, v->vf[19], bc(v, 30, FW)); /* 1C5 */
        v->vi[10] = ilw(v, AT(6, 4), FW);
        fop(v, ACC, M_ALL, A_MUL, v->vf[12], bc(v, 25, FX)); /* 1C6 */
        v->vi[6] = (uint16_t)(v->vi[6] + 4);
        fmadd(v, ACC, M_ALL, v->vf[13], bc(v, 25, FY)); /* 1C7 */
        v->vi[11]--;
        fmadd(v, ACC, M_ALL, v->vf[14], bc(v, 25, FZ)); /* 1C8 */
        v->vi[3] = v->vi[10] & v->vi[9];
        sq(v, M_ALL, 30, AT(7, -2));      /* 1C9: the store reads vf30 before the MADD writes it */
        fmadd(v, 30, M_ALL, v->vf[15], bc(v, 0, FW));
        v->vi[8] = (uint16_t)(v->vi[3] + v->vi[3]); /* 1CA */
        v->vi[8] = (uint16_t)(v->vi[8] + v->vi[3]);
        lq(v, 25, AT(6, 1));              /* 1CC */
        vmax(v, 30, M_ALL, v->vf[30], bc(v, 0, FX)); /* 1CD */
        lq(v, 12, AT(8, 148));
        lq(v, 13, AT(8, 149));            /* 1CE */
        fop(v, ACC, M_ALL, A_MUL, v->vf[16], bc(v, 30, FX)); /* 1CF */
        lq(v, 14, AT(8, 150));
        fmadd(v, ACC, M_ALL, v->vf[17], bc(v, 30, FY)); /* 1D0 ibgtz */
        fmadd(v, ACC, M_ALL, v->vf[18], bc(v, 30, FZ)); /* 1D1, the delay slot */
        v->vi[7] = (uint16_t)(v->vi[7] + 3);
    } while ((int16_t)v->vi[11] > 0);
    fmadd(v, 30, M_ALL, v->vf[19], bc(v, 30, FW)); /* 1D2 */
    sq(v, M_ALL, 30, AT(7, -2));          /* 1D3 */
}

/* ---- 0x1D4: the point lights (42.y of them) --------------------------------------------------- */
static void point_lights(Vu *v) {
    lq(v, 2, 41);                         /* 1D4 */
    v->vi[12] = ilw(v, 42, FY);
    v->vi[8] = 0xAD;
    v->vi[9] = 0x3C;                      /* 1D8, the delay slot */
    if (v->vi[12] == 0) {                 /* 1D7 */
        return;
    }
    do {
        lq(v, 8, v->vi[8]++);             /* 1D9 lqi: the light's position */
        lq(v, 9, AT(9, 1));               /* its colour and reach */
        v->vi[11] = v->vi[13];
        v->vi[12]--;
        v->vi[6] = (uint16_t)(v->vi[5] + 2);
        fop(v, 9, M_W, A_ADD, v->vf[9], bc(v, 2, FZ)); /* 1DE */
        lq(v, 24, AT(6, 0));
        lq(v, 25, AT(6, 1));              /* 1DF */
        v->vi[7] = (uint16_t)(v->vi[5] + 0x83);
        lq(v, 28, AT(7, 1));              /* 1E1: the colour so far */
        /* 1E2-1F3, pipelined two vertices deep: its stores start two vertices before the batch */
        do {
            fop(v, 10, M_ALL, A_SUB, v->vf[8], v->vf[24]); /* 1E2 */
            v->vi[7] = (uint16_t)(v->vi[7] + 3);
            rsqrt_q(v, v->vf[0][3], v->vf[12][0]); /* 1E3 (the upper reads nothing it writes) */
            vmax(v, 23, M_Z, v->vf[0], bc(v, 23, FX));
            fop(v, ACC, M_W, A_MUL, v->vf[1], bc(v, 1, FW)); /* 1E4 */
            v->vi[6] = (uint16_t)(v->vi[6] + 4);
            fmadd(v, 12, M_W, v->vf[8], bc(v, 12, FX)); /* 1E5 */
            v->i = I_255;
            esadd(v, 10);                 /* 1E6 */
            fop(v, 21, M_ALL, A_MUL, v->vf[10], v->vf[25]);
            fop(v, 30, M_ALL, A_MUL, v->vf[23], v->vf[14]); /* 1E7 */
            v->vf[15] = v->vf[31];
            v->vf[31] = v->vf[29];        /* 1E8 */
            vmax(v, 13, M_Z, v->vf[0], bc(v, 12, FW)); /* 1E9 */
            v->vf[29] = v->vf[28];
            fop(v, ACC, M_ALL, A_MUL, v->vf[10], bc(v, 25, FX)); /* 1EA */
            v->vf[23] = v->vf[22];
            fmadd(v, ACC, M_ALL, v->vf[1], bc(v, 21, FY)); /* 1EB */
            fmadd(v, 22, M_ALL, v->vf[1], bc(v, 21, FZ)); /* 1EC */
            v->vi[11]--;
            fop(v, 13, M_ALL, A_MUL, v->vf[13], v->vf[13]); /* 1ED */
            lq(v, 24, AT(6, 0));
            fop(v, ACC, M_ALL, A_MUL, v->vf[1], v->vf[15]); /* 1EE */
            lq(v, 25, AT(6, 1));
            fmadd(v, 30, M_ALL, v->vf[9], bc(v, 30, FZ)); /* 1EF */
            lq(v, 28, AT(7, 1));
            fop(v, ACC, M_ALL, A_MUL, v->vf[1], bc(v, 9, FW)); /* 1F1 */
            v->vf[12] = v4_splat(v->p);   /* mfp */
            fmadd(v, 23, M_X, v->vf[23], v4_splat(v->q)); /* 1F2 maddq.x, ibne */
            sq(v, M_XYZ, 30, AT(7, -8));  /* 1F3, the delay slot */
            fop(v, 14, M_ALL, A_MUL, v->vf[13], v->vf[13]);
        } while (v->vi[11] != 0);
        fop(v, ACC, M_W, A_MUL, v->vf[1], bc(v, 1, FW)); /* 1F4 */
        rsqrt_q(v, v->vf[0][3], v->vf[12][0]); /* 1F5: both read vf12 before the MADD writes .w */
        fmadd(v, 12, M_W, v->vf[8], bc(v, 12, FX));
        vmax(v, 23, M_Z, v->vf[0], bc(v, 23, FX)); /* 1F6 */
        vmax(v, 13, M_Z, v->vf[0], bc(v, 12, FW)); /* 1F7 */
        fop(v, 30, M_ALL, A_MUL, v->vf[23], v->vf[14]); /* 1F8 */
        fop(v, 13, M_ALL, A_MUL, v->vf[13], v->vf[13]); /* 1F9 */
        v->vf[23] = v->vf[22];
        fop(v, ACC, M_ALL, A_MUL, v->vf[1], v->vf[31]); /* 1FA */
        fmadd(v, 30, M_ALL, v->vf[9], bc(v, 30, FZ)); /* 1FB */
        fop(v, 14, M_ALL, A_MUL, v->vf[13], v->vf[13]); /* 1FC */
        fop(v, ACC, M_ALL, A_MUL, v->vf[1], bc(v, 9, FW)); /* 1FD waitq */
        fmadd(v, 23, M_X, v->vf[23], v4_splat(v->q)); /* 1FE */
        vmax(v, 23, M_Z, v->vf[0], bc(v, 23, FX)); /* 1FF */
        sq(v, M_XYZ, 30, AT(7, -5));
        fop(v, 30, M_ALL, A_MUL, v->vf[23], v->vf[14]); /* 200 */
        fop(v, ACC, M_ALL, A_MUL, v->vf[1], v->vf[29]); /* 201 */
        fmadd(v, 30, M_ALL, v->vf[9], bc(v, 30, FZ)); /* 202 */
        sq(v, M_XYZ, 30, AT(7, -2));      /* 203 */
        v->vi[9] = (uint16_t)(v->vi[9] + 2); /* 206, the delay slot */
    } while (v->vi[12] != 0);             /* 205 */
}

/* ---- 0x207: the colours (ambient + lights, by the vertex colour, to 255), the strip kicked ------ */
/* ---- --native-draw: the batch as a mesh ---------------------------------------------------- */

/* The batch mesh_kick last gave the renderer (its vertices mesh_kick's), for its clipper's pieces (piece_mesh_kick).
   Only the DMA controller's thread uses it, within one run. */
static PortGsMesh batch;

/* A piece of the clipper's: down PATH1, or with native draws to the renderer for the game's frame alone (and to the
   reference and recordings) */
static void piece_kick(Vu *v, uint32_t address) {
    if (!v->native) {
        vu1_xgkick(address);
    } else {
        vu1_frame_piece_kick(address);
    }
}

/* Whether a clipped triangle of the batch reaches behind the camera (a corner's clip w <= 0): there the GPU's
   clipping (by w) is not the VU's (by |w|), whole or moved */
static int clips_behind(const PortGsMesh *mesh) {
    for (uint32_t i = 2; i < mesh->count; i++) {
        if (!(mesh->vertices[i].flags & PORT_GS_MESH_CLIPPED)) {
            continue;
        }
        for (uint32_t c = i - 2; c <= i; c++) {
            const PortGsMeshVertex *p = &mesh->vertices[c];
            const float *m = mesh->clip[p->matrix];
            if (m[3] * p->x + m[7] * p->y + m[11] * p->z + m[15] <= 0.0f) {
                return 1;
            }
        }
    }
    return 0;
}


static float word_float(const uint32_t *q, int field) {
    float f;

    memcpy(&f, &q[field], 4);
    return f;
}

static void matrix(Vu *v, uint32_t address, float out[16]) {
    memcpy(out, qword(v, address), 64);
}

/* Where the strip at strip_at would be kicked: the batch, as the program has left it, to the renderer. The
   input's qwords (from TOP + 2, four a vertex) hold the position and the texture coordinates as floats by now
   (w: the matrix index, bit 15 "no drawing kick"); the strip (three a vertex from strip_at + 1) the lit colour.
   (XYZF2's 0x4000 marks a triangle left to the clipper, but the fog shifted into w can set it too: the
   transform's marks are kept in clip_marked. The fog can set its ADC too: such a triangle is not drawn.) */
static void mesh_kick(Vu *v, uint32_t strip_at) {
    static PortGsMeshVertex vertices[N_MAX];
    static uint8_t strip[32768];
    uint32_t top = v->vi[5], n = qword(v, top)[0] & 0x7FFFu;
    PortGsMesh mesh;

    memset(&mesh, 0, sizeof(mesh));
    for (uint32_t i = 0; i < n && i < N_MAX; i++) {
        const uint32_t *position = qword(v, top + 2 + 4 * i), *st = qword(v, top + 4 + 4 * i);
        const uint32_t *rgbaq = qword(v, strip_at + 2 + 3 * i);
        PortGsMeshVertex *o = &vertices[i];

        o->x = word_float(position, FX);
        o->y = word_float(position, FY);
        o->z = word_float(position, FZ);
        o->matrix = v->clip_test ? position[FW] & 3u : 0u;
        o->s = word_float(st, FX);
        o->t = word_float(st, FY);
        o->q = word_float(st, FZ);
        o->rgba = (rgbaq[0] & 0xFFu) | (rgbaq[1] & 0xFFu) << 8 | (rgbaq[2] & 0xFFu) << 16 | (rgbaq[3] & 0xFFu) << 24;
        const uint32_t *xyzf = qword(v, strip_at + 3 + 3 * i);
        uint32_t clipped = (v->clip_marked >> i) & 1u;
        /* Drawn as the GS would: neither the batch's ADC nor the strip's. The strip's is set for the triangles left
           to the clipper (drawn here whole, the GPU clipping them) and also by the fog: the program puts its FTOI12
           shifted left by one into XYZF2's w, so a fog of 4 or more (the game's "no fog" constants) carries into
           bit 15, and the GS draws no triangle there. Area 92's world, for one, is so left out on the PS2. A
           triangle left to the clipper is left out too where its own fog carried (fog_carried): the clipper's
           pieces carry it on (exact where the fog is the same all over, as with those constants). */
        uint32_t fogged = (v->fog_carried >> i) & 1u;
        o->flags = !(position[FW] & 0x8000u) && (!(xyzf[FW] & 0x8000u) || (clipped && !fogged)) ? PORT_GS_MESH_DRAWN
                                                                                                    : 0u;
        o->flags |= clipped ? PORT_GS_MESH_CLIPPED : 0u;
    }
    mesh.strip = strip;
    mesh.strip_bytes = port_gif_path1_read(strip_at, strip);
    mesh.vertices = vertices;
    mesh.count = n < N_MAX ? n : N_MAX;
    for (int k = 0; k < 4; k++) {
        matrix(v, v->clip_test ? 96u + 4u * (uint32_t)k : 96u, mesh.screen[k]);
        matrix(v, 112u + 4u * (uint32_t)k, mesh.clip[k]);
    }
    memcpy(mesh.fog, qword(v, 190), 16);
    mesh.clip_test = v->clip_test;
    /* The batch's triangles left to the clipper: in the game's frame VU1's own pieces of them, exact (the VU clips by
       |w| and its own way, the GPU by w: area 70's lit passes were 55% of the picture off, area 40's swing 4.7%). In
       the pictures between the triangles whole, as the mesh, moved with it and clipped by the GPU, unless one reaches
       behind the camera: there the GPU's cut is not the VU's in any picture (between_check: area 70's lit passes dark
       and tinted, area 63 black in the pictures between; the GPU puts the attributes where it cuts by the screen's
       places, and a corner behind the eye has none), so the pictures between draw VU1's pieces too, put back in the
       batch's space so that they move and turn with it (piece_mesh_kick; standing, they came loose from the ground
       near the camera). */
    v->clips_behind_camera = clips_behind(&mesh);
    for (uint32_t i = 0; i < mesh.count; i++) {
        if (!(vertices[i].flags & PORT_GS_MESH_CLIPPED)) {
            continue;
        }
        if (v->clips_behind_camera) {
            vertices[i].flags &= ~(uint32_t)PORT_GS_MESH_DRAWN;
        } else {
            vertices[i].flags |= PORT_GS_MESH_BETWEEN_ONLY;
        }
    }
    batch = mesh;
    vu1_mesh_kick(&mesh);
}

static void colour_and_kick(Vu *v) {
    v->i = I_255;                         /* 207 */
    lq(v, 2, 41);
    lq(v, 3, 43);
    lq(v, 4, 185);
    lq(v, 5, 186);
    lq(v, 6, 187);
    lq(v, 21, 52);
    v->vi[11] = v->vi[13];                /* 20E */
    v->vi[6] = (uint16_t)(v->vi[5] + 2);
    lq(v, 27, AT(6, 3));
    v->vi[7] = (uint16_t)(v->vi[5] + 0x83);
    lq(v, 28, AT(7, 1));
    /* 213-21E, pipelined: its first stores are before the batch's */
    do {
        fop(v, 11, M_ALL, A_ADD, v->vf[8], v->vf[10]); /* 213 */
        v->vi[7] = (uint16_t)(v->vi[7] + 3);
        fop(v, ACC, M_ALL, A_MUL, v->vf[4], bc(v, 2, FX)); /* 214 */
        v->vi[6] = (uint16_t)(v->vi[6] + 4);
        fmadd(v, 7, M_ALL, v->vf[27], bc(v, 2, FY)); /* 215 */
        v->vi[11]--;
        ftoi(v, 30, M_ALL, 13, 0);        /* 216 */
        fop(v, ACC, M_ALL, A_MUL, v->vf[5], bc(v, 3, FX)); /* 217 */
        fmadd(v, 8, M_ALL, v->vf[27], bc(v, 3, FY)); /* 218 */
        fop(v, 12, M_ALL, A_ADD, v->vf[9], v->vf[11]); /* 219 */
        fop(v, 10, M_ALL, A_MUL, v->vf[7], v->vf[28]); /* 21A */
        sq(v, M_ALL, 30, AT(7, -8));
        fop(v, ACC, M_ALL, A_MUL, v->vf[6], bc(v, 3, FZ)); /* 21B */
        lq(v, 28, AT(7, 1));
        fmadd(v, 9, M_ALL, v->vf[27], bc(v, 3, FW)); /* 21C: reads vf27 before the load */
        lq(v, 27, AT(6, 3));
        fop(v, 8, M_ALL, A_MUL, v->vf[21], v->vf[8]); /* 21D ibgtz */
        vmini(v, 13, M_ALL, v->vf[12], v4_splat(v->i)); /* 21E, the delay slot */
    } while ((int16_t)v->vi[11] > 0);
    ftoi(v, 30, M_ALL, 13, 0);            /* 21F */
    fop(v, 11, M_ALL, A_ADD, v->vf[8], v->vf[10]); /* 220 */
    fop(v, 12, M_ALL, A_ADD, v->vf[9], v->vf[11]); /* 221 */
    vmini(v, 13, M_ALL, v->vf[12], v4_splat(v->i)); /* 222 */
    sq(v, M_ALL, 30, AT(7, -5));          /* 223: the store reads vf30 before the FTOI writes it */
    ftoi(v, 30, M_ALL, 13, 0);
    sq(v, M_ALL, 30, AT(7, -2));          /* 224 */
    v->vi[7] = (uint16_t)(v->vi[5] + 0x82);
    lq(v, 31, AT(5, 130));                /* 226: 1.0 when a triangle needs clipping */
    fop(v, 31, M_X, A_SUB, v->vf[31], v->vf[1]); /* 227 */
    lq(v, 30, AT(5, 0));                  /* 228-229: the tag, before the strip */
    sq(v, M_ALL, 30, AT(5, 130));
    v->vi[1] = (v->last_zuo & 0xFu) ? 1 : 0; /* 22B fsand 0x1: 227's Z */
    if (v->native) {                      /* 22C */
        mesh_kick(v, v->vi[7]);
    } else {
        vu1_xgkick(v->vi[7]);
    }
}

/* ---- 0x446: where an edge crosses plane vi03; the new vertex into the pool at vi04 ------------ */
static void edge_crossing(Vu *v) {
    int bit;

    fop(v, 31, M_ALL, A_SUB, v->vf[0], bc(v, 0, FW)); /* 446: -1 */
    v->vf[4] = v->vf[10];                 /* 447 */
    v->vi[2] = 1;
    /* 449-462: the plane's axis (x, y, z: vf04 and vf05 turned to it) and side (+1 or -1) */
    for (bit = 0; bit < 6; bit++) {
        int sign_reg = bit & 1 ? 31 : 1;

        if (bit == 2 || bit == 4) {
            mr32(v, 4, 4);                /* 451, 45A */
        }
        fop(v, 2, M_ALL, A_MUL, v->vf[sign_reg], bc(v, 0, FW));
        v->vi[10] = v->vi[3] & v->vi[2];
        if (bit == 0) {
            v->vf[5] = v->vf[11];         /* 44A */
        }
        if (bit == 2 || bit == 4) {
            mr32(v, 5, 5);                /* 453, 45C */
        }
        v->vi[2] = (uint16_t)(v->vi[2] + v->vi[2]); /* the delay slot */
        if (v->vi[10] != 0) {
            break;
        }
    }
    /* vi03 is always one of the six planes, so 0x463's branch is never reached */
    fop(v, 24, M_ALL, A_MUL, v->vf[10], bc(v, 2, FX)); /* 464 */
    v->vi[10] = ilw(v, AT(8, 0), FY);
    fop(v, 25, M_ALL, A_MUL, v->vf[11], bc(v, 2, FX)); /* 465 */
    v->vi[2] = ilw(v, AT(8, 0), FZ);
    lq(v, 10, AT(10, 928));               /* 466-467 */
    lq(v, 11, AT(2, 928));
    fop(v, 24, M_X, A_SUB, v->vf[4], bc(v, 24, FW)); /* 468 */
    lq(v, 13, AT(10, 929));
    fop(v, 25, M_X, A_SUB, v->vf[5], bc(v, 25, FW)); /* 469 */
    lq(v, 14, AT(2, 929));
    lq(v, 16, AT(10, 930));               /* 46A-46B */
    lq(v, 17, AT(2, 930));
    fop(v, 6, M_X, A_SUB, v->vf[24], v->vf[25]); /* 46C */
    vabs(v, 24, M_ALL, 24);                        /* 46D-46F */
    vabs(v, 25, M_ALL, 25);
    vabs(v, 6, M_ALL, 6);
    fop(v, 24, M_ALL, A_MUL, v->vf[1], bc(v, 24, FX)); /* 470 */
    div_q(v, v->vf[0][3], v->vf[6][0]);
    fop(v, 25, M_ALL, A_MUL, v->vf[1], bc(v, 25, FX)); /* 471 */
    fop(v, 25, M_ALL, A_MUL, v->vf[25], v4_splat(v->q)); /* 472 waitq */
    fop(v, 24, M_W, A_SUB, v->vf[0], bc(v, 25, FW)); /* 473 */
    fop(v, ACC, M_ALL, A_MUL, v->vf[10], bc(v, 25, FW)); /* 474 */
    v->i = I_TENTH;
    fmadd(v, 12, M_ALL, v->vf[11], bc(v, 24, FW)); /* 475: position */
    fop(v, ACC, M_ALL, A_MUL, v->vf[13], bc(v, 25, FW)); /* 476 */
    fmadd(v, 15, M_ALL, v->vf[14], bc(v, 24, FW)); /* 477: ST */
    fop(v, ACC, M_ALL, A_MUL, v->vf[16], bc(v, 25, FW)); /* 478 */
    sq(v, M_ALL, 12, v->vi[4]++);         /* 479: the store before the MADD */
    fmadd(v, 18, M_ALL, v->vf[17], bc(v, 24, FW)); /* colour */
    fop(v, 18, M_ALL, A_ADD, v->vf[18], v4_splat(v->i)); /* 47A */
    sq(v, M_ALL, 15, v->vi[4]++);         /* 47B */
    sq(v, M_ALL, 18, v->vi[4]++);         /* 47D, the delay slot of jr */
}

/* the new vertex's index in the pool (0x3A0, three qwords each) */
static ALWAYS_INLINE uint16_t new_vertex(Vu *v) {
    return (uint16_t)(v->vi[4] - 0x3A3);
}

/* ---- 0x47E: the polygon at vi08 (vi12 edges) clipped against plane vi03, into vi09 ------------- */
static void clip_polygon(Vu *v) {
    v->vi[14] = v->vi[12];                /* 47E */
    isw(v, 912, FX, v->vi[8]);
    isw(v, 912, FY, v->vi[9]);
    isw(v, 912, FZ, 0);
    for (;;) {
        uint16_t outside_a, outside_b;

        v->vi[10] = ilw(v, AT(8, 0), FY); /* 482: the edge's ends, a and b */
        lq(v, 10, AT(10, 928));
        v->vi[2] = ilw(v, AT(8, 0), FZ);
        lq(v, 11, AT(2, 928));
        clipw(v, 10);                     /* 487 */
        outside_a = (uint16_t)(v->clip & 0xFFF); /* 48B fcget: only 487's CLIP has landed */
        clipw(v, 11);                     /* 489 */
        outside_b = (uint16_t)(v->clip & 0xFFF); /* 48D */
        v->vi[2] = outside_a & v->vi[3];  /* 48C */
        v->vi[1] = outside_b & v->vi[3];  /* 48E */
        if (v->vi[2] == 0 && v->vi[1] == 0) {
            lq(v, 5, AT(8, 0));           /* 493: both in: the edge as it is */
            v->vi[8]++;
            v->vi[9]++;
            sq(v, M_ALL, 5, AT(9, -1));
        } else if (v->vi[2] == 0) {
            /* 499: a in, b out: a to the crossing */
            v->vi[2] = 0x446;
            isw(v, 913, FY, v->vi[15]);
            v->vi[15] = 0x49D;
            edge_crossing(v);
            v->vi[10] = ilw(v, 912, FZ);  /* 49D */
            v->vi[15] = ilw(v, 913, FY);
            lq(v, 5, AT(8, 0));           /* 4A3 / 4AE */
            v->vi[2] = new_vertex(v);
            if (v->vi[10] != 0) {
                /* 4A3: and the crossing to where the polygon came back in; it is closed */
                isw(v, AT(9, 0), FZ, v->vi[2]);
                isw(v, AT(9, 1), FY, v->vi[2]);
                sq(v, M_XYW, 5, AT(9, 0));
                isw(v, AT(9, 1), FZ, v->vi[10]);
                v->vi[9] = (uint16_t)(v->vi[9] + 2);
                v->vi[12] = (uint16_t)(v->vi[12] - v->vi[14]);
                v->vi[12] = (uint16_t)(v->vi[12] + 2);
                break;                    /* 4AC b 0x4DE */
            }
            isw(v, AT(9, 0), FZ, v->vi[2]); /* 4B0: the crossing kept for where it comes back */
            isw(v, 912, FZ, v->vi[2]);
            sq(v, M_XYW, 5, AT(9, 0));
            v->vi[8]++;
            v->vi[9]++;
        } else if (v->vi[1] == 0) {
            /* 4B9: a out, b in: from the crossing to b */
            v->vi[2] = 0x446;
            isw(v, 913, FY, v->vi[15]);
            v->vi[15] = 0x4BD;
            edge_crossing(v);
            v->vi[10] = ilw(v, 912, FZ);  /* 4BD */
            v->vi[15] = ilw(v, 913, FY);
            lq(v, 5, AT(8, 0));           /* 4C3 / 4CE */
            v->vi[2] = new_vertex(v);
            if (v->vi[10] != 0) {
                /* 4C3: and from where the polygon went out to the crossing */
                isw(v, AT(9, 0), FZ, v->vi[2]);
                isw(v, AT(9, 1), FY, v->vi[2]);
                sq(v, M_XZW, 5, AT(9, 1));
                isw(v, AT(9, 0), FY, v->vi[10]);
                v->vi[9] = (uint16_t)(v->vi[9] + 2);
                v->vi[8]++;
                v->vi[12]++;
            } else {
                isw(v, AT(9, 0), FY, v->vi[2]); /* 4D0 */
                isw(v, 912, FZ, v->vi[2]);
                sq(v, M_XZW, 5, AT(9, 0));
                v->vi[8]++;
                v->vi[9]++;
            }
        } else {
            v->vi[8]++;                   /* 4D7: both out */
            v->vi[12]--;
        }
        v->vi[14]--;                      /* 4DA */
        if (v->vi[14] == 0) {
            break;
        }
    }
    v->vi[9] = ilw(v, 912, FX);           /* 4DE: the lists swap */
    v->vi[8] = ilw(v, 912, FY);
}

/* ---- 0x3B1: each marked triangle clipped and kicked again as a fan ---------------------------- */
/* (--native-draw) The polygon's corner the output loop has just loaded (vf10 its clip place, vf13 its S T Q), kept
   for piece_mesh_kick */
static void keep_piece_corner(Vu *v) {
    if (v->piece_count < VU_PIECE_MOST) {
        memcpy(v->piece_clip[v->piece_count], &v->vf[10], sizeof(v->piece_clip[0]));
        memcpy(v->piece_stq[v->piece_count], &v->vf[13], sizeof(v->piece_stq[0]));
    }
    v->piece_count++;
}

/* Where corner `clip` (a clip place) lies among a triangle's corners `c` (theirs): the l_i, adding up to 1, with
   sum l_i c_i nearest it (the clipper cuts the edges in clip space, so a corner of its pieces is exactly such a mix).
   0 where the triangle is a line in clip space. */
static int mix_of_corners(const double c[3][4], const float clip[4], double l[3]) {
    double a[4], b[4], r[4], aa = 0, ab = 0, bb = 0, ar = 0, br = 0, det;

    for (int k = 0; k < 4; k++) {
        a[k] = c[1][k] - c[0][k];
        b[k] = c[2][k] - c[0][k];
        r[k] = (double)clip[k] - c[0][k];
        aa += a[k] * a[k];
        ab += a[k] * b[k];
        bb += b[k] * b[k];
        ar += a[k] * r[k];
        br += b[k] * r[k];
    }
    det = aa * bb - ab * ab;
    if (!(fabs(det) > 1e-12 * (aa * bb)) || !isfinite(det)) {
        return 0;
    }
    l[1] = (ar * bb - br * ab) / det;
    l[2] = (br * aa - ar * ab) / det;
    l[0] = 1.0 - l[1] - l[2];
    return 1;
}

/* The piece just kicked (its tag at 0x348, then ST, RGBAQ and XYZF2 for each corner) to the renderer as a mesh in the
   batch's own space, for the pictures between: each corner put back where the mix of its triangle's corners (the
   strip's vertices last - 2 to last) is, so it moves and turns with the batch. The game's frame draws VU1's piece. */
static void piece_mesh_kick(Vu *v, uint32_t last) {
    static PortGsMeshVertex corners[VU_PIECE_MOST];
    static uint8_t packet[16 * (1 + 3 * VU_PIECE_MOST)];
    uint32_t n = qword(v, 840)[0] & 0x7FFFu;
    PortGsMesh piece = batch;
    double c[3][4];

    if (last < 2 || last >= batch.count || n != v->piece_count || n < 3 || n > VU_PIECE_MOST) {
        return;
    }
    for (int i = 0; i < 3; i++) {
        const PortGsMeshVertex *p = &batch.vertices[last - 2 + (uint32_t)i];
        const float *m = batch.clip[p->matrix];

        for (int k = 0; k < 4; k++) {
            c[i][k] = (double)m[k] * p->x + (double)m[4 + k] * p->y + (double)m[8 + k] * p->z + m[12 + k];
        }
    }
    for (uint32_t k = 0; k < n; k++) {
        const PortGsMeshVertex *t = &batch.vertices[last - 2];
        const uint32_t *rgbaq = qword(v, 0x349 + 3 * k + 1), *xyzf = qword(v, 0x349 + 3 * k + 2);
        PortGsMeshVertex *o = &corners[k];
        double l[3];
        int most = 0;

        if (!mix_of_corners(c, v->piece_clip[k], l)) {
            return;
        }
        most = l[1] > l[most] ? 1 : most;
        most = l[2] > l[most] ? 2 : most;
        o->x = (float)(l[0] * t[0].x + l[1] * t[1].x + l[2] * t[2].x);
        o->y = (float)(l[0] * t[0].y + l[1] * t[1].y + l[2] * t[2].y);
        o->z = (float)(l[0] * t[0].z + l[1] * t[1].z + l[2] * t[2].z);
        o->matrix = t[most].matrix; /* (the corners' own, unless they are on different bones) */
        o->s = v->piece_stq[k][0];
        o->t = v->piece_stq[k][1];
        o->q = v->piece_stq[k][2];
        o->rgba = (rgbaq[0] & 0xFFu) | (rgbaq[1] & 0xFFu) << 8 | (rgbaq[2] & 0xFFu) << 16 | (rgbaq[3] & 0xFFu) << 24;
        o->flags = (xyzf[FW] & 0x8000u ? 0u : PORT_GS_MESH_DRAWN) | PORT_GS_MESH_BETWEEN_ONLY | PORT_GS_MESH_PIECE;
    }
    memcpy(packet, qword(v, 840), 16 * (1 + 3 * (size_t)n));
    piece.strip = packet;
    piece.strip_bytes = 16 * (1 + 3 * (size_t)n);
    piece.vertices = corners;
    piece.count = n;
    vu1_piece_mesh_kick(&piece);
}

static void clip_triangles(Vu *v) {
    isw(v, 913, FW, v->vi[15]);           /* 3B1 */
    isw(v, 913, FZ, v->vi[13]);
    v->vi[11] = v->vi[13];
    v->vi[7] = (uint16_t)(v->vi[5] + 0x83);
    v->vi[6] = (uint16_t)(v->vi[5] + 2);
    do {
        fop(v, 31, M_ALL, A_ADD, v->vf[1], v->vf[1]); /* 3B6 */
        v->vi[8] = 0x370;
        fop(v, 7, M_ALL, A_SUB, v->vf[0], v->vf[0]); /* 3B7 */
        v->vi[2] = ilw(v, AT(7, 2), FW);
        fop(v, 6, M_ALL, A_SUB, v->vf[0], v->vf[0]); /* 3B8 */
        v->vi[1] = 0x4000;
        fop(v, 5, M_ALL, A_SUB, v->vf[0], v->vf[0]); /* 3B9 */
        v->vi[1] = v->vi[2] & v->vi[1];
        fop(v, 31, M_ALL, A_ADD, v->vf[31], v->vf[1]); /* 3BA: 3 */
        v->vi[11]--;
        v->vi[9] = 3;                     /* 3BC, the delay slot */
        if (v->vi[1] != 0) {              /* 3BB */
            /* 3BD-3EB: the triangle (the vertex and the two before it) in clip space, with its
               ST and colour, into the pool at 0x3A0, and its edges (0,3) (3,6) (6,0) at 0x370 */
            v->vi[2] = ilw(v, AT(6, -8), FW);
            fop(v, 7, M_YW, A_ADD, v->vf[7], v->vf[31]); /* 3BE */
            lq(v, 2, AT(6, -8));
            fop(v, 6, M_YZW, A_ADD, v->vf[6], v->vf[31]); /* 3BF */
            lq(v, 3, AT(6, -4));
            fop(v, 5, M_ZW, A_ADD, v->vf[5], v->vf[31]); /* 3C0 */
            lq(v, 4, AT(6, 0));
            v->vi[2] &= v->vi[9];
            fop(v, 7, M_Y, A_ADD, v->vf[7], v->vf[31]); /* 3C2 */
            v->vi[2] = (uint16_t)(v->vi[2] + v->vi[2]);
            fop(v, 6, M_Z, A_ADD, v->vf[6], v->vf[31]); /* 3C3 */
            v->vi[2] = (uint16_t)(v->vi[2] + v->vi[2]);
            ftoi(v, 5, M_YZW, 5, 0);      /* 3C4 */
            lq(v, 20, AT(2, 112));
            fop(v, 31, M_W, A_SUB, v->vf[0], v->vf[0]); /* 3C5 */
            lq(v, 21, AT(2, 113));
            ftoi(v, 7, M_YZW, 7, 0);      /* 3C6 */
            lq(v, 22, AT(2, 114));
            ftoi(v, 6, M_YZW, 6, 0);      /* 3C7 */
            lq(v, 23, AT(2, 115));
            fop(v, ACC, M_ALL, A_MUL, v->vf[20], bc(v, 2, FX)); /* 3C8 */
            v->vi[2] = ilw(v, AT(6, -4), FW);
            fmadd(v, ACC, M_ALL, v->vf[21], bc(v, 2, FY)); /* 3C9 */
            lq(v, 16, AT(7, -5));
            fmadd(v, ACC, M_ALL, v->vf[22], bc(v, 2, FZ)); /* 3CA */
            lq(v, 17, AT(7, -2));
            fmadd(v, 10, M_ALL, v->vf[23], bc(v, 0, FW)); /* 3CB */
            lq(v, 18, AT(7, 1));
            v->vi[2] &= v->vi[9];
            itof(v, 16, M_ALL, 16, 0);    /* 3CD */
            v->vi[2] = (uint16_t)(v->vi[2] + v->vi[2]);
            itof(v, 17, M_ALL, 17, 0);    /* 3CE */
            v->vi[2] = (uint16_t)(v->vi[2] + v->vi[2]);
            itof(v, 18, M_ALL, 18, 0);    /* 3CF */
            lq(v, 20, AT(2, 112));
            lq(v, 21, AT(2, 113));
            lq(v, 22, AT(2, 114));
            lq(v, 23, AT(2, 115));
            fop(v, ACC, M_ALL, A_MUL, v->vf[20], bc(v, 3, FX)); /* 3D3 */
            v->vi[2] = ilw(v, AT(6, 0), FW);
            fmadd(v, ACC, M_ALL, v->vf[21], bc(v, 3, FY)); /* 3D4 */
            lq(v, 13, AT(6, -6));
            fmadd(v, ACC, M_ALL, v->vf[22], bc(v, 3, FZ)); /* 3D5 */
            lq(v, 14, AT(6, -2));
            fmadd(v, 11, M_ALL, v->vf[23], bc(v, 0, FW)); /* 3D6 */
            lq(v, 15, AT(6, 2));
            v->vi[2] &= v->vi[9];
            v->vi[2] = (uint16_t)(v->vi[2] + v->vi[2]);
            v->vi[2] = (uint16_t)(v->vi[2] + v->vi[2]);
            lq(v, 20, AT(2, 112));        /* 3DA-3DD */
            lq(v, 21, AT(2, 113));
            lq(v, 22, AT(2, 114));
            lq(v, 23, AT(2, 115));
            fop(v, ACC, M_ALL, A_MUL, v->vf[20], bc(v, 4, FX)); /* 3DE */
            v->vi[4] = 0x3A0;
            fmadd(v, ACC, M_ALL, v->vf[21], bc(v, 4, FY)); /* 3DF */
            v->vi[12] = 3;
            fmadd(v, ACC, M_ALL, v->vf[22], bc(v, 4, FZ)); /* 3E0 */
            sq(v, M_ALL, 5, AT(8, 0));
            fmadd(v, 12, M_ALL, v->vf[23], bc(v, 0, FW)); /* 3E1 */
            sq(v, M_ALL, 6, AT(8, 1));
            sq(v, M_ALL, 7, AT(8, 2));    /* 3E2 */
            sq(v, M_ALL, 10, v->vi[4]++); /* 3E3-3EB */
            sq(v, M_ALL, 13, v->vi[4]++);
            sq(v, M_ALL, 16, v->vi[4]++);
            sq(v, M_ALL, 11, v->vi[4]++);
            sq(v, M_ALL, 14, v->vi[4]++);
            sq(v, M_ALL, 17, v->vi[4]++);
            sq(v, M_ALL, 12, v->vi[4]++);
            sq(v, M_ALL, 15, v->vi[4]++);
            sq(v, M_ALL, 18, v->vi[4]++);
            v->vi[8] = 0x370;             /* 3EC */
            v->vi[9] = 0x380;
            v->vi[3] = 0x10;
            /* 3EF-405: the planes 0x10, 0x20, then 0x01, 0x02, 0x04, 0x08, 0x10 */
            for (;;) {
                v->vi[2] = 0x47E;         /* 3F0 */
                if (v->vi[12] == 0) {     /* 3EF */
                    goto next;
                }
                v->vi[15] = 0x3F4;
                clip_polygon(v);
                v->vi[2] = 0x40;
                v->vi[3] = (uint16_t)(v->vi[3] + v->vi[3]);
                v->vi[2] = v->vi[3] & v->vi[2];
                if (v->vi[2] != 0) {
                    break;
                }
            }
            v->vi[3] = 1;                 /* 3FA */
            for (;;) {
                v->vi[2] = 0x47E;         /* 3FC */
                if (v->vi[12] == 0) {     /* 3FB */
                    goto next;
                }
                v->vi[15] = 0x400;
                clip_polygon(v);
                v->vi[2] = 0x20;
                v->vi[3] = (uint16_t)(v->vi[3] + v->vi[3]);
                v->vi[2] = v->vi[3] & v->vi[2];
                if (v->vi[2] != 0) {
                    break;
                }
            }
            if (v->vi[12] == 0) {         /* 406 */
                goto next;
            }
            /* 408-43E: the polygon to the screen, kicked as a fan after a tag with NLOOP 0 */
            v->vi[14] = v->vi[12];
            lq(v, 24, 8);
            lq(v, 25, 9);
            lq(v, 26, 10);
            lq(v, 27, 11);
            v->vi[10] = 0x348;
            lq(v, 30, AT(5, 1));
            v->vi[2] = 0x7FFF;
            v->vi[2]++;
            isw(v, 840, FX, v->vi[2]);
            sq(v, M_YZW, 30, 840);
            v->vi[1] = v->vi[14];
            v->vi[3] = 2;
            v->vi[12] = 0x349;
            piece_kick(v, v->vi[10]); /* 416 */
            v->piece_count = 0;
            do {
                v->vi[10] = ilw(v, AT(8, 0), FY); /* 417 */
                lq(v, 10, AT(10, 928));
                lq(v, 13, AT(10, 929));
                lq(v, 16, AT(10, 930));
                keep_piece_corner(v);
                lq(v, 11, 190);
                fop(v, ACC, M_ALL, A_MUL, v->vf[24], bc(v, 10, FX)); /* 41C */
                v->vi[8]++;
                fmadd(v, ACC, M_ALL, v->vf[25], bc(v, 10, FY)); /* 41D */
                v->vi[14]--;
                fmadd(v, ACC, M_ALL, v->vf[26], bc(v, 10, FZ)); /* 41E */
                v->vi[2] = (uint16_t)(v->vi[14] + v->vi[14]);
                fmadd(v, 10, M_ALL, v->vf[27], bc(v, 10, FW)); /* 41F */
                v->vi[2] = (uint16_t)(v->vi[2] + v->vi[2]);
                ftoi(v, 16, M_ALL, 16, 0); /* 420 */
                v->vi[2] = (uint16_t)(v->vi[2] + v->vi[2]);
                v->vi[10] = v->vi[2];     /* 421 */
                fop(v, 30, M_Y, A_SUB, v->vf[11], bc(v, 10, FW)); /* 422 */
                div_q(v, v->vf[0][3], v->vf[10][3]);
                fop(v, 30, M_Y, A_MUL, v->vf[30], bc(v, 11, FZ)); /* 423 */
                sq(v, M_ALL, 16, AT(12, 1));
                fop(v, 10, M_XYZ, A_MUL, v->vf[10], v4_splat(v->q)); /* 424 waitq */
                vmax(v, 30, M_Y, v->vf[30], bc(v, 11, FW)); /* 425 */
                fop(v, 13, M_XYZ, A_MUL, v->vf[13], v4_splat(v->q)); /* 426 */
                ftoi(v, 10, M_ALL, 10, 4); /* 427 */
                sq(v, M_ALL, 13, AT(12, 0));
                vmini(v, 30, M_Y, v->vf[30], bc(v, 11, FX)); /* 428 ibeq vi03 */
                ftoi(v, 30, M_ALL, 30, 12); /* 429, the delay slot */
                v->vi[2] = 0;
                if (v->vi[3] != 0) {
                    v->vi[2] = 0x7FFF;    /* 42A: the fan's first two vertices draw nothing */
                    v->vi[2]++;
                    v->vi[3]--;
                }
                sq(v, M_XYZ, 10, AT(12, 2)); /* 42D */
                v->vi[10] = 0x348;
                v->vi[13] = mtir(v, 30, FY);
                v->vi[13] = (uint16_t)(v->vi[13] + v->vi[13]);
                v->vi[2] |= v->vi[13];
                isw(v, AT(7, -1), FW, v->vi[2]);
                isw(v, AT(12, 2), FW, v->vi[2]);
                v->vi[12] = (uint16_t)(v->vi[12] + 3); /* 435, the delay slot */
            } while (v->vi[14] != 0);     /* 434 */
            lq(v, 30, AT(5, 1));          /* 436 */
            v->vi[2] = (uint16_t)(v->vi[1] + 0x7FFF);
            v->vi[2]++;
            isw(v, 840, FX, v->vi[2]);
            sq(v, M_YZW, 30, 840);
            piece_kick(v, v->vi[10]); /* 43E */
            if (v->native && v->clips_behind_camera) {
                piece_mesh_kick(v, (uint16_t)(v->vi[6] - v->vi[5] - 2) / 4u);
            }
        }
    next:
        v->vi[7] = (uint16_t)(v->vi[7] + 3); /* 43F */
        v->vi[6] = (uint16_t)(v->vi[6] + 4); /* 441, the delay slot */
    } while (v->vi[11] != 0);             /* 440 */
    v->vi[15] = ilw(v, 913, FW);          /* 442 */
    v->vi[13] = ilw(v, 913, FZ);
}

/* ---- 0x1D4 on: shared by both programs -------------------------------------------------------- */
static void light_kick_and_clip(Vu *v) {
    point_lights(v);
    colour_and_kick(v);
    if (v->vi[1] != 0) {                  /* 22D */
        clip_triangles(v);
    }
}

/* ---- 0x1AF: after the transform, the colours: lit, or the light map pass's (42.z = 2) ---------- */
static void colour(Vu *v) {
    v->vi[11] = ilw(v, 42, FZ);           /* 1AF */
    v->vi[3] = 2;
    if (v->vi[11] == v->vi[3]) {          /* 1B3 ibeq */
        light_map_colours(v);             /* 0x231 */
        if (v->vi[1] != 0) {              /* 268 */
            clip_triangles(v);
        }
        return;
    }
    light_directions(v);
    light_kick_and_clip(v);
}

/* ---- The two programs ------------------------------------------------------------------------- */
/* 0x0D4-0x0E5 / 0x0FC-0x10D: the transform 40.w asks for (bit 3 or 2: with the clip test, 0x12B; neither: 0x17C) */
static uint16_t transform_for(Vu *v) {
    v->vi[2] = 8;                         /* 0D4 */
    v->vi[8] = ilw(v, 144, FW);
    v->vi[10] = v->vi[8] & v->vi[2];
    v->vi[9] = 3;
    v->vi[4] = 0x12B;                     /* 0D9, the delay slot of 0D8's ibne */
    if (v->vi[10] != 0) {
        return v->vi[4];
    }
    v->vi[2] = 4;                         /* 0DA */
    v->vi[10] = v->vi[8] & v->vi[2];
    v->vi[4] = 0x12B;                     /* 0DE, the delay slot of 0DD's ibne */
    if (v->vi[10] != 0) {
        return v->vi[4];
    }
    v->vi[10] = v->vi[8] & v->vi[9];      /* 0DF */
    v->vi[4] = 0x17C;                     /* 0E2, the delay slot of 0E1's ibeq (0E4 the same) */
    return v->vi[4];
}

/* jalr vi04: the transform, then the colours */
static void transform_and_colour(Vu *v, uint16_t transform_at) {
    if (transform_at == 0x17C) {
        transform_unclipped(v);
        colour(v);
        return;
    }
    transform_clipped(v);
    if (v->vi[8] == 0) {                  /* 178: not all off one side of a plane */
        colour(v);
    }
}

/* 0x0B3-0x0D3: the effects 40.x asks for */
static void effects(Vu *v) {
    itof(v, 10, M_ALL, 31, 4);            /* 0B3 */
    v->vi[8] = mtir(v, 31, FX);
    v->vi[9] = 3;
    ftoi(v, 10, M_ALL, 10, 0);            /* 0B6, the delay slot of 0B5's ibeq vi08 */
    v->vi[10] = v->vi[8] & v->vi[9];
    if (v->vi[8] == 0) {
        return;                           /* 0D4 */
    }
    v->vi[9] = 0x200;                     /* 0B7 */
    v->vi[1] = v->vi[8] & v->vi[9];       /* 0B9, the delay slot of 0B8's ibeq vi10 */
    if (v->vi[10] != 0) {
        v->vi[4] = 0x5B9;                 /* 0BA */
        v->vi[15] = 0x0BE;                /* 0BC jalr */
        v->vi[9] = 0x100;                 /* 0BD, its delay slot */
        texture_ripple(v);
    } else {
        v->vi[9] = 0x100;                 /* 0BD */
    }
    if (v->vi[1] != 0) {                  /* 0BE ibeq vi01 */
        v->vi[1] = v->vi[8] & v->vi[9];   /* 0BF, its delay slot */
        v->vi[4] = 0x5DA;                 /* 0C0 */
        v->vi[15] = 0x0C4;                /* 0C2 jalr */
        v->vi[8] = mtir(v, 10, FX);       /* 0C3, its delay slot */
        screen_mapped(v);
        v->vi[9] = 3;                     /* 0C4 */
        v->vi[10] = v->vi[8] & v->vi[9];  /* 0C6, the delay slot of 0C5's b */
    } else {
        v->vi[1] = v->vi[8] & v->vi[9];   /* 0BF */
        v->vi[8] = mtir(v, 10, FX);       /* 0C7: 40.x >> 4 */
        v->vi[9] = 3;
        v->vi[10] = v->vi[8] & v->vi[9];  /* 0CA, the delay slot of 0C9's ibeq vi01 */
        if (v->vi[1] != 0) {
            v->vi[4] = 0x5FB;             /* 0CB */
            v->vi[15] = 0x0CF;            /* 0CD jalr */
            screen_mapped_wave(v);
        }
    }
    if (v->vi[10] != 0) {                 /* 0CF ibeq vi10 */
        v->vi[4] = 0x63A;                 /* 0D1 */
        v->vi[15] = 0x0D5;                /* 0D3 jalr */
        v->vi[2] = 8;                     /* 0D4, its delay slot (transform_for's first) */
        position_wave(v);
    }
}

/* 0x0EF (42.z set: MSCAL 0x094): the batch drawn again, light-mapped. A one-qword packet first (TOP + 1's
   registers, no loops), the pass's tags (166, 167) in the batch's place, its S T from the normals (0x75D), the
   transform again with 42.z = 2 (no lights), and 42.z back to 0. Ends at 0x113. */
static void light_map_pass(Vu *v) {
    v->vi[10] = 0x348;                    /* 0EF */
    lq(v, 30, AT(5, 1));
    v->vi[2] = 0x7FFF;                    /* 0F1 */
    v->vi[2]++;
    isw(v, 840, FX, v->vi[2]);            /* 0F3 */
    sq(v, M_YZW, 30, 840);
    lq(v, 30, 166);                       /* 0F5-0F8 */
    lq(v, 31, 167);
    sq(v, M_ALL, 30, AT(5, 0));
    sq(v, M_ALL, 31, AT(5, 1));
    vu1_xgkick(v->vi[10]);                /* 0F9 */
    v->vi[15] = 0x0FC;                    /* 0FA jalr vi04 (0x75D) */
    light_map_st(v);
    {
        uint16_t transform_at = transform_for(v); /* 0FC-10C */

        v->vi[10] = 2;                    /* 10D */
        isw(v, 42, FZ, v->vi[10]);
        v->vi[15] = 0x112;                /* 110 jalr */
        transform_and_colour(v, transform_at);
    }
    isw(v, 42, FZ, 0);                    /* 112 */
}

/* MSCAL 0x096 (and 0x094, with 42.z = 1: drawn a second time, light-mapped); ends at 0x0ED, so an MSCNT would go
   on at 0x0EF, or with 42.z set at 0x113 (0x115) */
static uint32_t mesh_clip_program(Vu *v, uint32_t top) {
    uint16_t unpack_mode;

    v->vi[2] = 0x7FFF;                    /* 096 */
    v->vi[4] = (uint16_t)(v->vi[2] + 1);
    v->vi[9] = 3;
    fop(v, 1, M_ALL, A_SUB, v->vf[0], v->vf[0]); /* 099 */
    v->vi[4] = 0x115;
    v->vi[15] = 0x09D;                    /* 09B jalr */
    vu1_mesh_setup(v, top);
    fop(v, 1, M_ALL, A_ADD, v->vf[1], bc(v, 0, FW)); /* 09D: 1.0 */
    v->vi[10] = ilw(v, 42, FX);
    sq(v, M_ALL, 0, AT(5, 130));          /* 09E: no triangle needs clipping yet */
    unpack_mode = v->vi[10];
    v->vi[10]--;                          /* 0A0, the delay slot of 09F's ibne */
    if (unpack_mode == 0) {
        v->vi[4] = 0x26C;                 /* 0A1 */
        v->vi[15] = 0x0A5;                /* 0A3 jalr: the batch already in floats */
        morph_floats(v);
        v->vi[4] = 0x2A6;                 /* 0A6, the delay slot of 0A5's b */
    } else if (unpack_mode == 1) {
        v->vi[4] = 0x2A6;                 /* 0A6 */
        v->vi[15] = 0x0AB;                /* 0A9 jalr 0x2A6: positions ITOF0 */
        unpack(v, 0);
        v->vi[10]--;                      /* 0AC, the delay slot of 0AB's b */
    } else {
        /* (42.x 3 or more would stop VU1 at 0x370: vu1_mesh_accepts turned it down) */
        v->vi[4] = 0x2A6;                 /* 0A6 */
        v->vi[10]--;                      /* 0AC */
        v->vi[4] = 0x30B;
        v->vi[15] = 0x0B2;                /* 0B0 jalr 0x30B: positions ITOF4 */
        unpack(v, 4);
        itof(v, 10, M_ALL, 31, 4);        /* 0B3, the delay slot of 0B2's b to itself */
        v->vi[8] = mtir(v, 31, FX);
    }
    effects(v);
    v->vi[15] = 0x0E8;                    /* 0E6 jalr vi04 */
    transform_and_colour(v, transform_for(v));
    v->vi[10] = ilw(v, 42, FZ);           /* 0E8 */
    v->vi[4] = 0x75D;                     /* 0EB, the delay slot of 0EA's ibne */
    if (v->vi[10] == 0) {
        return 0x0EF;
    }
    light_map_pass(v);
    return 0x115;
}

/* MSCAL 0x372; ends at 0x3AF, so an MSCNT would go on at 0x3B1 */
static void mesh_noclip_program(Vu *v, uint32_t top) {
    v->vi[2] = 0x7FFF;                    /* 372 */
    v->vi[4] = (uint16_t)(v->vi[2] + 1);
    v->vi[9] = 3;
    fop(v, 1, M_ALL, A_SUB, v->vf[0], v->vf[0]); /* 375 */
    v->vi[4] = 0x115;
    v->vi[15] = 0x379;                    /* 377 jalr */
    vu1_mesh_setup(v, top);
    fop(v, 1, M_ALL, A_ADD, v->vf[1], bc(v, 0, FW)); /* 379 */
    v->vi[6] = (uint16_t)(v->vi[5] + 2);
    v->vi[7] = (uint16_t)(v->vi[5] + 0x83);
    v->i = I_512;                         /* 37C */
    v->vi[11] = v->vi[13];
    lq(v, 24, AT(6, 0));                  /* 37E-381 */
    lq(v, 25, AT(6, 1));
    lq(v, 27, AT(6, 3));
    lq(v, 26, AT(6, 2));
    itof(v, 5, M_XYZ, 24, 0);             /* 382 */
    lq(v, 3, 190);
    itof(v, 6, M_ALL, 25, 12);            /* 383 */
    lq(v, 20, 96);
    itof(v, 8, M_ALL, 27, 12);            /* 384 */
    lq(v, 21, 97);
    itof(v, 7, M_ALL, 26, 12);            /* 385 */
    lq(v, 22, 98);
    lq(v, 23, 99);                        /* 386 */
    fop(v, ACC, M_ALL, A_MUL, v->vf[20], bc(v, 5, FX)); /* 387 */
    lq(v, 2, 41);
    fmadd(v, ACC, M_ALL, v->vf[21], bc(v, 5, FY)); /* 388 */
    lq(v, 12, 148);
    fmadd(v, ACC, M_ALL, v->vf[22], bc(v, 5, FZ)); /* 389 */
    lq(v, 13, 149);
    fmadd(v, 28, M_ALL, v->vf[23], bc(v, 0, FW)); /* 38A */
    lq(v, 14, 150);
    lq(v, 15, 160);                       /* 38B-38E */
    lq(v, 16, 48);
    lq(v, 17, 49);
    lq(v, 18, 50);
    fop(v, 15, M_ALL, A_ADD, v->vf[15], bc(v, 2, FZ)); /* 38F */
    lq(v, 19, 51);
    /* 390-3AA, pipelined: the next vertex is transformed as this one is lit and stored */
    do {
        fop(v, 30, M_Y, A_SUB, v->vf[3], bc(v, 28, FW)); /* 390 */
        sq(v, M_XYZ, 5, AT(6, 0));        /* the floats back, for the clipper */
        fop(v, ACC, M_ALL, A_MUL, v->vf[12], bc(v, 6, FX)); /* 391 */
        sq(v, M_ALL, 6, AT(6, 1));
        fmadd(v, ACC, M_ALL, v->vf[13], bc(v, 6, FY)); /* 392 */
        sq(v, M_ALL, 8, AT(6, 3));
        fmadd(v, ACC, M_ALL, v->vf[14], bc(v, 6, FZ)); /* 393 */
        div_q(v, v->vf[0][3], v->vf[28][3]);
        fop(v, 30, M_Y, A_MUL, v->vf[30], bc(v, 3, FZ)); /* 394 */
        v->vi[2] = mtir(v, 24, FW);
        fop(v, 7, M_ALL, A_MUL, v->vf[7], v4_splat(v->i)); /* 395 */
        lq(v, 24, AT(6, 4));
        fmadd(v, 29, M_ALL, v->vf[15], bc(v, 0, FW)); /* 396 */
        lq(v, 25, AT(6, 5));
        lq(v, 27, AT(6, 7));              /* 397 */
        vmax(v, 30, M_Y, v->vf[30], bc(v, 3, FW)); /* 398 */
        lq(v, 26, AT(6, 6));
        itof(v, 5, M_XYZ, 24, 0);         /* 399 */
        sq(v, M_ALL, 7, AT(6, 2));
        vmax(v, 29, M_ALL, v->vf[29], bc(v, 0, FX)); /* 39A */
        v->vi[11]--;
        fop(v, 28, M_XYZ, A_MUL, v->vf[28], v4_splat(v->q)); /* 39B */
        v->vi[7] = (uint16_t)(v->vi[7] + 3);
        vmini(v, 30, M_Y, v->vf[30], bc(v, 3, FX)); /* 39C */
        v->vi[6] = (uint16_t)(v->vi[6] + 4);
        fop(v, 7, M_XYZ, A_MUL, v->vf[7], v4_splat(v->q)); /* 39D */
        v->vi[4] = 0x7FFF;
        fop(v, ACC, M_ALL, A_MUL, v->vf[16], bc(v, 29, FX)); /* 39E */
        v->vi[4]++;
        fmadd(v, ACC, M_ALL, v->vf[17], bc(v, 29, FY)); /* 39F */
        v->vi[2] &= v->vi[4];
        ftoi(v, 30, M_ALL, 30, 12);       /* 3A0 */
        fmadd(v, ACC, M_ALL, v->vf[18], bc(v, 29, FZ)); /* 3A1 */
        sq(v, M_ALL, 7, AT(7, -3));
        ftoi(v, 28, M_XYZ, 28, 4);        /* 3A2 */
        fmadd(v, 29, M_ALL, v->vf[19], bc(v, 29, FW)); /* 3A3 */
        fop(v, ACC, M_ALL, A_MUL, v->vf[20], bc(v, 5, FX)); /* 3A4 */
        v->vi[1] = mtir(v, 30, FY);
        fmadd(v, ACC, M_ALL, v->vf[21], bc(v, 5, FY)); /* 3A5 */
        v->vi[1] = (uint16_t)(v->vi[1] + v->vi[1]);
        fmadd(v, ACC, M_ALL, v->vf[22], bc(v, 5, FZ)); /* 3A6 */
        sq(v, M_XYZ, 28, AT(7, -1));
        fmadd(v, 28, M_ALL, v->vf[23], bc(v, 0, FW)); /* 3A7 */
        v->vi[1] = v->vi[2] | v->vi[1];
        itof(v, 6, M_ALL, 25, 12);        /* 3A8 */
        sq(v, M_ALL, 29, AT(7, -2));
        itof(v, 8, M_ALL, 27, 12);        /* 3A9 ibgtz */
        itof(v, 7, M_ALL, 26, 12);        /* 3AA, the delay slot */
        isw(v, AT(7, -1), FW, v->vi[1]);
    } while ((int16_t)v->vi[11] > 0);
    v->vi[4] = 0x1D4;                     /* 3AB */
    v->vi[15] = 0x3AF;                    /* 3AD jalr 0x1D4 */
    light_kick_and_clip(v);
}

/* ---- Which runs, and running them ----------------------------------------------------------- */
/* the batch at top is one the game makes: its vertices and output between the fixed block and the
   clipper's memory, so that nothing the program writes before it reads the mode words changes them */
static int batch_known(const uint8_t *data, uint32_t top) {
    uint32_t n;

    if (top < TOP_MIN || top >= DATA_QWORDS) {
        return 0;
    }
    memcpy(&n, data + (size_t)top * 16, 4);
    n &= 0x7FFF;
    return n >= N_MIN && n <= N_MAX && top + 0x88 + 3 * n <= CLIPPER_MEM && top + 10 + 4 * n <= CLIPPER_MEM;
}

static uint16_t word16(const uint8_t *data, uint32_t qw, int field) {
    uint32_t w;

    memcpy(&w, data + (size_t)qw * 16 + (size_t)field * 4, 4);
    return (uint16_t)w;
}

/* 0x096's mode words: 42.x 1 or 2 (0x2A6 or 0x30B), 42.z 0 (no 0x0EF, 0x231), 40.x 0 to 3 (0 no 0x0B7;
   1 to 3 the ripple 0x5B9 alone: the water), 40.z 0 (no 0x2C0, 0x325), 40.w with bit 2 or 3 (0x12B, not 0x17C) */
static int clip_mode_known(const uint8_t *data) {
    uint16_t unpack_mode = word16(data, 42, FX);
    uint32_t effects;

    memcpy(&effects, data + 40 * 16, 4); /* (all 32 bits: 0x0B3's ITOF4 and FTOI0 read them for 0x63A) */
    return (unpack_mode == 1 || unpack_mode == 2) && word16(data, 42, FZ) == 0 && effects <= 3 &&
           word16(data, 40, FZ) == 0 && (word16(data, 40, FW) & 0xC) != 0;
}

/* With --native-draw, the batches drawn as meshes: those of a renderer that takes them, in the modes the game was
   seen to use there (0x372; 0x096 with no effects but the ripple, no morphs, the clip test; 0x094 the same, both its
   passes: the grass). The rest kick their strips as packets, as when interpreted. */
static int mode_drawn_native(uint32_t pc, const uint8_t *data, uint32_t top) {
    return port_options.vu1 == PORT_VU1_C && port_gs_takes_meshes() && batch_known(data, top) &&
           (pc == ENTRY_NOCLIP || ((pc == ENTRY_CLIP || pc == ENTRY_LIGHT_MAP) && clip_mode_known(data)));
}

int vu1_mesh_accepts(uint32_t pc, const uint8_t *data, uint32_t top) {
    switch (pc) {
    case ENTRY_SETUP:
        return 1;
    case ENTRY_LIGHT_MAP:
    case ENTRY_CLIP:
        return batch_known(data, top) && word16(data, 42, FX) < 3; /* (3 or more: VU1 stops at 0x370) */
    default:
        return batch_known(data, top);
    }
}

uint32_t vu1_mesh_run(Vu *v, uint32_t pc, uint32_t top) {
    v->native = mode_drawn_native(pc, v->data, top);
    v->clip_test = pc != ENTRY_NOCLIP;
    switch (pc) {
    case ENTRY_SETUP:
        setup_program(v);
        return 0x035;
    case ENTRY_LIGHT_MAP:
        v->vi[1] = 1;                     /* 094 */
        isw(v, 42, FZ, v->vi[1]);
        return mesh_clip_program(v, top);
    case ENTRY_CLIP:
        return mesh_clip_program(v, top);
    default:
        mesh_noclip_program(v, top);
        return 0x3B1;
    }
}
