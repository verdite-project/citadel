/* VU1's mesh programs in C: what the interpreter (vu1.c) would compute, to the bit, without it.

   Shadow Tower Abyss uploads one microprogram (decomp/src/game/gfx/vu1_program.s; tools/vu1_disasm.py
   prints it). Two of its entry points draw nearly every triangle, and took 98% of VU1's time when
   interpreted (7 ms of a picture's 8 in the first area):
   - MSCAL 0x096 (vu1_mesh_clip_entry): a batch of a triangle strip, unpacked from integers, with a
     clip test that marks the triangles near or past the screen's edge;
   - MSCAL 0x372 (vu1_mesh_noclip_entry): a batch already in floats, without the test.
   Both then light the vertices, kick the strip, and, when the batch says some triangle needs it,
   clip those triangles against the six planes and kick each one again as a fan.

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

   What it leaves to the interpreter (returns 0 before touching anything): another start address,
   anything in flight, and batches or modes the game was not seen to use (n outside 3-31; TOP not
   between the fixed block and the clipper's memory; for 0x096 a mode word asking for the paths at
   0x0B7, 0x17C, 0x231, 0x26C or 0x0EF). The checks read memory the program reads later; with TOP so
   placed nothing the program writes first can change it.

   With --native-draw and a renderer that takes meshes (port_gs_takes_meshes), the strip's kick hands
   the renderer the batch as a mesh instead (PortGsMesh: the vertices in object space, their colours as
   lit here, the matrices), and the clipper's kicks go to it too, for the game's frame alone, and to the
   renderers that take packets (vu1_drawn_piece_kick): its pictures between draw the clipped triangles whole,
   moved with the mesh. Everything else runs as before, so VU1's memory and registers are the same.

   Only the DMA controller's thread calls in here, through vu1.c's run. */
#include <stdint.h>
#include <string.h>

#include "port/gs_backend.h"
#include "port/platform.h"
#include "vu1_internal.h"

#define ALWAYS_INLINE inline __attribute__((always_inline))

/* FNV-1a 64 of micro memory's pairs 0x000-0x4E1 as Gfx_UploadVu1Program uploads them */
#define MESH_PAIRS 0x4E2
#define MESH_HASH 0xA28980221E81C221ull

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

/* field masks (x = 8 .. w = 1) and fields */
enum { M_W = 1, M_Z = 2, M_ZW = 3, M_Y = 4, M_YW = 5, M_YZW = 7, M_X = 8, M_XZW = 11, M_XY = 12, M_XYW = 13,
       M_XYZ = 14, M_ALL = 15 };
enum { FX, FY, FZ, FW };
#define ACC REG_ACC

/* The registers as the program sees them, and what it has done to the flags. */
typedef struct {
    V4 vf[33]; /* vf00..vf31, ACC */
    uint16_t vi[16];
    uint32_t q, p, i, clip;
    uint32_t q_status, q_status_seen; /* the last divide's I and D, and every divide's */
    int divided;
    /* the FMAC flags: the last one's Z U O and result (its MAC flag), and all of theirs */
    unsigned last_zuo, zuo_seen;
    V4 last_value, last_lanes, signs_seen;
    int fmac_seen;
    uint8_t *data;
    int native;    /* the strip goes to the renderer as a mesh (vu1_mesh_kick), the clipper's pieces aside */
    int clip_test; /* MSCAL 0x096 (with the clip test), not 0x372 */
    uint32_t clip_marked; /* the vertices whose triangle the transform left to the clipper (bit a vertex) */
    uint32_t fog_carried; /* the vertices whose fog carried into XYZF2's ADC (bit a vertex): not drawn */
    int pieces_everywhere; /* the batch's clipper pieces drawn in every picture, not its clipped triangles (mesh_kick) */
} Vu;

/* ---- Instructions ------------------------------------------------------------------------------ */
static ALWAYS_INLINE uint32_t *qword(Vu *v, uint32_t address) {
    return (uint32_t *)(v->data + (size_t)(address & (DATA_QWORDS - 1)) * 16);
}

static ALWAYS_INLINE V4 bc(Vu *v, int reg, int field) {
    return v4_splat(v->vf[reg][field]);
}

