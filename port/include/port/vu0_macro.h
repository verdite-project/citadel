/* The game's VU0 macro-mode inline asm (decomp include/game/vu0.h) as C, for the PC. The patched vu0.h
   defines each VU0_* macro as the function here with the same name in lower case.

   Each function does what the asm did to VU0's registers, in ee_vu0 (port/host.h): the game loads
   matrices into vf1..vf13 with one call and uses them in later ones, so those registers keep their
   values between calls as on the PS2. Scratch registers the asm clobbered (vf14..vf31) are written too,
   so nothing depends on which of them a C version happens to skip.

   VU0 arithmetic is not IEEE 754 (no infinities or denormals, overflow clamps); this is the host's
   float arithmetic, so results can differ at those edges. Float to integer conversions saturate as the
   VU's do, instead of the C cast's undefined behaviour. */
#ifndef PORT_VU0_MACRO_H
#define PORT_VU0_MACRO_H

#include <stdint.h>
#include <string.h>

#include "port/host.h"

#define VU0_X 0
#define VU0_Y 1
#define VU0_Z 2
#define VU0_W 3

static inline float *vu0_vf(int reg) {
    return ee_vu0.vf[reg];
}

static inline void vu0_lqc2(int reg, const void *src) {
    memcpy(ee_vu0.vf[reg], src, 16);
}

static inline void vu0_sqc2(void *dst, int reg) {
    memcpy(dst, ee_vu0.vf[reg], 16);
}

/* fd.xyzw (or .xyz with lanes = 3) = m0 * v.x + m1 * v.y + m2 * v.z + m3 * w: the vmulax/vmadday/
   vmaddaz/vmaddw chain. w is v.w, or vf0.w (1) where the asm used $vf0w. */
static inline void vu0_transform(int fd, int m0, int m1, int m2, int m3, const float v[4], float w, int lanes) {
    float out[4];
    int i;

    for (i = 0; i < lanes; i++) {
        out[i] = vu0_vf(m0)[i] * v[VU0_X] + vu0_vf(m1)[i] * v[VU0_Y] + vu0_vf(m2)[i] * v[VU0_Z] +
                 vu0_vf(m3)[i] * w;
        ee_vu0.acc[i] = out[i];
    }
    for (i = 0; i < lanes; i++) {
        vu0_vf(fd)[i] = out[i];
    }
}

/* VU ftoi: truncate toward zero after scaling, saturating at the int32 range */
static inline int32_t vu0_ftoi(float f, float scale) {
    float scaled = f * scale;

    if (scaled != scaled) {
        return 0;
    }
    if (scaled >= 2147483520.0f) {
        return INT32_MAX;
    }
    if (scaled <= -2147483648.0f) {
        return INT32_MIN;
    }
    return (int32_t)scaled;
}

/* vftoiN.xyzw fd, fs (N = 0 or 4: the fixed point's fraction bits) */
static inline void vu0_ftoi_reg(int fd, int fs, float scale) {
    int32_t out[4];
    int i;

    for (i = 0; i < 4; i++) {
        out[i] = vu0_ftoi(vu0_vf(fs)[i], scale);
    }
    memcpy(vu0_vf(fd), out, 16);
}

static inline void vu0_copy_qword(void *d, const void *s) {
    memcpy(d, s, 16);
}

/* vf16 = a; vf17 = b; vf16.xyz = b - a; vf17.xyz = vf16 * vf16 */
static inline void vu0_diff_squared(const void *a, const void *b) {
    int i;

    vu0_lqc2(16, a);
    vu0_lqc2(17, b);
    for (i = 0; i < 3; i++) {
        vu0_vf(16)[i] = vu0_vf(17)[i] - vu0_vf(16)[i];
        vu0_vf(17)[i] = vu0_vf(16)[i] * vu0_vf(16)[i];
    }
}

static inline float vu0_sqrt(float f) {
    return f > 0.0f ? __builtin_sqrtf(f) : 0.0f; /* VU sqrt takes |f|; the game's sums are never negative */
}

/* out->z = squared xz distance of a and b */
static inline void vu0_dist_sq_xz(void *out, const void *a, const void *b) {
    vu0_diff_squared(a, b);
    vu0_vf(17)[VU0_Z] += vu0_vf(17)[VU0_X];
    vu0_sqc2(out, 17);
}

/* out->x = xz distance */
static inline void vu0_dist_xz(void *out, const void *a, const void *b) {
    vu0_diff_squared(a, b);
    vu0_vf(17)[VU0_Z] += vu0_vf(17)[VU0_X];
    ee_vu0.q = vu0_sqrt(vu0_vf(17)[VU0_Z]);
    vu0_vf(16)[VU0_X] = ee_vu0.q;
    vu0_sqc2(out, 16);
}

