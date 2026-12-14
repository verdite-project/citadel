/* The billboards' maths (port/platform/billboard_maths.c) against VU1's billboard program (MSCAL 0x4EE,
   port/platform/vu1_billboard.c), on made-up particles: each written into VU1's memory where Sfx_DrawBillboard sends
   it (the raise at TOP, the GIF tag at TOP + 1, the particle at TOP + 2, the camera at 0x00-0x0F), the program run,
   and the packet it kicks (or none) compared with port_billboard_place: each corner's place and depth to a sixteenth
   (and a little for the VU's float), its S T to a sixteenth of a texel, the colour and PRIM exactly, and whether it
   is drawn. The game's own particles are compared the same way while it runs (STA_SCENE_RECORD_CHECK=1). */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/billboard_maths.h"
#include "port/draw_record.h"
#include "port/gs_backend.h"
#include "port/host.h"
#include "port/platform.h"
#include "port/zones.h"

/* ---- What vu1.c and its programs need from the rest of the port ------------------------------------------------ */
PortOptions port_options;
static uint8_t vu_memory[0x10000];

void *ee_hw_ptr(uint32_t ee_address) {
    return (ee_address & 0xFFFF0000u) == 0x11000000u ? vu_memory + (ee_address & 0xFFFF) : NULL;
}

void port_gs_gif(int path, const void *bytes, size_t size) {
    (void)path;
    (void)bytes;
    (void)size;
}

void port_gs_kicks_from(PortGsKicks kicks) {
    (void)kicks;
}

int port_gs_takes_meshes(void) {
    return 0;
}

void port_gs_mesh(const PortGsMesh *mesh) {
    (void)mesh;
}

void port_gs_mesh_piece(const void *data, size_t bytes) {
    (void)data;
    (void)bytes;
}

int port_gs_makes_pictures_between(void) {
    return 0;
}

void port_gs_mesh_left_out(const PortGsMesh *mesh) {
    (void)mesh;
}

void port_gs_mesh_frame_piece(const void *data, size_t bytes) {
    (void)data;
    (void)bytes;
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

int port_draw_native_on(void) {
    return 0;
}

void port_draw_native_mark(uint32_t mark) {
    (void)mark;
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

/* ---- The record check's taps: the packet VU1 kicks, kept ------------------------------------------------------- */
static uint8_t kicked[11][16]; /* its GIF tag, then the particle's ten qwords */
static int was_kicked;

int port_draw_check_on(void) {
    return 1;
}

void port_draw_check_mark(uint32_t mark) {
    (void)mark;
}

void port_draw_check_run(uint32_t pc, const uint8_t *data, uint32_t top) {
    (void)pc;
    (void)data;
    (void)top;
}

void port_draw_check_strip(const uint8_t *data, uint32_t strip_at) {
    (void)data;
    (void)strip_at;
}

void port_draw_check_shadow(const uint8_t *data, PortDrawShadowKick kick) {
    (void)data;
    (void)kick;
}

void port_draw_check_billboard(const uint8_t *data, uint32_t packet_at) {
    for (uint32_t q = 0; q < 11; q++) {
        memcpy(kicked[q], data + (size_t)((packet_at + q) & 1023) * 16, 16);
    }
    was_kicked = 1;
}

static const uint32_t vu1_program[] = {
#include "vu1_program_words.inc"
};

static int failures;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond);               \
            failures++;                                                                            \
        }                                                                                          \
    } while (0)

#define SAMPLES 50000
#define TOP 0x100
#define ENTRY_BILLBOARDS 0x4EE

static uint8_t *data;

static void upload_program(void) {
    size_t pos = 0, words = sizeof(vu1_program) / sizeof(vu1_program[0]);

    while (pos + 4 <= words) {
        uint32_t tag = vu1_program[pos], qwc = tag & 0xFFFF, id = (tag >> 28) & 7;

        port_vif1_feed(&vu1_program[pos + 2], 2);
        port_vif1_feed(&vu1_program[pos + 4], (size_t)qwc * 4);
        pos += 4 + qwc * 4;
        if (id == 7) {
            break;
        }
    }
}