static ALWAYS_INLINE void put(Vu *v, int dest, int mask, V4 value) {
    V4 lanes = field_lanes[mask];

    v->vf[dest] = (v->vf[dest] & ~lanes) | (value & lanes);
}

/* an FMAC result: written, and its flags kept */
static ALWAYS_INLINE void put_fmac(Vu *v, int dest, int mask, V4 value, unsigned zuo) {
    V4 lanes = field_lanes[mask];

    v->last_zuo = zuo;
    v->last_value = value;
    v->last_lanes = lanes;
    v->zuo_seen |= zuo;
    v->signs_seen |= value & lanes;
    v->fmac_seen = 1;
    put(v, dest, mask, value);
}

/* ADD, SUB, MUL (and their ACC, broadcast, Q and I forms): dest = a op b */
static ALWAYS_INLINE void fop(Vu *v, int dest, int mask, int op, V4 a, V4 b) {
    unsigned zuo = 0;
    V4 r = v4_op(op, a, b, field_lanes[mask], &zuo);

    put_fmac(v, dest, mask, r, zuo);
}

/* MADD: dest = ACC + a * b, the product rounded first (its flags not kept) */
static ALWAYS_INLINE void fmadd(Vu *v, int dest, int mask, V4 a, V4 b) {
    unsigned zuo = 0;
    V4 product = v4_op(A_MUL, a, b, field_lanes[mask], NULL);
    V4 r = v4_op(A_ADD, v->vf[ACC], product, field_lanes[mask], &zuo);

    put_fmac(v, dest, mask, r, zuo);
}

/* dest = M * vec, as MULAx ACC, m0; MADDAy ACC, m1; MADDAz ACC, m2; MADDw dest, m3, w_source */
static ALWAYS_INLINE void transform(Vu *v, int dest, const int m[4], int vec, V4 w_source) {
    fop(v, ACC, M_ALL, A_MUL, v->vf[m[0]], bc(v, vec, FX));
    fmadd(v, ACC, M_ALL, v->vf[m[1]], bc(v, vec, FY));
    fmadd(v, ACC, M_ALL, v->vf[m[2]], bc(v, vec, FZ));
    fmadd(v, dest, M_ALL, v->vf[m[3]], w_source);
}

static ALWAYS_INLINE void vmax(Vu *v, int dest, int mask, V4 a, V4 b) {
    put(v, dest, mask, v4_max(a, b));
}

static ALWAYS_INLINE void vmini(Vu *v, int dest, int mask, V4 a, V4 b) {
    put(v, dest, mask, v4_mini(a, b));
}

static ALWAYS_INLINE void itof(Vu *v, int dest, int mask, int src, int shift) {
    put(v, dest, mask, v4_itof(v->vf[src], shift));
}

static ALWAYS_INLINE void ftoi(Vu *v, int dest, int mask, int src, int shift) {
    put(v, dest, mask, v4_ftoi(v->vf[src], shift));
}

static ALWAYS_INLINE void vabs(Vu *v, int reg) {
    v->vf[reg] &= 0x7FFFFFFFu;
}

/* MR32: the fields turned one to the left (y to x, ..., x to w) */
static ALWAYS_INLINE void mr32(Vu *v, int dest, int src) {
    V4 s = v->vf[src];

    v->vf[dest] = (V4){s[1], s[2], s[3], s[0]};
}

/* CLIPw.xyz reg, reg.w: the judgement of x, y and z against |w| (+x -x +y -y +z -z in bits 0-5)
   pushed onto the clip flag */
static ALWAYS_INLINE void clipw(Vu *v, int reg) {
    V4 a = v->vf[reg];
    uint32_t w = a[3] & 0x7FFFFFFFu, judge = 0;
    int f;

    if ((w & 0x7F800000u) == 0) {
        w = 0x007FFFFFu; /* a denormal w is the largest denormal */
    }
    for (f = 0; f < 3; f++) {
        if ((a[f] & 0x7FFFFFFFu) > w) {
            judge |= (a[f] & SIGN ? 2u : 1u) << (f * 2);
        }
    }
    v->clip = ((v->clip << 6) | judge) & 0xFFFFFFu;
}

