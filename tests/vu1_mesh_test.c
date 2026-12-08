/* VU1's mesh programs in C (port/platform/vu1_mesh.c) against the interpreter (port/platform/vu1.c), run
   by run under --vu1 check, on batches made up at random in the game's layout (vu1_mesh.c's top): both
   entry points, both unpack modes, 0-3 point lights, matrix indices, vertices on both sides of every
   clip plane (so the clipper runs), and now and then a float the PS2 treats differently from IEEE (an
   exponent of 255, a denormal, -0, the largest float) in the matrices and lights. The microprogram is
   the game's, uploaded through VIF1 as Gfx_UploadVu1Program sends it. Every run must be done in C and
   come out the same to the bit: data memory, the kicked packets, the registers and the flags.

   Then with --native-draw (a renderer that takes meshes): each strip comes as a mesh instead, and the
   mesh must say what the strip says. Its vertices placed by its matrices land where the strip's XYZF2
   puts them (to VU1's rounding), with the strip's colours and S T Q, drawn as the strip draws them; the
   clipper's pieces go aside, and nothing else is kicked down PATH1. */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/gs_backend.h"
#include "port/host.h"
#include "port/platform.h"
#include "port/zones.h"

/* ---- What vu1.c and vif1.c need from the rest of the port (the test links only those, and vu1_mesh.c) */
PortOptions port_options;
static uint8_t vu_memory[0x10000]; /* 0x11000000-0x1100FFFF: VU0's and VU1's memories */

void *ee_hw_ptr(uint32_t ee_address) {
    return (ee_address & 0xFFFF0000u) == 0x11000000u ? vu_memory + (ee_address & 0xFFFF) : NULL;
}

static int takes_meshes; /* the second part: port_gs_takes_meshes */
static unsigned long long meshes, pieces, path1_packets, mesh_vertices_checked, clipped_vertices, fog_hidden,
    drawn_pieces;
static uint32_t mesh_top; /* the batch's TOP, for check_mesh */
static void check_mesh(const PortGsMesh *mesh);

void port_gs_gif(int path, const void *bytes, size_t size) {
    (void)bytes;
    (void)size;
    path1_packets += path == 1;
}

int port_gs_takes_meshes(void) {
    return takes_meshes;
}

void port_gs_mesh(const PortGsMesh *mesh) {
    meshes++;
    check_mesh(mesh);
}

void port_gs_mesh_piece(const void *data, size_t bytes) {
    (void)data;
    pieces += bytes != 0;
}

/* (a piece drawn in the game's frame in the place of the clipped triangle it cuts) */
void port_gs_mesh_frame_piece(const void *data, size_t bytes) {
    (void)data;
    pieces += bytes != 0;
}

/* (a piece drawn in every picture: its batch's clipped triangles reach behind the camera) */
void port_gs_mesh_drawn_piece(const void *data, size_t bytes) {
    (void)data;
    pieces += bytes != 0;
    drawn_pieces += bytes != 0;
}

ZoneId port_zone_id(const char *name, ZoneKind kind) {
    (void)name;
    (void)kind;
    return 1;
}

int port_zone_begin(ZoneId id) {
    (void)id;
    return 0;
}

void port_zone_end(ZoneId id) {
    (void)id;
}

void port_fatal(const char *file, int line, const char *fmt, ...) {
    va_list args;

    fprintf(stderr, "%s:%d: ", file, line);
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
    exit(1);
}

void port_todo(const char *what, const char *file, int line) {
    fprintf(stderr, "%s:%d: not done: %s\n", file, line, what);
}

static const uint32_t vu1_program[] = {
#include "vu1_program_words.inc"
};

#define RUNS 6000
#define ENTRY_CLIP 0x096
#define ENTRY_NOCLIP 0x372

static int failures;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond);               \
            failures++;                                                                            \
        }                                                                                          \
    } while (0)

/* ---- Made-up numbers, the same every run ----------------------------------------------------- */
static uint64_t rng_state = 0x9E3779B97F4A7C15ull;

static uint32_t random_u32(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 16);
}

static int random_int(int lo, int hi) {
    return lo + (int)(random_u32() % (uint32_t)(hi - lo + 1));
}

static uint32_t float_bits(float f) {
    uint32_t bits;

    memcpy(&bits, &f, 4);
    return bits;
}

