/* VU1's programs in C (port/platform/vu1_programs.c and the files it runs) against the interpreter
   (port/platform/vu1.c), run by run under --vu1 check, on inputs made up at random in the game's layouts: a
   model's set-up (0 to 3 bones, 0 to 4 lights), its batches at every entry point (0x094, 0x096, 0x372) in every
   mode (the unpack modes, the morphs, the effects, the transform without the clip test, the light map's second
   pass), 0-3 point lights, matrix indices, vertices on both sides of every clip plane (so the clipper runs), the
   effects' billboards (both entry points, particles in and out of view), the screen model's triangles (both
   facings), and 2D packets; now and then a float the PS2 treats differently from IEEE (an exponent of 255, a
   denormal, -0, the largest float) in the matrices and lights. The microprogram is the game's, uploaded through
   VIF1 as Gfx_UploadVu1Program sends it. Every run must be done in C and come out the same to the bit: data
   memory, the kicked packets, the registers and the flags.

   Then with --native-draw (a renderer that takes meshes): each strip of a mesh batch in a mode drawn natively
   comes as a mesh instead, and the mesh must say what the strip says. Its vertices placed by its matrices land
   where the strip's XYZF2 puts them (to VU1's rounding), with the strip's colours and S T Q, drawn as the strip
   draws them; the clipper's pieces go aside, and nothing else is kicked down PATH1. A run leaves the float mode it
   was called in as it was (the EE's, toward zero). */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/gs_backend.h"
#include "port/host.h"
#include "port/platform.h"
#include "port/savestate.h"
#include "port/zones.h"

/* ---- What vu1.c and vif1.c need from the rest of the port (the test links only those, and vu1_mesh.c) */
PortOptions port_options;
static uint8_t vu_memory[0x10000]; /* 0x11000000-0x1100FFFF: VU0's and VU1's memories */

void *ee_hw_ptr(uint32_t ee_address) {
    return (ee_address & 0xFFFF0000u) == 0x11000000u ? vu_memory + (ee_address & 0xFFFF) : NULL;
}

static int takes_meshes; /* the second part: port_gs_takes_meshes */
static unsigned long long meshes, pieces, path1_packets, mesh_vertices_checked, clipped_vertices, fog_hidden;
static uint32_t mesh_top; /* the batch's TOP, for check_mesh */
static void check_mesh(const PortGsMesh *mesh);

static PortGsKicks kicks_now;
static unsigned long long world_packets; /* PATH1 packets kicked while VU1 said they were the world's */

PortGsKicks vu1_programs_kicks(uint32_t pc); /* (port/platform/vu1_internal.h) */

void port_gs_gif(int path, const void *bytes, size_t size) {
    (void)bytes;
    (void)size;
    path1_packets += path == 1;
    world_packets += path == 1 && kicks_now == PORT_GS_KICKS_WORLD;
}