/* out->z = squared distance */
static inline void vu0_dist_sq(void *out, const void *a, const void *b) {
    vu0_diff_squared(a, b);
    vu0_vf(17)[VU0_Z] += vu0_vf(17)[VU0_X];
    vu0_vf(17)[VU0_Z] += vu0_vf(17)[VU0_Y];
    vu0_sqc2(out, 17);
}

/* out->x = distance */
static inline void vu0_dist(void *out, const void *a, const void *b) {
    vu0_diff_squared(a, b);
    vu0_vf(17)[VU0_Z] += vu0_vf(17)[VU0_X];
    vu0_vf(17)[VU0_Z] += vu0_vf(17)[VU0_Y];
    ee_vu0.q = vu0_sqrt(vu0_vf(17)[VU0_Z]);
    vu0_vf(16)[VU0_X] = ee_vu0.q;
    vu0_sqc2(out, 16);
}

/* out->x = largest length of the three rows of m */
static inline void vu0_max_axis_scale(void *out, const void *m) {
    const unsigned char *rows = m;
    int r, i;
    float len_sq[3];

    vu0_lqc2(15, rows);
    vu0_lqc2(16, rows + 0x10);
    vu0_lqc2(17, rows + 0x20);
    for (r = 0; r < 3; r++) {
        for (i = 0; i < 3; i++) {
            vu0_vf(14)[i] = vu0_vf(15 + r)[i] * vu0_vf(15 + r)[i];
        }
        vu0_vf(14)[VU0_X] += vu0_vf(14)[VU0_Y];
        len_sq[r] = vu0_vf(14)[VU0_X] + vu0_vf(14)[VU0_Z];
    }
    for (r = 0; r < 3; r++) {
        vu0_vf(15 + r)[VU0_X] = len_sq[r];
    }
    vu0_vf(14)[VU0_X] = len_sq[0] > len_sq[1] ? len_sq[0] : len_sq[1];
    vu0_vf(14)[VU0_X] = vu0_vf(14)[VU0_X] > len_sq[2] ? vu0_vf(14)[VU0_X] : len_sq[2];
    ee_vu0.q = vu0_sqrt(vu0_vf(14)[VU0_X]);
    vu0_vf(14)[VU0_X] = ee_vu0.q;
    vu0_sqc2(out, 14);
}

static inline void vu0_load_rows(int first, const void *m, int count) {
    const unsigned char *rows = m;
    int i;

    for (i = 0; i < count; i++) {
        vu0_lqc2(first + i, rows + i * 16);
    }
}

static inline void vu0_load_matrix_vf1(const void *m) {
    vu0_load_rows(1, m, 4);
}

static inline void vu0_load_light_vf5(const void *m) {
    vu0_load_rows(5, m, 3);
}

static inline void vu0_load_matrix_vf8(const void *m) {
    vu0_load_rows(8, m, 4);
}

static inline void vu0_load_vf12_vf13(const void *a, const void *b) {
    vu0_lqc2(12, a);
    vu0_lqc2(13, b);
}

/* vf(work) = vf1..vf4 * s; Q = 1 / its w; vf(proj).xyz = it * Q, and .w too without fog, or
   vf12.w + vf13.w * Q (the fog value) with it; d = vftoi4(vf(proj)) */
static inline void vu0_project_one(void *d, const void *s, int work, int proj, int fog) {
    float v[4];

    memcpy(v, s, 16);
    vu0_transform(work, 1, 2, 3, 4, v, v[VU0_W], 4);
    ee_vu0.q = vu0_vf(0)[VU0_W] / vu0_vf(work)[VU0_W];
    vu0_vf(proj)[VU0_X] = vu0_vf(work)[VU0_X] * ee_vu0.q;
    vu0_vf(proj)[VU0_Y] = vu0_vf(work)[VU0_Y] * ee_vu0.q;
    vu0_vf(proj)[VU0_Z] = vu0_vf(work)[VU0_Z] * ee_vu0.q;
    if (fog) {
        vu0_vf(proj)[VU0_W] = vu0_vf(12)[VU0_W] * vu0_vf(0)[VU0_W] + vu0_vf(13)[VU0_W] * ee_vu0.q;
    } else {
        vu0_vf(proj)[VU0_W] = vu0_vf(work)[VU0_W] * ee_vu0.q;
    }
    vu0_ftoi_reg(work, proj, 16.0f);
    vu0_sqc2(d, work);
}

static inline void vu0_project_to_screen(void *d, const void *s) {
    vu0_project_one(d, s, 16, 26, 0);
}

static inline void vu0_project_to_screen_fog(void *d, const void *s) {
    vu0_project_one(d, s, 16, 26, 1);
}