/* a float in [lo, hi]; one in 40 is one the VU and IEEE disagree on, or an edge */
static uint32_t random_float(float lo, float hi) {
    static const uint32_t awkward[] = {0x7F800000u, 0xFF912345u, 0x7FFFFFFFu, 0x00000001u, 0x80000000u,
                                       0x00000000u, 0x7F7FFFFFu, 0x007FFFFFu};

    if (random_u32() % 40 == 0) {
        return awkward[random_u32() % (sizeof(awkward) / sizeof(awkward[0]))];
    }
    return float_bits(lo + (hi - lo) * (float)(random_u32() & 0xFFFFFF) / (float)0xFFFFFF);
}

/* ---- VU1 data memory ------------------------------------------------------------------------- */
static uint8_t *data;

static void put_words(uint32_t qw, uint32_t x, uint32_t y, uint32_t z, uint32_t w) {
    uint32_t v[4] = {x, y, z, w};

    memcpy(data + (qw & 1023) * 16, v, 16);
}

static void put_floats(uint32_t qw, float lo, float hi) {
    put_words(qw, random_float(lo, hi), random_float(lo, hi), random_float(lo, hi), random_float(lo, hi));
}

/* a 4x4 matrix (columns at qw .. qw + 3) that keeps points near the origin's scale, w from z */
static void put_matrix(uint32_t qw, float scale) {
    put_words(qw, random_float(scale * 0.5f, scale), random_float(-0.2f, 0.2f), random_float(-0.2f, 0.2f), 0);
    put_words(qw + 1, random_float(-0.2f, 0.2f), random_float(scale * 0.5f, scale), random_float(-0.2f, 0.2f), 0);
    put_words(qw + 2, random_float(-0.2f, 0.2f), random_float(-0.2f, 0.2f), random_float(scale * 0.5f, scale),
              random_float(0.5f, 1.5f));
    put_words(qw + 3, random_float(-20, 20), random_float(-20, 20), random_float(-20, 20), random_float(20, 120));
}

/* The fixed block the game keeps (matrices, lights, fog) and the mode words */
static void put_fixed(uint32_t pc, int unpack_mode, int lights) {
    uint32_t qw;
    int n;

    for (qw = 0; qw < 0xC0; qw++) {
        put_floats(qw, -2, 2);
    }
    put_matrix(8, 2.0f);       /* the clipper's screen matrix */
    for (n = 0; n < 4; n++) {
        put_matrix(96 + 4 * (uint32_t)n, 1.5f);  /* view, by matrix index */
        put_matrix(112 + 4 * (uint32_t)n, 1.0f); /* clip */
    }
    for (qw = 84; qw <= 88; qw++) {            /* integers the set-up turns to floats (ITOF12) */
        put_words(qw, (uint32_t)random_int(-8192, 8192), (uint32_t)random_int(-8192, 8192),
                  (uint32_t)random_int(-8192, 8192), (uint32_t)random_int(-8192, 8192));
    }
    put_words(190, float_bits(255), random_float(100, 200), random_float(0.5f, 3), float_bits(0)); /* fog */
    for (n = 0; n < 4; n++) {
        put_floats(0x3D + 2 * (uint32_t)n, 0, 2);        /* a point light's colour and reach */
        put_floats(0xAD + (uint32_t)n, -60, 60);         /* its position */
    }
    /* 40: x 0 (no effects), z 0, w the transform's bits (4 or 8); 42: unpack mode, lights, 0 */
    put_words(40, 0, random_u32() & 0xFFFF0000u, 0, random_u32() % 2 ? 4u : 8u);
    put_words(42, pc == ENTRY_CLIP ? (uint32_t)unpack_mode : random_u32() & 0xFFFF, (uint32_t)lights, 0, 0);
}

/* A batch of n vertices at top: a GIF tag, then position (ints; w: matrix index, sometimes ADC),
   normal, ST and colour (ints) */
static void put_batch(uint32_t pc, uint32_t top, int n, int unpack_mode) {
    int k, reach = pc == ENTRY_CLIP && unpack_mode == 2 ? 16 * 150 : 150; /* ITOF4 or ITOF0 */

    put_words(top, 0x8000u | (uint32_t)n, 0x30000000u, 0x412u, 0);
    put_words(top + 1, random_u32(), random_u32(), random_u32(), random_u32());
    for (k = 0; k < n + 2; k++) {
        uint32_t at = top + 2 + 4 * (uint32_t)k;
        uint32_t w = (uint32_t)random_int(0, 3) | (random_u32() % 8 == 0 ? 0x8000u : 0);

        put_words(at, (uint32_t)random_int(-reach, reach), (uint32_t)random_int(-reach, reach),
                  (uint32_t)random_int(-reach, reach), w);
        put_words(at + 1, (uint32_t)random_int(-4096, 4096), (uint32_t)random_int(-4096, 4096),
                  (uint32_t)random_int(-4096, 4096), 0);
        put_words(at + 2, (uint32_t)random_int(0, 4096), (uint32_t)random_int(0, 4096), 4096, 0);
        put_words(at + 3, (uint32_t)random_int(0, 255), (uint32_t)random_int(0, 255),
                  (uint32_t)random_int(0, 255), (uint32_t)random_int(0, 128));
    }
    /* 0x372 clips when the batch says so (TOP+130.x = 1.0), as the game's data can */
    put_words(top + 130, random_u32() % 2 ? float_bits(1.0f) : 0, 0, 0, 0);
}

