/* The VU0 macro-mode C versions (port/include/port/vu0_macro.h) against values worked out by hand. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "port/vu0_macro.h"

typedef struct {
    float v[4];
} __attribute__((aligned(16))) Vec4;

static int failures;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond);               \
            failures++;                                                                            \
        }                                                                                          \
    } while (0)

static int near(float a, float b) {
    return fabsf(a - b) <= 1e-4f * (1.0f + fabsf(b));
}

static void test_ftoi(void) {
    CHECK(vu0_ftoi(1.99f, 1.0f) == 1);
    CHECK(vu0_ftoi(-1.99f, 1.0f) == -1);
    CHECK(vu0_ftoi(1.5f, 16.0f) == 24);
    CHECK(vu0_ftoi(1e20f, 1.0f) == INT32_MAX);
    CHECK(vu0_ftoi(-1e20f, 1.0f) == INT32_MIN);
    CHECK(vu0_ftoi(NAN, 1.0f) == 0);
}

static void test_distances(void) {
    Vec4 a = {{1, 2, 3, 7}}, b = {{4, 6, 15, 9}}, out;

    vu0_dist_sq_xz(&out, &a, &b);
    CHECK(near(out.v[2], 9 + 144));
    vu0_dist_xz(&out, &a, &b);
    CHECK(near(out.v[0], sqrtf(9 + 144)));
    vu0_dist_sq(&out, &a, &b);
    CHECK(near(out.v[2], 9 + 16 + 144));
    vu0_dist(&out, &a, &b);
    CHECK(near(out.v[0], 13.0f));
}

static void test_matrix_multiply(void) {
    /* a scales by 2 and moves by (1, 2, 3); b is a rotation of 90 degrees about z */
    float a[4][4] __attribute__((aligned(16))) = {{2, 0, 0, 0}, {0, 2, 0, 0}, {0, 0, 2, 0}, {1, 2, 3, 1}};
    float b[4][4] __attribute__((aligned(16))) = {{0, 1, 0, 0}, {-1, 0, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    float d[4][4] __attribute__((aligned(16)));

    vu0_matrix_multiply(d, a, b);
    /* each row of b through a: row 0 (0, 1, 0, 0) -> (0, 2, 0, 0); row 3 (0, 0, 0, 1) -> (1, 2, 3, 1) */
    CHECK(near(d[0][0], 0) && near(d[0][1], 2) && near(d[0][2], 0) && near(d[0][3], 0));
    CHECK(near(d[1][0], -2) && near(d[1][1], 0));
    CHECK(near(d[3][0], 1) && near(d[3][1], 2) && near(d[3][2], 3) && near(d[3][3], 1));
    /* a stays in vf1..vf4, as on the VU */
    CHECK(near(ee_vu0.vf[4][0], 1) && near(ee_vu0.vf[1][0], 2));
}

static void test_project(void) {
    float m[4][4] __attribute__((aligned(16))) = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 2}};
    Vec4 s = {{4, 8, 2, 1}}, fog_a = {{0, 0, 0, 10}}, fog_b = {{0, 0, 0, 4}};
    int32_t out[4] __attribute__((aligned(16)));

    vu0_load_matrix_vf1(m);
    vu0_project_to_screen(out, &s); /* w = 2, so (2, 4, 1, 1), times 16 */
    CHECK(out[0] == 32 && out[1] == 64 && out[2] == 16 && out[3] == 16);
    vu0_load_vf12_vf13(&fog_a, &fog_b);
    vu0_project_to_screen_fog(out, &s); /* fog: 10 + 4 * (1 / 2) = 12 */
    CHECK(out[0] == 32 && out[3] == 12 * 16);
}

static void test_light(void) {
    /* light directions: row i of vf5..vf7 is lane i; one light along x; light colour matrix the identity
       plus an ambient (vf11) of 0.25 */
    float dirs[3][4] __attribute__((aligned(16))) = {{1, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}};
    float colors[4][4] __attribute__((aligned(16))) = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0.25f, 0.25f, 0.25f, 1}};
    Vec4 n = {{-1, 0, 0, 0}}, n_lit = {{0.5f, 0, 0, 0}}, c = {{128, 128, 128, 128}};
    int32_t out[4] __attribute__((aligned(16)));

    vu0_load_light_vf5(dirs);
    vu0_load_matrix_vf8(colors);
    vu0_light_color(out, &n, &c); /* facing away: clamped to 0, ambient only */
    CHECK(out[0] == 32 && out[1] == 32 && out[3] == 128);
    vu0_light_color(out, &n_lit, &c); /* 0.5 lit + 0.25 ambient in red */
    CHECK(out[0] == 96 && out[1] == 32);
}

static void test_vectors(void) {
    Vec4 x = {{1, 0, 0, 5}}, y = {{0, 1, 0, 6}}, d, s = {{3, 0, 4, 9}};
    int32_t i4[4] __attribute__((aligned(16))) = {16, -32, 8, 0};

    vu0_vector_cross(&d, &x, &y);
    CHECK(near(d.v[0], 0) && near(d.v[1], 0) && near(d.v[2], 1) && near(d.v[3], 5));
    vu0_vector_normalize(&d, &s);
    CHECK(near(d.v[0], 0.6f) && near(d.v[2], 0.8f) && near(d.v[3], 9));
    vu0_vector_scale3(&d, &s, 2.0f);
    CHECK(near(d.v[0], 6) && near(d.v[2], 8) && near(d.v[3], 9));
    vu0_vector_sub3(&d, &s, &x);
    CHECK(near(d.v[0], 2) && near(d.v[3], 9));
    vu0_vector_add4(&d, &x, &y);
    CHECK(near(d.v[0], 1) && near(d.v[1], 1) && near(d.v[3], 11));
    vu0_vector_ito_f4(&d, i4);
    CHECK(near(d.v[0], 1) && near(d.v[1], -2) && near(d.v[2], 0.5f));
}

int main(void) {
    ee_vu0.vf[0][3] = 1.0f; /* vf0 is (0, 0, 0, 1) */
    test_ftoi();
    test_distances();
    test_matrix_multiply();
    test_project();
    test_light();
    test_vectors();
    if (failures) {
        fprintf(stderr, "vu0_macro_test: %d failed\n", failures);
        return 1;
    }
    puts("vu0_macro_test: ok");
    return 0;
}