static inline void vu0_project_to_screen3(void *d0, void *d1, void *d2, const void *s0, const void *s1,
                                          const void *s2) {
    vu0_project_one(d0, s0, 16, 26, 0);
    vu0_project_one(d1, s1, 17, 27, 0);
    vu0_project_one(d2, s2, 18, 28, 0);
}

static inline void vu0_project_to_screen_fog3(void *d0, void *d1, void *d2, const void *s0, const void *s1,
                                              const void *s2) {
    vu0_project_one(d0, s0, 16, 26, 1);
    vu0_project_one(d1, s1, 17, 27, 1);
    vu0_project_one(d2, s2, 18, 28, 1);
}

/* the light directions vf5..vf7 times the normal, clamped at 0, through the light colours vf8..vf11,
   times the vertex colour c: d = vftoi0 of it */
static inline void vu0_light_one(void *d, const void *n, const void *c, int work, int color) {
    float v[4];
    int i;

    memcpy(v, n, 16);
    vu0_lqc2(color, c);
    vu0_transform(work, 5, 6, 7, 7, v, 0.0f, 4);
    for (i = 0; i < 4; i++) {
        if (vu0_vf(work)[i] < vu0_vf(0)[VU0_X]) {
            vu0_vf(work)[i] = vu0_vf(0)[VU0_X];
        }
    }
    memcpy(v, vu0_vf(work), 16);
    vu0_transform(work, 8, 9, 10, 11, v, vu0_vf(0)[VU0_W], 4);
    for (i = 0; i < 4; i++) {
        vu0_vf(work)[i] *= vu0_vf(color)[i];
    }
    vu0_ftoi_reg(work, work, 1.0f);
    vu0_sqc2(d, work);
}

static inline void vu0_light_color(void *d, const void *n, const void *c) {
    vu0_light_one(d, n, c, 16, 19);
}

static inline void vu0_light_color3(void *d0, void *d1, void *d2, const void *n0, const void *n1, const void *n2,
                                    const void *c0, const void *c1, const void *c2) {
    vu0_light_one(d0, n0, c0, 16, 19);
    vu0_light_one(d1, n1, c1, 17, 20);
    vu0_light_one(d2, n2, c2, 18, 21);
}

/* d = a * b, row by row: each row of b transformed by a (loaded into vf1..vf4, which keep it) */
static inline void vu0_matrix_multiply(void *d, const void *a, const void *b) {
    float rows[4][4];
    int r;

    vu0_load_rows(1, a, 4);
    vu0_load_rows(22, b, 4);
    memcpy(rows, vu0_vf(22), sizeof(rows));
    for (r = 0; r < 4; r++) {
        vu0_transform(22 + r, 1, 2, 3, 4, rows[r], rows[r][VU0_W], 4);
    }
    vu0_sqc2((unsigned char *)d, 22);
    vu0_sqc2((unsigned char *)d + 0x10, 23);
    vu0_sqc2((unsigned char *)d + 0x20, 24);
    vu0_sqc2((unsigned char *)d + 0x30, 25);
}

/* d = m * v (m into vf1..vf4) */
static inline void vu0_vector_weighted_sum4(void *d, const void *m, const void *v) {
    float in[4];

    vu0_load_rows(1, m, 4);
    vu0_lqc2(16, v);
    memcpy(in, vu0_vf(16), 16);
    vu0_transform(16, 1, 2, 3, 4, in, in[VU0_W], 4);
    vu0_sqc2(d, 16);
}

/* vf16 = a; vf17 = b; vf16.(lanes) = vf16 op vf17; d = vf16 */
static inline void vu0_lanewise(void *d, const void *a, const void *b, int lanes, char op) {
    int i;

    vu0_lqc2(16, a);
    vu0_lqc2(17, b);
    for (i = 0; i < lanes; i++) {
        float x = vu0_vf(16)[i], y = vu0_vf(17)[i];

        vu0_vf(16)[i] = op == '+' ? x + y : op == '-' ? x - y : x * y;
    }
    vu0_sqc2(d, 16);
}

static inline void vu0_vector_mul(void *d, const void *a, const void *b) {
    vu0_lanewise(d, a, b, 4, '*');
}

static inline void vu0_vector_add3(void *d, const void *a, const void *b) {
    vu0_lanewise(d, a, b, 3, '+');
}

static inline void vu0_vector_add4(void *d, const void *a, const void *b) {
    vu0_lanewise(d, a, b, 4, '+');
}

static inline void vu0_vector_sub3(void *d, const void *a, const void *b) {
    vu0_lanewise(d, a, b, 3, '-');
}

static inline void vu0_vector_sub4(void *d, const void *a, const void *b) {
    vu0_lanewise(d, a, b, 4, '-');
}

static inline void vu0_vector_fto_i4(void *d, const void *s) {
    vu0_lqc2(16, s);
    vu0_ftoi_reg(16, 16, 16.0f);
    vu0_sqc2(d, 16);
}