/* ---- --native-draw: a mesh against its strip ------------------------------------------------ */
static float strip_float(const uint8_t *strip, uint32_t qw, int field) {
    float f;

    memcpy(&f, strip + (size_t)qw * 16 + (size_t)field * 4, 4);
    return f;
}

static uint32_t strip_word(const uint8_t *strip, uint32_t qw, int field) {
    uint32_t w;

    memcpy(&w, strip + (size_t)qw * 16 + (size_t)field * 4, 4);
    return w;
}

/* a 16-bit 12.4 coordinate against VU1's, allowing for its rounding: within 2 sixteenths, modulo 16 bits */
static int near_fixed(float value, uint32_t field) {
    int32_t mine = (int32_t)(value * 16.0f), d = (int32_t)(((uint32_t)mine - field) & 0xFFFFu);

    return d <= 2 || d >= 0x10000 - 2;
}

static int near_float(float a, float b) {
    return fabsf(a - b) <= 1e-4f * fmaxf(1.0f, fmaxf(fabsf(a), fabsf(b)));
}

static void check_mesh(const PortGsMesh *mesh) {
    const uint8_t *strip = mesh->strip;

    CHECK(mesh->strip_bytes == 16 * (1 + 3 * (size_t)mesh->count));
    CHECK(mesh->count >= 3 && mesh->count <= 31);
    for (uint32_t i = 0; i < mesh->count && mesh->strip_bytes == 16 * (1 + 3 * (size_t)mesh->count); i++) {
        const PortGsMeshVertex *v = &mesh->vertices[i];
        uint32_t xyzf_w = strip_word(strip, 3 + 3 * i, 3), rgba = 0;
        const float *m = mesh->screen[v->matrix];
        float p[4];

        for (int c = 0; c < 4; c++) {
            rgba |= (strip_word(strip, 2 + 3 * i, c) & 0xFFu) << (8 * c);
        }
        CHECK(v->rgba == rgba);
        uint32_t input_w;
        memcpy(&input_w, data + (size_t)(mesh_top + 2 + 4 * i) * 16 + 12, 4);
        /* drawn as the GS draws the strip: not the batch's ADC, and not the strip's unless the clipper's (the fog
           carried into XYZF2's ADC also leaves the triangle out) */
        if (v->flags & PORT_GS_MESH_CLIPPED) {
            /* (the strip's ADC is the clipper's then: whether the fog carried too is the transform's to say) */
            CHECK(!(v->flags & PORT_GS_MESH_DRAWN) || (input_w & 0x8000u) == 0);
        } else {
            CHECK(((v->flags & PORT_GS_MESH_DRAWN) != 0) == ((input_w & 0x8000u) == 0 && (xyzf_w & 0x8000u) == 0));
        }
        if ((input_w & 0x8000u) == 0 && (xyzf_w & 0x8000u) != 0 && !(v->flags & PORT_GS_MESH_CLIPPED)) {
            fog_hidden++;
        }
        /* left to the clipper: the strip does not draw it (XYZF2's ADC, which the batch's ADC also sets) */
        CHECK(!(v->flags & PORT_GS_MESH_CLIPPED) || (xyzf_w & 0x8000u) != 0);
        CHECK(!(v->flags & PORT_GS_MESH_CLIPPED) || mesh->clip_test);
        /* (drawn in pictures between only: a clipped triangle whose pieces the game's frame draws) */
        CHECK(!(v->flags & PORT_GS_MESH_BETWEEN_ONLY) || (v->flags & PORT_GS_MESH_CLIPPED));
        if (v->flags & PORT_GS_MESH_CLIPPED) {
            clipped_vertices++;
            continue; /* (its XYZF2 is no place) */
        }
        for (int r = 0; r < 4; r++) {
            p[r] = m[r] * v->x + m[4 + r] * v->y + m[8 + r] * v->z + m[12 + r];
        }
        float q = 1.0f / p[3], x = p[0] * q, y = p[1] * q, s = v->s * q, t = v->t * q, qq = v->q * q;
        if (!isfinite(x) || !isfinite(y) || !isfinite(s) || !isfinite(t) || !isfinite(qq) || fabsf(x) > 2000.0f ||
            fabsf(y) > 2000.0f || fabsf(p[3]) < 1e-3f || fabsf(p[3]) > 1e30f) {
            continue; /* (a made-up matrix with a float IEEE and VU1 disagree on, or a vertex near w = 0) */
        }
        if (!near_fixed(x, strip_word(strip, 3 + 3 * i, 0) & 0xFFFFu) ||
            !near_fixed(y, strip_word(strip, 3 + 3 * i, 1) & 0xFFFFu)) {
            fprintf(stderr, "vertex %u: matrix %u w %g: mine %g %g, VU1's %d %d (/16)\n", i, v->matrix, (double)p[3],
                    (double)(x * 16), (double)(y * 16), (int)(strip_word(strip, 3 + 3 * i, 0) & 0xFFFF),
                    (int)(strip_word(strip, 3 + 3 * i, 1) & 0xFFFF));
            failures++;
        }
        CHECK(near_float(s, strip_float(strip, 1 + 3 * i, 0)));
        CHECK(near_float(t, strip_float(strip, 1 + 3 * i, 1)));
        CHECK(near_float(qq, strip_float(strip, 1 + 3 * i, 2)));
        mesh_vertices_checked++;
    }
}