static void put(uint32_t qword, const void *bytes, size_t size) {
    memcpy(data + (size_t)qword * 16, bytes, size);
}

/* ---- Made-up particles ----------------------------------------------------------------------------------------- */
static uint32_t rng;

static uint32_t next(void) {
    rng = rng * 1664525u + 1013904223u;
    return rng >> 8;
}

static float between(float lo, float hi) {
    return lo + (hi - lo) * (float)(next() & 0xFFFF) / 65535.0f;
}

static void multiply(const PortDrawMatrix a, const PortDrawMatrix b, PortDrawMatrix out) {
    for (int c = 0; c < 4; c++) {
        for (int r = 0; r < 4; r++) {
            out[c][r] = a[0][r] * b[c][0] + a[1][r] * b[c][1] + a[2][r] * b[c][2] + a[3][r] * b[c][3];
        }
    }
}

/* a camera as the game's (gs_packet.c): the view (a turn about y and x and a move), the projection to the GS's
   screen (centre 2048, 1792 with the GS's offset, a depth that grows nearer), the clip test's (|x|, |y|, |z| <= w in
   view) and the projection again as the fourth */
static void make_camera(PortDrawMatrix camera[4]) {
    float yaw = between(-3.1f, 3.1f), pitch = between(-0.8f, 0.8f);
    float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    PortDrawMatrix view = {{cy, sp * sy, -cp * sy, 0}, {0, cp, sp, 0}, {sy, -sp * cy, cp * cy, 0}, {0, 0, 0, 1}};
    float focal = between(300.0f, 700.0f);
    PortDrawMatrix projection = {{focal, 0, 0, 0}, {0, focal * 0.875f, 0, 0}, {2048, 1792, 0, 1},
                                 {0, 0, between(1e6f, 2e7f), 0}};
    PortDrawMatrix clip = {{focal / 320.0f, 0, 0, 0}, {0, focal / 224.0f, 0, 0}, {0, 0, -1.001f, 1},
                           {0, 0, between(1.0f, 20.0f), 0}};

    for (int i = 0; i < 3; i++) {
        view[3][i] = between(-500.0f, 500.0f);
    }
    multiply(projection, view, camera[0]);
    multiply(clip, view, camera[1]);
    memcpy(camera[2], view, sizeof(camera[2]));
    memcpy(camera[3], projection, sizeof(camera[3]));
}

/* a particle placed about the view (in front of the eye, a third of them past an edge), in the world */
static PortDrawParticle make_particle(const PortDrawMatrix view) {
    PortDrawParticle p;
    uint32_t kinds[4] = {0x80808080u, 0x00402010u, 0xFF8080FFu, 0x40206090u};
    float depth = between(-50.0f, 3000.0f);
    float eye[3] = {between(-0.8f, 0.8f) * depth, between(-0.6f, 0.6f) * depth, depth};

    /* (the view is a turn and a move: back by the move, then the turn transposed) */
    for (int i = 0; i < 3; i++) {
        eye[i] -= view[3][i];
    }
    for (int i = 0; i < 3; i++) {
        p.place[i] = view[i][0] * eye[0] + view[i][1] * eye[1] + view[i][2] * eye[2];
    }
    p.cosine = between(-1.0f, 1.0f);
    for (int i = 0; i < 4; i++) {
        p.st[i] = between(0.0f, 255.0f);
    }
    p.size[0] = between(1.0f, 200.0f);
    p.size[1] = between(1.0f, 200.0f);
    p.colour = (next() & 3) == 0 ? kinds[next() & 3] : (next() << 8 | (next() & 0xFF));
    p.flags = (next() & 0x7F8u) | 4u | ((next() % 10) < 7 ? PORT_DRAW_PARTICLE_SHOWN : 0u) |
              ((next() & 1) ? PORT_DRAW_PARTICLE_ST_TURNED : 0u);
    return p;
}

/* ---- Running VU1 and comparing ---------------------------------------------------------------------------------- */
static unsigned long long particles, drawn, compared, differences, turned, behind_or_out;
static int shown;

static uint32_t word(const uint8_t q[16], int lane) {
    uint32_t w;

    memcpy(&w, q + (ptrdiff_t)lane * 4, 4);
    return w;
}