static inline void vu0_vector_fto_i0(void *d, const void *s) {
    vu0_lqc2(16, s);
    vu0_ftoi_reg(16, 16, 1.0f);
    vu0_sqc2(d, 16);
}

/* vitofN: the integer lanes as floats, divided by 2^N */
static inline void vu0_itof_reg(int reg, float scale) {
    int32_t in[4];
    int i;

    memcpy(in, vu0_vf(reg), 16);
    for (i = 0; i < 4; i++) {
        vu0_vf(reg)[i] = (float)in[i] * scale;
    }
}

static inline void vu0_vector_ito_f4(void *d, const void *s) {
    vu0_lqc2(16, s);
    vu0_itof_reg(16, 1.0f / 16.0f);
    vu0_sqc2(d, 16);
}

static inline void vu0_vector_ito_f0(void *d, const void *s) {
    vu0_lqc2(16, s);
    vu0_itof_reg(16, 1.0f);
    vu0_sqc2(d, 16);
}

/* vf31.x = f; vf16 = s; vf16.(lanes) *= f; d = vf16 */
static inline void vu0_vector_scale(void *d, const void *s, float f, int lanes) {
    int i;

    vu0_vf(31)[VU0_X] = f;
    vu0_lqc2(16, s);
    for (i = 0; i < lanes; i++) {
        vu0_vf(16)[i] *= f;
    }
    vu0_sqc2(d, 16);
}

static inline void vu0_vector_scale3(void *d, const void *s, float f) {
    vu0_vector_scale(d, s, f, 3);
}

static inline void vu0_vector_scale4(void *d, const void *s, float f) {
    vu0_vector_scale(d, s, f, 4);
}

/* vopmula/vopmsub: d.xyz = a x b, d.w = a.w */
static inline void vu0_vector_cross(void *d, const void *a, const void *b) {
    float *u, *v, out[3];

    vu0_lqc2(16, a);
    vu0_lqc2(17, b);
    u = vu0_vf(16);
    v = vu0_vf(17);
    ee_vu0.acc[VU0_X] = u[VU0_Y] * v[VU0_Z];
    ee_vu0.acc[VU0_Y] = u[VU0_Z] * v[VU0_X];
    ee_vu0.acc[VU0_Z] = u[VU0_X] * v[VU0_Y];
    out[VU0_X] = ee_vu0.acc[VU0_X] - v[VU0_Y] * u[VU0_Z];
    out[VU0_Y] = ee_vu0.acc[VU0_Y] - v[VU0_Z] * u[VU0_X];
    out[VU0_Z] = ee_vu0.acc[VU0_Z] - v[VU0_X] * u[VU0_Y];
    memcpy(u, out, sizeof(out));
    vu0_sqc2(d, 16);
}

/* d.xyz = a * v.x + b * v.y + c * v.z + e * v.w, d.w = v.w (a, b, c, e into vf1..vf4) */
static inline void vu0_vector_apply_matrix(void *d, const void *a, const void *b, const void *c, const void *e,
                                           const void *v) {
    float in[4];

    vu0_lqc2(16, v);
    vu0_lqc2(1, a);
    vu0_lqc2(2, b);
    vu0_lqc2(3, c);
    vu0_lqc2(4, e);
    memcpy(in, vu0_vf(16), 16);
    vu0_transform(16, 1, 2, 3, 4, in, in[VU0_W], 3);
    vu0_sqc2(d, 16);
}

/* the same sum, which CodeWarrior code had in line (VU0_VECTOR_BLEND4) */
static inline void vu0_vector_blend4(void *d, const void *a, const void *b, const void *c, const void *e,
                                     const void *v) {
    vu0_vector_apply_matrix(d, a, b, c, e, v);
}

/* d.xyz = s.xyz / |s.xyz|, d.w = s.w */
static inline void vu0_vector_normalize(void *d, const void *s) {
    int i;

    vu0_lqc2(16, s);
    for (i = 0; i < 3; i++) {
        vu0_vf(17)[i] = vu0_vf(16)[i] * vu0_vf(16)[i];
    }
    vu0_vf(17)[VU0_Z] += vu0_vf(17)[VU0_X];
    vu0_vf(17)[VU0_Z] += vu0_vf(17)[VU0_Y];
    ee_vu0.q = vu0_sqrt(vu0_vf(17)[VU0_Z]);
    for (i = 0; i < 4; i++) {
        vu0_vf(17)[i] = vu0_vf(0)[i] * ee_vu0.q;
    }
    ee_vu0.q = vu0_vf(0)[VU0_W] / vu0_vf(17)[VU0_W];
    for (i = 0; i < 3; i++) {
        vu0_vf(16)[i] *= ee_vu0.q;
    }
    vu0_sqc2(d, 16);
}

#endif