/* ---- The program, as Gfx_UploadVu1Program sends it: VIF codes in a DMA chain with TTE ---------- */
static void upload_program(void) {
    size_t pos = 0, words = sizeof(vu1_program) / sizeof(vu1_program[0]);

    while (pos + 4 <= words) {
        uint32_t tag = vu1_program[pos], qwc = tag & 0xFFFF, id = (tag >> 28) & 7;

        port_vif1_feed(&vu1_program[pos + 2], 2); /* the tag's upper half goes to VIF1 */
        port_vif1_feed(&vu1_program[pos + 4], qwc * 4);
        pos += 4 + qwc * 4;
        if (id == 7) { /* END */
            break;
        }
    }
}

int main(void) {
    int run;

    port_options.vu1 = PORT_VU1_CHECK;
    port_options.renderer = PORT_RENDERER_NONE;
    port_vif1_reset();
    port_vu1_reset();
    upload_program();
    data = port_vu1_data();
    for (run = 0; run < RUNS; run++) {
        uint32_t pc = run % 3 ? ENTRY_NOCLIP : ENTRY_CLIP;
        uint32_t top = run % 2 ? 0x204 : 0xC0;
        int unpack_mode = random_int(1, 2), lights = random_int(0, 3), n = random_int(3, 31);

        put_fixed(pc, unpack_mode, lights);
        put_batch(pc, top, n, unpack_mode);
        port_vu1_start(pc, top, 0);
    }
    printf("vu1_mesh: %llu runs compared, %llu differed\n", (unsigned long long)port_vu1_check_runs,
           (unsigned long long)port_vu1_check_differ);
    CHECK(port_vu1_check_runs == RUNS); /* every run done in C */
    CHECK(port_vu1_check_differ == 0);

    port_options.vu1 = PORT_VU1_C;
    takes_meshes = 1;
    path1_packets = 0;
    for (run = 0; run < RUNS; run++) {
        uint32_t pc = run % 3 ? ENTRY_NOCLIP : ENTRY_CLIP;
        uint32_t top = run % 2 ? 0x204 : 0xC0;
        int unpack_mode = random_int(1, 2), lights = random_int(0, 3), n = random_int(3, 31);

        put_fixed(pc, unpack_mode, lights);
        put_batch(pc, top, n, unpack_mode);
        mesh_top = top;
        port_vu1_start(pc, top, 0);
    }
    printf("vu1_mesh: --native-draw: %llu meshes (%llu vertices placed and checked), %llu clipper pieces (%llu drawn "
           "in every picture), %llu PATH1 packets\n",
           meshes, mesh_vertices_checked, pieces, drawn_pieces, path1_packets);
    CHECK(meshes > RUNS / 2);
    CHECK(mesh_vertices_checked > meshes * 5);
    CHECK(pieces > 0);
    CHECK(clipped_vertices > 0);
    CHECK(fog_hidden > 0); /* (the fog constants go up to 255: some vertices carry it into ADC) */
    CHECK(path1_packets == 0);
    return failures ? 1 : 0;
}