static void note_divide(Vu *v, uint32_t q, uint32_t status) {
    v->q = q;
    v->q_status = status;
    v->q_status_seen |= status;
    v->divided = 1;
}

/* DIV Q, s, t */
static ALWAYS_INLINE void div_q(Vu *v, uint32_t s, uint32_t t) {
    note_divide(v, vf_div(s, t), !vf_is_zero(t) ? 0 : vf_is_zero(s) ? 0x10u : 0x20u);
}

/* RSQRT Q, s, t */
static void rsqrt_q(Vu *v, uint32_t s, uint32_t t) {
    if (vf_is_zero(t)) {
        note_divide(v, (s & SIGN) | VU_MAX, vf_is_zero(s) ? 0x10u : 0x20u);
    } else {
        note_divide(v, vf_div(s, vf_sqrt(t)), t & SIGN ? 0x10u : 0);
    }
}

/* ESADD P, reg: x*x + y*y + z*z */
static ALWAYS_INLINE void esadd(Vu *v, int reg) {
    V4 a = v->vf[reg];

    v->p = vf_add(vf_add(vf_mul(a[0], a[0]), vf_mul(a[1], a[1])), vf_mul(a[2], a[2]));
}

static ALWAYS_INLINE void lq(Vu *v, int dest, uint32_t address) {
    v->vf[dest] = v4_load(qword(v, address));
}

static ALWAYS_INLINE void sq(Vu *v, int mask, int src, uint32_t address) {
    uint32_t *q = qword(v, address);
    V4 lanes = field_lanes[mask];

    v4_store(q, (v4_load(q) & ~lanes) | (v->vf[src] & lanes));
}

static ALWAYS_INLINE uint16_t ilw(Vu *v, uint32_t address, int field) {
    return (uint16_t)qword(v, address)[field];
}

static ALWAYS_INLINE void isw(Vu *v, uint32_t address, int field, uint16_t value) {
    qword(v, address)[field] = value;
}

static ALWAYS_INLINE uint16_t mtir(Vu *v, int reg, int field) {
    return (uint16_t)v->vf[reg][field];
}

/* vi + offset, as a load or store's address (data memory wraps) */
#define AT(reg_, offset_) ((uint32_t)(v->vi[reg_] + (offset_)))

