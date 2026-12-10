/* VU1's instructions as C on a copy of its registers: what the game's programs in C (vu1_mesh.c, vu1_billboard.c,
   vu1_screen_model.c, vu1_prim.c) are written in, each instruction as the interpreter (vu1.c) does it, to the bit.
   Private to them and vu1_programs.c, which runs them; include after vu1_internal.h, from a file compiled with
   -frounding-math.

   A program in C is the microcode in its own order, an instruction pair a line or two, with the pair's address in
   a comment. On VU1 an instruction that reads a VF or VI result not yet written waits for it, so program order
   gives every register's value. What does not wait (Q, P, the flags, a branch's early read of a VI register) is
   worked out from the interpreter's timing (vu1.c's top) where it is read, and said there.

   The flags are kept as the interpreter leaves them once its queued writes have landed: the last FMAC
   instruction's MAC flag, the sticky bits of them all, the last divide's I and D. */
#ifndef PORT_VU1_INSN_H
#define PORT_VU1_INSN_H

#include <stdint.h>
#include <string.h>

#include "vu1_internal.h"

#define ALWAYS_INLINE inline __attribute__((always_inline))

/* field masks (x = 8 .. w = 1) and fields */
enum { M_W = 1, M_Z = 2, M_ZW = 3, M_Y = 4, M_YW = 5, M_YZ = 6, M_YZW = 7, M_X = 8, M_XW = 9, M_XZ = 10, M_XZW = 11,
       M_XY = 12, M_XYW = 13, M_XYZ = 14, M_ALL = 15 };
enum { FX, FY, FZ, FW };
#define ACC REG_ACC

/* The most corners of a polygon the clipper keeps (a triangle cut by its six planes has at most nine) */
#define VU_PIECE_MOST 16

/* The registers as the program sees them, and what it has done to the flags. */
typedef struct {
    V4 vf[33]; /* vf00..vf31, ACC */
    uint16_t vi[16];
    uint32_t q, p, i, r, clip;
    uint32_t q_status, q_status_seen; /* the last divide's I and D, and every divide's */
    int divided;
    /* the FMAC flags: the last one's Z U O and result (its MAC flag), and all of theirs */
    unsigned last_zuo, zuo_seen;
    V4 last_value, last_lanes, signs_seen;
    int fmac_seen;
    uint8_t *data;
    /* --native-draw, vu1_mesh.c's */
    int native;    /* the strip goes to the renderer as a mesh (vu1_mesh_kick), the clipper's pieces aside */
    int clip_test; /* MSCAL 0x096 (with the clip test), not 0x372 */
    uint32_t clip_marked; /* the vertices whose triangle the transform left to the clipper (bit a vertex) */
    uint32_t fog_carried; /* the vertices whose fog carried into XYZF2's ADC (bit a vertex): not drawn */
    int clips_behind_camera; /* a clipped triangle of the batch reaches behind the camera: its clipper's pieces drawn
                                in every picture, moved in the pictures between (mesh_kick) */
    /* the clipper's polygon being kicked, each corner as it is before the divide: its clip place, S T Q */
    uint32_t piece_count;
    float piece_clip[VU_PIECE_MOST][4];
    float piece_stq[VU_PIECE_MOST][3];
} Vu;

/* ---- Registers and memory ---------------------------------------------------------------------- */
static ALWAYS_INLINE uint32_t *qword(Vu *v, uint32_t address) {
    return (uint32_t *)(v->data + (size_t)(address & (DATA_QWORDS - 1)) * 16);
}

/* vi + offset, as a load or store's address (data memory wraps) */
#define AT(reg_, offset_) ((uint32_t)(v->vi[reg_] + (offset_)))

static ALWAYS_INLINE V4 bc(Vu *v, int reg, int field) {
    return v4_splat(v->vf[reg][field]);
}

static ALWAYS_INLINE void put(Vu *v, int dest, int mask, V4 value) {
    V4 lanes = field_lanes[mask];

    v->vf[dest] = (v->vf[dest] & ~lanes) | (value & lanes);
}

static ALWAYS_INLINE void lq(Vu *v, int dest, uint32_t address) {
    v->vf[dest] = v4_load(qword(v, address));
}