static void differs(uint32_t seed, const char *what, double vu, double maths) {
    differences++;
    if (shown++ < 12) {
        fprintf(stderr, "sample %u: %s VU1 %.7g, maths %.7g\n", seed, what, vu, maths);
    }
}

static int near_enough(double vu, double maths, double units, double part) {
    return fabs(vu - maths) <= units + part * fabs(maths);
}

static void compare(uint32_t seed, const PortBillboardPlaced *m) {
    compared++;
    if ((word(kicked[1], 0) & 0x7FFu) != m->prim) { /* (the GS's 11 bits: VU1 sends the flags' too) */
        differs(seed, "PRIM", word(kicked[1], 0), m->prim);
        return;
    }
    if (word(kicked[2], 0) != m->colour || word(kicked[2], 2) != 1) {
        differs(seed, "colour", word(kicked[2], 0), m->colour);
        return;
    }
    for (int k = 0; k < 4; k++) {
        const uint8_t *uv = kicked[3 + 2 * k], *xyz = kicked[4 + 2 * k];
        const PortBillboardCorner *c = &m->corners[k];
        double maths[5] = {c->x * 16.0, c->y * 16.0, c->z * 16.0, c->u * 16.0, c->v * 16.0};
        double vu[5] = {(int32_t)word(xyz, 0), (int32_t)word(xyz, 1), (int32_t)word(xyz, 2), (int32_t)word(uv, 0),
                        (int32_t)word(uv, 1)};
        static const char *const names[5] = {"x", "y", "z", "u", "v"};

        for (int lane = 0; lane < 5; lane++) {
            if (!near_enough(vu[lane], maths[lane], 2.0, 2e-5)) { /* (draw_record_check.c's) */
                char what[32];

                snprintf(what, sizeof(what), "corner %d %s", k, names[lane]);
                differs(seed, what, vu[lane], maths[lane]);
                return;
            }
        }
    }
}

static void check_sample(uint32_t seed) {
    PortDrawMatrix camera[4];
    PortDrawParticle p;
    PortBillboardPlaced m;
    float raise[4] = {0, 0, (next() & 1) ? 200.0f : 0.0f, 0};
    uint32_t tag[4] = {0x8001u, 0xA0000000u, 0x434343E0u, 0x43u};

    make_camera(camera);
    p = make_particle(camera[2]);
    put(0x00, camera, sizeof(camera));
    put(TOP, raise, sizeof(raise));
    put(TOP + 1, tag, sizeof(tag));
    put(TOP + 2, &p, sizeof(p));
    was_kicked = 0;
    port_vu1_start(ENTRY_BILLBOARDS, TOP, 0);
    m = port_billboard_place((const PortDrawMatrix *)camera, raise[2], &p);
    particles++;
    turned += (p.flags & PORT_DRAW_PARTICLE_ST_TURNED) != 0;
    behind_or_out += (p.flags & PORT_DRAW_PARTICLE_SHOWN) && !m.drawn;
    if (was_kicked != m.drawn) {
        differs(seed, "drawn", was_kicked, m.drawn);
        return;
    }
    if (m.drawn) {
        drawn++;
        compare(seed, &m);
    }
}

int main(void) {
    port_options.vu1 = PORT_VU1_C;
    port_options.renderer = PORT_RENDERER_NONE;
    port_vif1_reset();
    port_vu1_reset();
    upload_program();
    data = port_vu1_data();
    rng = 12345u;
    for (uint32_t seed = 1; seed <= SAMPLES; seed++) {
        check_sample(seed);
    }
    printf("billboard_maths: %llu particles, %llu drawn and compared with VU1's packet (%llu), %llu unlike; %llu "
           "turned over, %llu shown but outside the view\n",
           particles, drawn, compared, differences, turned, behind_or_out);
    CHECK(differences == 0);
    CHECK(drawn > SAMPLES / 10 && behind_or_out > SAMPLES / 10);
    if (failures != 0) {
        fprintf(stderr, "billboard_maths: %d failures\n", failures);
        return 1;
    }
    printf("billboard_maths: ok\n");
    return 0;
}