/* ---- 0x115: set-up, shared by both programs --------------------------------------------------- */
static void setup(Vu *v, uint32_t top) {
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
    v->vi[10] = ilw(v, 144, FZ);          /* 2BA: 0 (vu1_mesh_run checked), so jr */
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

/* ---- 0x12B: transform with the clip test ------------------------------------------------------ */
static void transform_clipped(Vu *v) {
    static const int view[4] = {20, 21, 22, 23}, clip_m[4] = {8, 9, 10, 11}, own[4] = {4, 5, 6, 7};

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

/* ---- 0x1B5: the light directions (from 0x1AF, with 42.z = 0) ---------------------------------- */
static void light_directions(Vu *v) {
    v->vi[11] = ilw(v, 42, FZ);           /* 1AF */
    v->vi[3] = 2;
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

/* A piece of the clipper's: down PATH1, or with native draws to the renderer (and to the reference and recordings),
   for the game's frame alone or for every picture (mesh_kick) */
static void piece_kick(Vu *v, uint32_t address) {
    if (!v->native) {
        vu1_xgkick(address);
    } else if (v->pieces_everywhere) {
        vu1_drawn_piece_kick(address);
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
       and tinted, area 63 black in the pictures between), and the pieces are drawn in every picture, standing. */
    v->pieces_everywhere = clips_behind(&mesh);
    for (uint32_t i = 0; i < mesh.count; i++) {
        if (!(vertices[i].flags & PORT_GS_MESH_CLIPPED)) {
            continue;
        }
        if (v->pieces_everywhere) {
            vertices[i].flags &= ~(uint32_t)PORT_GS_MESH_DRAWN;
        } else {
            vertices[i].flags |= PORT_GS_MESH_BETWEEN_ONLY;
        }
    }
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
    vabs(v, 24);                          /* 46D-46F */
    vabs(v, 25);
    vabs(v, 6);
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
            do {
                v->vi[10] = ilw(v, AT(8, 0), FY); /* 417 */
                lq(v, 10, AT(10, 928));
                lq(v, 13, AT(10, 929));
                lq(v, 16, AT(10, 930));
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

/* ---- The two programs ------------------------------------------------------------------------- */
/* MSCAL 0x096; ends at 0x0ED, so an MSCNT would go on at 0x0EF */
static void mesh_clip_program(Vu *v, uint32_t top) {
    uint16_t mode;

    v->vi[2] = 0x7FFF;                    /* 096 */
    v->vi[4] = (uint16_t)(v->vi[2] + 1);
    v->vi[9] = 3;
    fop(v, 1, M_ALL, A_SUB, v->vf[0], v->vf[0]); /* 099 */
    v->vi[4] = 0x115;
    v->vi[15] = 0x09D;                    /* 09B jalr */
    setup(v, top);
    fop(v, 1, M_ALL, A_ADD, v->vf[1], bc(v, 0, FW)); /* 09D: 1.0 */
    v->vi[10] = ilw(v, 42, FX);
    sq(v, M_ALL, 0, AT(5, 130));          /* 09E: no triangle needs clipping yet */
    mode = v->vi[10];
    v->vi[10]--;                          /* 0A0 */
    v->vi[4] = 0x2A6;                     /* 0A6 */
    if (mode == 1) {
        v->vi[15] = 0x0AB;                /* 0A9 jalr 0x2A6: positions ITOF0 */
        unpack(v, 0);
        v->vi[10]--;                      /* 0AC, the delay slot of 0AB's b */
    } else {
        v->vi[10]--;                      /* 0AC */
        v->vi[4] = 0x30B;
        v->vi[15] = 0x0B2;                /* 0B0 jalr 0x30B: positions ITOF4 */
        unpack(v, 4);
        itof(v, 10, M_ALL, 31, 4);        /* 0B3, the delay slot of 0B2's b to itself */
        v->vi[8] = mtir(v, 31, FX);
    }
    itof(v, 10, M_ALL, 31, 4);            /* 0B3 */
    v->vi[8] = mtir(v, 31, FX);           /* 0, or 1 to 3 (vu1_mesh_run checked) */
    v->vi[9] = 3;
    ftoi(v, 10, M_ALL, 10, 0);            /* 0B6, the delay slot of 0B5's ibeq vi08 */
    v->vi[10] = v->vi[8] & v->vi[9];
    if (v->vi[8] != 0) {
        /* 40.x 1 to 3: 0x5B9 alone (bits 8 and 9 clear: not 0x5DA or 0x5FB; 40.x >> 4 is 0: not 0x63A) */
        v->vi[9] = 0x200;                 /* 0B7 */
        v->vi[1] = v->vi[8] & v->vi[9];   /* 0B9, the delay slot of 0B8's ibeq vi10 (not taken) */
        v->vi[4] = 0x5B9;                 /* 0BA */
        v->vi[15] = 0x0BE;                /* 0BC jalr */
        v->vi[9] = 0x100;                 /* 0BD, its delay slot */
        texture_ripple(v);
        v->vi[1] = v->vi[8] & v->vi[9];   /* 0BF, the delay slot of 0BE's ibeq vi01 (taken) */
        v->vi[8] = mtir(v, 10, FX);       /* 0C7: 0 */
        v->vi[9] = 3;
        v->vi[10] = v->vi[8] & v->vi[9];  /* 0CA, the delay slot of 0C9's ibeq vi01 (taken); 0CF's ibeq taken */
    }
    v->vi[2] = 8;                         /* 0D4 */
    v->vi[8] = ilw(v, 144, FW);
    v->vi[10] = v->vi[8] & v->vi[2];
    v->vi[9] = 3;
    v->vi[4] = 0x12B;                     /* 0D9 */
    if (v->vi[10] == 0) {
        v->vi[2] = 4;                     /* 0DA */
        v->vi[10] = v->vi[8] & v->vi[2];
        v->vi[4] = 0x12B;                 /* 0DE (bit 2 set: vu1_mesh_run checked) */
    }
    v->vi[15] = 0x0E8;                    /* 0E6 jalr 0x12B */
    transform_clipped(v);
    if (v->vi[8] == 0) {                  /* 178: not all off one side of a plane */
        light_directions(v);
        light_kick_and_clip(v);
    }
    v->vi[10] = ilw(v, 42, FZ);           /* 0E8: 0 (checked) */
    v->vi[4] = 0x75D;                     /* 0EB */
}

/* MSCAL 0x372; ends at 0x3AF, so an MSCNT would go on at 0x3B1 */
static void mesh_noclip_program(Vu *v, uint32_t top) {
    v->vi[2] = 0x7FFF;                    /* 372 */
    v->vi[4] = (uint16_t)(v->vi[2] + 1);
    v->vi[9] = 3;
    fop(v, 1, M_ALL, A_SUB, v->vf[0], v->vf[0]); /* 375 */
    v->vi[4] = 0x115;
    v->vi[15] = 0x379;                    /* 377 jalr */
    setup(v, top);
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

/* ---- Recognising the program, running it ------------------------------------------------------ */
static uint64_t micro_hash(const uint8_t *micro, unsigned pairs) {
    uint64_t hash = 0xCBF29CE484222325ull;
    unsigned n;

    for (n = 0; n < pairs * 8; n++) {
        hash = (hash ^ micro[n]) * 0x100000001B3ull;
    }
    return hash;
}

int vu1_mesh_recognise(const uint8_t *micro) {
    return micro_hash(micro, MESH_PAIRS) == MESH_HASH;
}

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

    return (unpack_mode == 1 || unpack_mode == 2) && word16(data, 42, FZ) == 0 &&
           word16(data, 40, FX) <= 3 && word16(data, 40, FZ) == 0 && (word16(data, 40, FW) & 0xC) != 0;
}

int vu1_mesh_run(Vu1State *vu, uint8_t *data, uint32_t pc, uint32_t top) {
    Vu v;
    int n;

    if ((pc != ENTRY_CLIP && pc != ENTRY_NOCLIP) || vu->q_pending || vu->p_pending || vu->flag_count ||
        !batch_known(data, top) || (pc == ENTRY_CLIP && !clip_mode_known(data))) {
        return 0;
    }
    memset(&v, 0, sizeof(v));
    for (n = 0; n < 33; n++) {
        v.vf[n] = v4_load(vu->vf[n]);
    }
    memcpy(v.vi, vu->vi, sizeof(v.vi));
    v.q = vu->q;
    v.p = vu->p;
    v.i = vu->i;
    v.clip = vu->clip;
    v.data = data;
    v.native = port_options.vu1 == PORT_VU1_C && port_gs_takes_meshes();
    v.clip_test = pc == ENTRY_CLIP;

    if (pc == ENTRY_CLIP) {
        mesh_clip_program(&v, top);
        vu->pc = 0x0EF;
    } else {
        mesh_noclip_program(&v, top);
        vu->pc = 0x3B1;
    }

    for (n = 1; n < 33; n++) {
        v4_store(vu->vf[n], v.vf[n]);
    }
    v.vi[0] = 0;
    memcpy(vu->vi, v.vi, sizeof(v.vi));
    vu->q = vu->q_next = v.q;
    vu->p = vu->p_next = v.p;
    vu->i = v.i;
    vu->clip = vu->clip_visible = v.clip;
    /* the status flag as the queued writes leave it once landed (vu1.c's settle): the last divide's
       I and D and the last FMAC result's Z S U O, with the sticky bits of all of them */
    if (v.divided) {
        vu->q_status_next = v.q_status;
        vu->status = (vu->status & ~0x30u) | v.q_status | (v.q_status_seen << 6);
    }
    if (v.fmac_seen) {
        V4 sign = (v.last_value >> 31) & (v.last_lanes & 1u);
        unsigned mac = v.last_zuo | (sign[0] << 7) | (sign[1] << 6) | (sign[2] << 5) | (sign[3] << 4);
        unsigned seen = mac_zsuo(v.zuo_seen) | (v4_any(v.signs_seen & SIGN) ? 2u : 0);

        vu->mac = mac;
        vu->mac_queued = (int32_t)mac;
        vu->status = (vu->status & ~0xFu) | mac_zsuo(mac) | (seen << 6);
    }
    vu->cycle += 4096; /* past anything due; nothing is in flight */
    vu->next_due = UINT64_MAX;
    return 1;
}