/* LQ of some fields */
static ALWAYS_INLINE void lq_fields(Vu *v, int dest, int mask, uint32_t address) {
    put(v, dest, mask, v4_load(qword(v, address)));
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

/* MFIR: the VI register sign-extended into the fields */
static ALWAYS_INLINE void mfir(Vu *v, int dest, int mask, uint16_t value) {
    put(v, dest, mask, v4_splat((uint32_t)(int32_t)(int16_t)value));
}

static ALWAYS_INLINE void move(Vu *v, int dest, int mask, int src) {
    put(v, dest, mask, v->vf[src]);
}

/* MR32: the fields turned one to the left (y to x, ..., x to w) */
static ALWAYS_INLINE void mr32(Vu *v, int dest, int src) {
    V4 s = v->vf[src];

    v->vf[dest] = (V4){s[1], s[2], s[3], s[0]};
}

/* ---- FMAC ---------------------------------------------------------------------------------------- */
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

/* the MAC flag the last FMAC instruction set: Z U O, and S from its result (x << 3 ... w) */
static ALWAYS_INLINE unsigned mac_flag(const Vu *v) {
    V4 sign = (v->last_value >> 31) & (v->last_lanes & 1u);

    return v->last_zuo | (sign[0] << 7) | (sign[1] << 6) | (sign[2] << 5) | (sign[3] << 4);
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

/* MSUB: dest = ACC - a * b */
static ALWAYS_INLINE void fmsub(Vu *v, int dest, int mask, V4 a, V4 b) {
    unsigned zuo = 0;
    V4 product = v4_op(A_MUL, a, b, field_lanes[mask], NULL);
    V4 r = v4_op(A_SUB, v->vf[ACC], product, field_lanes[mask], &zuo);

    put_fmac(v, dest, mask, r, zuo);
}

/* dest = M * vec, as MULAx ACC, m0; MADDAy ACC, m1; MADDAz ACC, m2; MADDw dest, m3, w_source */
static ALWAYS_INLINE void transform(Vu *v, int dest, const int m[4], int vec, V4 w_source) {
    fop(v, ACC, M_ALL, A_MUL, v->vf[m[0]], bc(v, vec, FX));
    fmadd(v, ACC, M_ALL, v->vf[m[1]], bc(v, vec, FY));
    fmadd(v, ACC, M_ALL, v->vf[m[2]], bc(v, vec, FZ));
    fmadd(v, dest, M_ALL, v->vf[m[3]], w_source);
}

/* OPMULA ACC.xyz, a, b: the cross product's first half (a.yzx * b.zxy) */
static ALWAYS_INLINE void opmula(Vu *v, int a, int b) {
    V4 s = v->vf[a], t = v->vf[b];

    fop(v, ACC, M_XYZ, A_MUL, (V4){s[1], s[2], s[0], 0}, (V4){t[2], t[0], t[1], 0});
}

/* OPMSUB dest.xyz, a, b: ACC - a.yzx * b.zxy, the cross product of the OPMULA's b and a */
static ALWAYS_INLINE void opmsub(Vu *v, int dest, int a, int b) {
    V4 s = v->vf[a], t = v->vf[b];

    fmsub(v, dest, M_XYZ, (V4){s[1], s[2], s[0], 0}, (V4){t[2], t[0], t[1], 0});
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

static ALWAYS_INLINE void vabs(Vu *v, int dest, int mask, int src) {
    put(v, dest, mask, v->vf[src] & 0x7FFFFFFFu);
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

/* ---- Q and P ------------------------------------------------------------------------------------ */
static inline void note_divide(Vu *v, uint32_t q, uint32_t status) {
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
static inline void rsqrt_q(Vu *v, uint32_t s, uint32_t t) {
    if (vf_is_zero(t)) {
        note_divide(v, (s & SIGN) | VU_MAX, vf_is_zero(s) ? 0x10u : 0x20u);
    } else {
        note_divide(v, vf_div(s, vf_sqrt(t)), t & SIGN ? 0x10u : 0);
    }
}

/* x*x + y*y + z*z, as the EFU's ESADD */
static ALWAYS_INLINE uint32_t sum_squares(V4 a) {
    return vf_add(vf_add(vf_mul(a[0], a[0]), vf_mul(a[1], a[1])), vf_mul(a[2], a[2]));
}

/* ESADD P, reg */
static ALWAYS_INLINE void esadd(Vu *v, int reg) {
    v->p = sum_squares(v->vf[reg]);
}

/* ---- The game's programs in C -------------------------------------------------------------------- */
/* Each file's, as vu1_programs.c's table runs them. accepts (NULL: every run): whether the run that starts at pc,
   with data memory as it is, is one the file does (0: left to the interpreter); it reads and writes nothing else.
   run: the run on v, as the interpreter's, to the bit; returns where an MSCNT would go on. */
int vu1_mesh_accepts(uint32_t pc, const uint8_t *data, uint32_t top);
uint32_t vu1_mesh_run(Vu *v, uint32_t pc, uint32_t top);
uint32_t vu1_billboard_run(Vu *v, uint32_t pc, uint32_t top);
uint32_t vu1_screen_model_run(Vu *v, uint32_t pc, uint32_t top);
uint32_t vu1_prim_run(Vu *v, uint32_t pc, uint32_t top);

/* vu1_mesh.c: 0x115, the set-up the mesh programs and the screen model's share (TOP, the batch's vertex count in
   vi13, the fixed block's integers as floats) */
void vu1_mesh_setup(Vu *v, uint32_t top);

#endif