void port_gs_kicks_from(PortGsKicks kicks) {
    kicks_now = kicks;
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

/* (a batch VU1 drew nothing of, for the pictures between: every vertex drawn there alone) */
static int makes_pictures_between;
static unsigned long long left_out, left_out_not_between_only;

int port_gs_makes_pictures_between(void) {
    return makes_pictures_between;
}

void port_gs_mesh_left_out(const PortGsMesh *mesh) {
    left_out++;
    for (uint32_t i = 0; i < mesh->count; i++) {
        left_out_not_between_only += !(mesh->vertices[i].flags & PORT_GS_MESH_BETWEEN_ONLY);
    }
}

/* (a piece drawn in the game's frame in the place of the clipped triangle it cuts) */
void port_gs_mesh_frame_piece(const void *data, size_t bytes) {
    (void)data;
    pieces += bytes != 0;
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

void port_draw_native_mark(uint32_t mark) {
    (void)mark;
}

void draw_native_frame(void) {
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

#define RUNS_EACH 3000 /* runs of each kind */

enum {
    ENTRY_SETUP = 0x000,
    ENTRY_LIGHT_MAP = 0x094,
    ENTRY_CLIP = 0x096,
    ENTRY_NOCLIP = 0x372,
    ENTRY_BILLBOARD_UNUSED = 0x4E2,
    ENTRY_BILLBOARD = 0x4EE,
    ENTRY_SCREEN_MODEL = 0x678,
    ENTRY_PRIM = 0x786,
};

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

/* 1 in n */
static int one_in(uint32_t n) {
    return random_u32() % n == 0;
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

    if (one_in(40)) {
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

static void put_ints(uint32_t qw, int lo, int hi) {
    put_words(qw, (uint32_t)random_int(lo, hi), (uint32_t)random_int(lo, hi), (uint32_t)random_int(lo, hi),
              (uint32_t)random_int(lo, hi));
}

/* a 4x4 matrix (columns at qw .. qw + 3) that keeps points near the origin's scale, w from z */
static void put_matrix(uint32_t qw, float scale) {
    put_words(qw, random_float(scale * 0.5f, scale), random_float(-0.2f, 0.2f), random_float(-0.2f, 0.2f), 0);
    put_words(qw + 1, random_float(-0.2f, 0.2f), random_float(scale * 0.5f, scale), random_float(-0.2f, 0.2f), 0);
    put_words(qw + 2, random_float(-0.2f, 0.2f), random_float(-0.2f, 0.2f), random_float(scale * 0.5f, scale),
              random_float(0.5f, 1.5f));
    put_words(qw + 3, random_float(-20, 20), random_float(-20, 20), random_float(-20, 20), random_float(20, 120));
}

/* a float in [lo, hi], never an awkward one */
static uint32_t plain_float(float lo, float hi) {
    return float_bits(lo + (hi - lo) * (float)(random_u32() & 0xFFFFFF) / (float)0xFFFFFF);
}

/* a projection whose w is its z plus a gap (w = z + gap), keeping most of the screen model's corners (within 200 of
   the origin) in view: a point behind the camera (w < 0) comes back in front once moved to the plane z = 1, as the
   screen model's near-plane loop (0x70B-0x71E) needs to end */
static void put_perspective(uint32_t qw) {
    uint32_t n;

    for (n = 0; n < 4; n++) {
        float z = n == 3 ? 0 : (float)((int)(random_u32() % 600) - 300) / 1000.0f;
        float gap = n == 3 ? (float)(random_u32() % 150) + 60.0f : 0.0f;
        float x = n == 0 ? 0.05f + (float)(random_u32() % 250) / 1000.0f : (float)((int)(random_u32() % 100) - 50) / 1000.0f;
        float y = n == 1 ? 0.05f + (float)(random_u32() % 250) / 1000.0f : (float)((int)(random_u32() % 100) - 50) / 1000.0f;

        if (n == 3) {
            x = (float)((int)(random_u32() % 40) - 20);
            y = (float)((int)(random_u32() % 40) - 20);
            z = (float)((int)(random_u32() % 40) - 20);
        }
        put_words(qw + n, float_bits(x), float_bits(y), float_bits(z), float_bits(z + gap));
    }
}

/* a GIF tag (PACKED, EOP) of nloop loops of nreg registers (16 for 0), and its data */
static void put_gif_packet(uint32_t qw, uint32_t nloop, uint32_t nreg) {
    uint32_t n, size = nloop * (nreg ? nreg : 16);

    put_words(qw, 0x8000u | nloop, (nreg & 15) << 28, random_u32(), random_u32());
    for (n = 0; n < size; n++) {
        put_words(qw + 1 + n, random_u32(), random_u32(), random_u32(), random_u32());
    }
}

/* The fixed block the game keeps (0x00-0xBF: matrices, lights, fog) */
static void put_fixed(void) {
    uint32_t qw;
    int n;

    for (qw = 0; qw < 0xC0; qw++) {
        put_floats(qw, -2, 2);
    }
    put_matrix(0, 2.0f);   /* screen (the billboards', the clipper's) */
    put_matrix(4, 1.0f);   /* clip */
    put_matrix(8, 2.0f);
    put_matrix(16, 1.0f);  /* the light map's */
    for (n = 0; n < 4; n++) {
        put_matrix(24 + 4 * (uint32_t)n, 1.0f);   /* bones (the set-up's, the screen model's) */
        put_matrix(96 + 4 * (uint32_t)n, 1.5f);   /* view, by matrix index */
        put_matrix(112 + 4 * (uint32_t)n, 1.0f);  /* clip */
        put_matrix(128 + 4 * (uint32_t)n, 1.5f);  /* the effects' and light map's */
    }
    put_matrix(44, 1.0f);      /* the lights' directions */
    for (qw = 84; qw <= 88; qw++) { /* integers the set-up turns to floats (ITOF12) */
        put_ints(qw, -8192, 8192);
    }
    put_words(190, float_bits(255), random_float(100, 200), random_float(0.5f, 3), float_bits(0)); /* fog */
    for (n = 0; n < 4; n++) {
        put_floats(0x3D + 2 * (uint32_t)n, 0, 2); /* a point light's colour and reach */
        put_floats(0xAD + (uint32_t)n, -60, 60);  /* its position */
    }
    put_gif_packet(92, 1, 1); /* kicked by the effects at 0x5DA and 0x5FB */
    put_floats(169, 0, 1);    /* morph weights */
    put_floats(170, 0, 1);
}

/* 40: x the effects (the ripple 1-3, 0x100, 0x200, and 0x10-0x30), y the morph targets, z the morphed qwords a
   vertex, w the bones (0-3) and the transform's bits (4, 8); 42: x the unpack mode, y the point lights, z the pass */
static void put_modes(uint32_t pc, int known, int unpack_mode, int lights, int morph_targets, int morph_qwords) {
    static const uint32_t effects[] = {0, 0, 0, 1, 2, 3, 0x100, 0x200, 0x10, 0x20, 0x30, 0x11, 0x23, 0x110, 0x220};
    uint32_t effect = effects[random_u32() % (known ? 6 : sizeof(effects) / sizeof(effects[0]))];
    uint32_t transform = !known && one_in(4) ? 0u : one_in(2) ? 4u : 8u;
    uint32_t pass = pc == ENTRY_CLIP && !known && one_in(8) ? (uint32_t)random_int(1, 2) : 0u;

    put_words(40, effect | (known ? 0 : random_u32() & 0xFFFF0000u), (uint32_t)morph_targets, (uint32_t)morph_qwords,
              transform | (uint32_t)random_int(0, 3));
    put_words(42, (uint32_t)unpack_mode, (uint32_t)lights, pass, 0);
}

/* ---- Runs ------------------------------------------------------------------------------------- */
/* A batch of n vertices at top: a GIF tag, then position (ints, or floats for unpack mode 0; w: matrix index,
   sometimes ADC), normal, ST and colour (ints); then the morph targets' qwords */
static void put_batch(uint32_t pc, uint32_t top, int n, int unpack_mode, int morph_targets, int morph_qwords) {
    int k, reach = unpack_mode == 2 ? 16 * 150 : 150; /* ITOF4 or ITOF0 */

    put_words(top, 0x8000u | (uint32_t)n, 0x30000000u, 0x412u, 0);
    put_words(top + 1, random_u32(), random_u32(), random_u32(), random_u32());
    for (k = 0; k < n + 2; k++) {
        uint32_t at = top + 2 + 4 * (uint32_t)k;
        uint32_t w = (uint32_t)random_int(0, 3) | (one_in(8) ? 0x8000u : 0);

        if (unpack_mode == 0 && pc != ENTRY_NOCLIP) {
            put_words(at, random_float(-150, 150), random_float(-150, 150), random_float(-150, 150), w);
            put_floats(at + 1, -1, 1);
            put_words(at + 2, random_float(0, 1), random_float(0, 1), float_bits(1), 0);
            put_floats(at + 3, 0, 255);
            continue;
        }
        put_words(at, (uint32_t)random_int(-reach, reach), (uint32_t)random_int(-reach, reach),
                  (uint32_t)random_int(-reach, reach), w);
        put_ints(at + 1, -4096, 4096);
        put_words(at + 2, (uint32_t)random_int(0, 4096), (uint32_t)random_int(0, 4096), 4096, 0);
        put_ints(at + 3, 0, 255);
    }
    for (k = 0; k < n * morph_qwords * morph_targets; k++) {
        put_ints(top + 2 + 4 * (uint32_t)n + (uint32_t)k, -reach, reach);
    }
    /* 0x372 clips when the batch says so (TOP+130.x = 1.0), as the game's data can */
    put_words(top + 130, one_in(2) ? float_bits(1.0f) : 0, 0, 0, 0);
}

/* known: only the modes the game was seen to use with --native-draw (vu1_mesh.c's mode_drawn_native) */
static void run_mesh(uint32_t pc, int known) {
    uint32_t top = one_in(2) ? 0x204 : 0xC0;
    int unpack_mode = random_int(pc == ENTRY_NOCLIP || known ? 1 : 0, 2), lights = random_int(0, 3);
    int n = random_int(3, 31);
    int morph_targets = !known && one_in(3) ? random_int(1, 7) : 0, morph_qwords = morph_targets ? random_int(1, 3) : 0;

    if (morph_targets) {
        n = random_int(3, 8);
    }
    put_fixed();
    put_modes(pc, known, unpack_mode, lights, morph_targets, morph_qwords);
    /* the light map pass's strip tag (NLOOP n, three registers) and its registers */
    put_words(166, 0x8000u | (uint32_t)n, 0x30000000u | (random_u32() & 0x03FFC000u), 0x412u, 0);
    put_words(167, random_u32(), random_u32(), random_u32(), random_u32());
    put_batch(pc, top, n, unpack_mode, morph_targets, morph_qwords);
    mesh_top = top; /* (for check_mesh, during the run) */
    port_vu1_start(pc, top, 0);
}

static void run_setup(void) {
    put_fixed();
    put_words(40, random_u32(), random_u32(), random_u32(), (random_u32() & ~3u) | (uint32_t)random_int(0, 3));
    put_words(42, random_u32(), (uint32_t)random_int(0, 4), random_u32(), random_u32());
    port_vu1_start(ENTRY_SETUP, 0, 0);
}

/* Particles at first (three qwords: position, its four corners' S T, size and flags) after a GIF tag at tag,
   the offset before it */
static void run_billboard(uint32_t pc) {
    uint32_t top = (uint32_t)random_int(0xC0, 0x380), tag = pc == ENTRY_BILLBOARD ? top + 1 : top;
    int k, n = random_int(1, 5);

    put_fixed();
    put_words(top, 0, 0, one_in(2) ? float_bits(200) : 0, 0);
    put_words(tag, 0x8000u | (uint32_t)n, 0xA0000000u | (random_u32() & 0x03FFC000u), 0x434343E0u, 0x43u);
    for (k = 0; k < n; k++) {
        uint32_t at = tag + 1 + 3 * (uint32_t)k;
        uint32_t flags = (one_in(5) ? 0 : 0x800u) | (one_in(2) ? 0x1000u : 0) | (random_u32() & 0x7F7u);

        put_words(at, random_float(-60, 60), random_float(-60, 60), random_float(-60, 60), random_float(-1, 1));
        put_floats(at + 1, 0, 1);
        put_words(at + 2, random_float(0, 20), random_float(0, 20), random_float(0, 255), flags);
    }
    port_vu1_start(pc, top, 0);
}

/* Triangles from TOP (three qwords: 12.4 positions, w the bone), the packet's two buffers at TOP + 0x121 and
   TOP + 0x132 (a GIF tag, the triangle count less one in the second qword's x, then the colours and centre) */
static void run_screen_model(void) {
    uint32_t top = (uint32_t)random_int(0xC0, 0x2B0), buffer = top + 0x121;
    int k, triangles = random_int(1, 30);

    put_fixed();
    put_perspective(4);
    put_words(40, random_u32(), random_u32(), random_u32(), random_u32());
    for (k = 0; k < 3 * triangles; k++) {
        put_words(top + (uint32_t)k, (uint32_t)random_int(-2400, 2400), (uint32_t)random_int(-2400, 2400),
                  (uint32_t)random_int(-2400, 2400), (uint32_t)random_int(0, 3));
    }
    for (k = 0; k < 2; k++) {
        put_gif_packet(buffer + 0x11 * (uint32_t)k, 1, 0);
    }
    put_words(buffer + 1, (uint32_t)(triangles - 1), 0, 0, 0);
    put_floats(buffer + 2, -1, 1);
    put_floats(buffer + 4, 0.5f, 1.5f);
    if (one_in(3)) {
        put_words(buffer + 16, plain_float(-600, 600), plain_float(-600, 600), plain_float(-600, 600), 0); /* far */
    } else {
        put_floats(buffer + 16, -40, 40);
    }
    put_ints(buffer + 3, 0, 255);
    put_ints(buffer + 5, 0, 255);
    port_vu1_start(ENTRY_SCREEN_MODEL, top, 0);
}

static void run_prim(void) {
    uint32_t top = (uint32_t)random_int(0, 0x3C0);

    put_gif_packet(top, (uint32_t)random_int(1, 4), (uint32_t)random_int(1, 4));
    port_vu1_start(ENTRY_PRIM, top, 0);
}

static void run_any(int kind) {
    switch (kind) {
    case 0: run_setup(); break;
    case 1: run_mesh(ENTRY_LIGHT_MAP, 0); break;
    case 2: run_mesh(ENTRY_CLIP, 0); break;
    case 3: run_mesh(ENTRY_NOCLIP, 0); break;
    case 4: run_billboard(ENTRY_BILLBOARD_UNUSED); break;
    case 5: run_billboard(ENTRY_BILLBOARD); break;
    case 6: run_screen_model(); break;
    default: run_prim(); break;
    }
}

#define KINDS 8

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
        /* (drawn whole in pictures between only, every one: a clipped triangle whose pieces the game's frame draws) */
        CHECK(((v->flags & PORT_GS_MESH_BETWEEN_ONLY) != 0) == ((v->flags & PORT_GS_MESH_CLIPPED) != 0));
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

/* VU1's registers (port_vu1_state's part of a save state, as bytes): kept (put 0) or put back (put 1) */
typedef struct {
    uint8_t bytes[4096];
    size_t size;
} VuRegisters;

typedef struct {
    PortStateIo io;
    VuRegisters *registers;
} RegistersIo;

static void registers_bytes(PortStateIo *io, void *bytes, size_t size) {
    RegistersIo *r = (RegistersIo *)io;

    if (r->registers->size + size > sizeof(r->registers->bytes)) {
        fprintf(stderr, "vu1_programs: VU1's registers are more than %zu bytes\n", sizeof(r->registers->bytes));
        failures++;
        return;
    }
    if (io->loading) {
        memcpy(bytes, r->registers->bytes + r->registers->size, size);
    } else {
        memcpy(r->registers->bytes + r->registers->size, bytes, size);
    }
    r->registers->size += size;
}

static void vu_registers(VuRegisters *registers, int put) {
    RegistersIo r = {{registers_bytes, put}, registers};

    registers->size = 0;
    port_vu1_state(&r.io);
}

int main(void) {
    int run;

    port_options.vu1 = PORT_VU1_CHECK;
    port_options.renderer = PORT_RENDERER_NONE;
    port_vif1_reset();
    port_vu1_reset();
    upload_program();
    data = port_vu1_data();
    for (run = 0; run < RUNS_EACH * KINDS; run++) {
        run_any(run % KINDS);
    }
    printf("vu1_programs: %llu runs compared, %llu differed, %llu left to the interpreter\n",
           (unsigned long long)port_vu1_check_runs, (unsigned long long)port_vu1_check_differ,
           (unsigned long long)port_vu1_interpreted);
    CHECK(port_vu1_check_runs == RUNS_EACH * KINDS); /* every run done in C */
    CHECK(port_vu1_check_differ == 0);
    CHECK(port_vu1_interpreted == 0);
    /* what each program kicks: the meshes' and billboards' the world on the screen (instant mouse look turns them),
       0x786's the 2D, the rest neither; nothing kicked is left marked after its run */
    CHECK(world_packets > 0 && kicks_now == PORT_GS_KICKS_OTHER);
    CHECK(vu1_programs_kicks(0x094) == PORT_GS_KICKS_WORLD && vu1_programs_kicks(0x096) == PORT_GS_KICKS_WORLD);
    CHECK(vu1_programs_kicks(0x372) == PORT_GS_KICKS_WORLD && vu1_programs_kicks(0x4EE) == PORT_GS_KICKS_WORLD);
    CHECK(vu1_programs_kicks(0x786) == PORT_GS_KICKS_2D);
    CHECK(vu1_programs_kicks(0x678) == PORT_GS_KICKS_OTHER && vu1_programs_kicks(0x123) == PORT_GS_KICKS_OTHER);

#if defined(__x86_64__) || defined(__i386__)
    /* a run leaves the caller's float mode as it found it: the game's fibers' (toward zero, FTZ, DAZ) with x87's
       the host's (to nearest), which fegetround reads */
    {
        uint32_t before = port_host_float_begin(); /* (x87's mode is the host's: as a fiber's) */

        __builtin_ia32_ldmxcsr(PORT_MXCSR_EE);
        run_prim();
        CHECK((__builtin_ia32_stmxcsr() & ~PORT_MXCSR_FLAGS) == PORT_MXCSR_EE);
        port_host_float_end(before);
    }
#endif

    port_options.vu1 = PORT_VU1_C;
    takes_meshes = 1;
    path1_packets = 0;
    for (run = 0; run < RUNS_EACH * 2; run++) {
        run_mesh(run % 3 ? ENTRY_NOCLIP : ENTRY_CLIP, 1);
    }
    printf("vu1_programs: --native-draw: %llu meshes (%llu vertices placed and checked), %llu clipper pieces, "
           "%llu PATH1 packets\n",
           meshes, mesh_vertices_checked, pieces, path1_packets);
    CHECK(meshes > RUNS_EACH);
    CHECK(mesh_vertices_checked > meshes * 5);
    CHECK(pieces > 0);
    CHECK(clipped_vertices > 0);
    CHECK(fog_hidden > 0); /* (the fog constants go up to 255: some vertices carry it into ADC) */
    CHECK(path1_packets == 0);

    /* 0x094 (the grass): both passes as meshes, the light map pass's S T from the normals; only its one-qword register
       packet goes down PATH1 */
    {
        unsigned long long meshes_before = meshes, checked_before = mesh_vertices_checked;

        for (run = 0; run < RUNS_EACH; run++) {
            run_mesh(ENTRY_LIGHT_MAP, 1);
        }
        printf("vu1_programs: --native-draw, 0x094: %llu meshes (%llu vertices checked), %llu PATH1 packets\n",
               meshes - meshes_before, mesh_vertices_checked - checked_before, path1_packets);
        CHECK(meshes - meshes_before > RUNS_EACH);
        CHECK(mesh_vertices_checked - checked_before > meshes - meshes_before); /* (most of these random batches clip) */
        CHECK(path1_packets == RUNS_EACH);
    }

    /* batches VU1 draws nothing of, lit for the pictures between: each run twice from the same inputs and the same
       VU1 (its registers and memory as before the first), without pictures between and with them; VU1's data memory,
       its registers, the meshes, the pieces and PATH1 come out the same (the lighting undone), the left-out batches
       as well, every vertex drawn in the pictures between only */
    {
        static uint8_t before_memory[0x4000], without[0x4000];
        static VuRegisters before_registers, without_registers, with_registers;
        int memory_differ = 0, registers_differ = 0, kicks_differ = 0;

        for (run = 0; run < RUNS_EACH * 4; run++) {
            const uint64_t inputs = rng_state;
            unsigned long long before[3] = {meshes, pieces, path1_packets}, made[3];

            vu_registers(&before_registers, 0);
            memcpy(before_memory, data, sizeof(before_memory));
            makes_pictures_between = 0;
            run_mesh(ENTRY_CLIP, 1);
            memcpy(without, data, sizeof(without));
            vu_registers(&without_registers, 0);
            made[0] = meshes - before[0], made[1] = pieces - before[1], made[2] = path1_packets - before[2];
            rng_state = inputs;
            vu_registers(&before_registers, 1);
            memcpy(data, before_memory, sizeof(before_memory));
            before[0] = meshes, before[1] = pieces, before[2] = path1_packets;
            makes_pictures_between = 1;
            run_mesh(ENTRY_CLIP, 1);
            vu_registers(&with_registers, 0);
            memory_differ += memcmp(without, data, sizeof(without)) != 0;
            registers_differ += memcmp(&without_registers, &with_registers, sizeof(with_registers)) != 0;
            kicks_differ += meshes - before[0] != made[0] || pieces - before[1] != made[1] ||
                            path1_packets - before[2] != made[2];
        }
        makes_pictures_between = 0;
        printf("vu1_programs: --native-draw, pictures between: %llu batches VU1 drew nothing of lit for them\n",
               left_out);
        CHECK(left_out > 0);
        CHECK(left_out_not_between_only == 0);
        CHECK(memory_differ == 0);
        CHECK(registers_differ == 0);
        CHECK(kicks_differ == 0);
    }
    return failures ? 1 : 0;
}
