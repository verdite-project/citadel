/* The shadows' maths (port/platform/shadow_maths.c) against VU1's shadow program (MSCAL 0x678,
   port/platform/vu1_screen_model.c), on made-up models: each run's triangles written at TOP, its bones at 0x18 on, the
   camera at 0x00-0x0F and ScreenFx_DrawSprite's constants in the packet after TOP + 0x121, the program run, and each
   triangle's kicked packet (or none) compared with port_shadow_place: the strip's points and depth to a sixteenth
   (and a little for the VU's float), each volume triangle's sign exactly, and whether it is drawn (edge-on triangles
   apart). The game's own shadows are compared the same way while it runs (STA_SCENE_RECORD_CHECK=1). */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/draw_record.h"
#include "port/shadow_maths.h"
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

/* ---- The record check's taps: the packets VU1 kicks, kept ------------------------------------------------------ */
#define TRIANGLES 8
#define PACKET_QWORDS 17
static uint8_t kicked[TRIANGLES][PACKET_QWORDS][16];
static int was_kicked[TRIANGLES];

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
    if (kick.triangle >= TRIANGLES) {
        return;
    }
    for (uint32_t q = 0; q < PACKET_QWORDS; q++) {
        memcpy(kicked[kick.triangle][q], data + (size_t)((kick.packet_at + q) & 1023) * 16, 16);
    }
    was_kicked[kick.triangle] = 1;
}

void port_draw_check_billboard(const uint8_t *data, uint32_t packet_at) {
    (void)data;
    (void)packet_at;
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

#define RUNS 20000
#define TOP 0x100
#define PACKET (TOP + 0x121)
#define ENTRY_SHADOW 0x678
#define EDGE_ON 1e-4f /* (draw_record_check.c's) */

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

/* ---- Made-up models -------------------------------------------------------------------------------------------- */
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

/* a turn about y and x */
static void turn(float yaw, float pitch, PortDrawMatrix out) {
    float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    PortDrawMatrix m = {{cy, sp * sy, -cp * sy, 0}, {0, cp, sp, 0}, {sy, -sp * cy, cp * cy, 0}, {0, 0, 0, 1}};

    memcpy(out, m, sizeof(m));
}

/* a camera as the game's: its second matrix world to clip space (|x|, |y|, |z| <= w in view, z from -w at the near
   depth to w at the far), its third clip space to the GS's screen (centre 2048, 1792 with the GS's offset, a depth
   that grows nearer); the first and fourth unused by the program */
static void make_camera(PortDrawMatrix camera[4], PortDrawMatrix view) {
    float focal = between(300.0f, 700.0f), near = between(1.0f, 20.0f), far = between(3000.0f, 30000.0f);
    PortDrawMatrix clip = {{focal / 320.0f, 0, 0, 0}, {0, focal / 224.0f, 0, 0}, {0, 0, (far + near) / (far - near), 1},
                           {0, 0, -2.0f * far * near / (far - near), 0}};
    PortDrawMatrix screen = {{320.0f, 0, 0, 0}, {0, 224.0f, 0, 0}, {0, 0, between(1e3f, 1e5f), 0},
                             {2048.0f, 1792.0f, between(1e5f, 1e6f), 1}};

    turn(between(-3.1f, 3.1f), between(-0.8f, 0.8f), view);
    for (int i = 0; i < 3; i++) {
        view[3][i] = between(-500.0f, 500.0f);
    }
    memset(camera, 0, 4 * sizeof(camera[0]));
    multiply(clip, view, camera[1]);
    memcpy(camera[2], screen, sizeof(screen));
}

/* a bone: a turn, and a move to a place about the view (in front of the eye, some past an edge or behind) */
static void make_bone(const PortDrawMatrix view, PortDrawMatrix bone) {
    float depth = between(-100.0f, 2500.0f);
    float eye[3] = {between(-0.9f, 0.9f) * depth, between(-0.7f, 0.7f) * depth, depth};

    turn(between(-3.1f, 3.1f), between(-1.5f, 1.5f), bone);
    for (int i = 0; i < 3; i++) {
        eye[i] -= view[3][i];
    }
    for (int i = 0; i < 3; i++) {
        bone[3][i] = view[i][0] * eye[0] + view[i][1] * eye[1] + view[i][2] * eye[2];
    }
}

static void make_triangle(PortDrawShadowTriangle *t) {
    float reach = between(2.0f, 150.0f);
    int32_t bone = (int32_t)(next() & 3);

    for (int k = 0; k < 3; k++) {
        for (int i = 0; i < 3; i++) {
            t->corners[k][i] = (int32_t)(between(-reach, reach) * 16.0f);
        }
        t->corners[k][3] = (next() & 7) == 0 ? (int32_t)(next() & 3) : bone; /* (some skinned across bones) */
    }
}

static void make_shadow(PortDrawShadow *s) {
    float yaw = between(-3.1f, 3.1f), pitch = between(-1.5f, 1.5f), reach = between(20.0f, 3000.0f);
    float dir[3] = {cosf(pitch) * sinf(yaw), sinf(pitch), cosf(pitch) * cosf(yaw)};

    memset(s, 0, sizeof(*s));
    s->triangle_count = TRIANGLES;
    for (int i = 0; i < 3; i++) {
        s->light[i] = dir[i] * reach;
    }
    s->light[3] = reach;
    s->centre[0] = 1728.0f;
    s->centre[1] = 1824.0f;
    s->scale[0] = 256.0f / 640.0f;
    s->scale[1] = 256.0f / 448.0f;
}

/* ---- Running VU1 and comparing ---------------------------------------------------------------------------------- */
static unsigned long long triangles, drawn, differences, edge_on, subtracting, slivers, kinds[2];
static int shown;

static int32_t word(const uint8_t q[16], int lane) {
    int32_t w;

    memcpy(&w, q + (ptrdiff_t)lane * 4, 4);
    return w;
}

static void differs(uint32_t run, int triangle, const char *what, double vu, double maths) {
    differences++;
    if (shown++ < 12) {
        fprintf(stderr, "run %u triangle %d: %s VU1 %.7g, maths %.7g\n", run, triangle, what, vu, maths);
    }
}

/* a volume triangle no wider than the points' tolerance (2 sixteenths), from VU1's points: its sign draws nothing
   either way (a far end clipped onto the screen's edge, VU1's float a sixteenth inside it) */
static int sliver(const uint8_t *a, const uint8_t *b, const uint8_t *c) {
    double ab[2] = {(double)word(b, 0) - word(a, 0), (double)word(b, 1) - word(a, 1)};
    double ac[2] = {(double)word(c, 0) - word(a, 0), (double)word(c, 1) - word(a, 1)};
    double bc[2] = {ac[0] - ab[0], ac[1] - ab[1]};
    double longest = fmax(hypot(ab[0], ab[1]), fmax(hypot(ac[0], ac[1]), hypot(bc[0], bc[1])));

    return longest == 0.0 || fabs(ab[0] * ac[1] - ab[1] * ac[0]) / longest <= 2.0;
}

/* each PRMODE VU1 writes: where in the packet, the volume triangle it signs (bit t of PortShadowPlaced.subtracts:
   a side's two triangles share one) and the strip's three points whose turn decides it (B C A a B b C c a b) */
static const struct {
    int qword, triangle, points[3];
} signs[6] = {{3, 0, {0, 1, 2}}, {5, 1, {1, 7, 2}}, {7, 2, {2, 3, 4}}, {10, 4, {4, 5, 6}}, {13, 6, {1, 7, 2}},
              {15, 7, {7, 8, 9}}};

static void compare(uint32_t run, int t, const PortShadowPlaced *m) {
    static const int point_at[PORT_SHADOW_STRIP] = {1, 2, 4, 6, 8, 9, 11, 12, 14, 16};

    for (int k = 0; k < PORT_SHADOW_STRIP; k++) {
        const uint8_t *q = kicked[t][point_at[k]];
        double maths[3] = {m->strip[k].x * 16.0, m->strip[k].y * 16.0, m->strip[k].z * 16.0};

        for (int lane = 0; lane < 3; lane++) {
            double vu = word(q, lane);

            if (fabs(vu - maths[lane]) > 2.0 + 2e-5 * fabs(maths[lane])) { /* (draw_record_check.c's) */
                differs(run, t, lane == 2 ? "a point's depth" : "a point's place", vu, maths[lane]);
                return;
            }
        }
    }
    for (int i = 0; i < 6; i++) {
        const int *p = signs[i].points;
        int vu = word(kicked[t][signs[i].qword], 0) == 0x240, maths = (int)((m->subtracts >> signs[i].triangle) & 1u);

        kinds[maths]++;
        if (vu != maths && sliver(kicked[t][point_at[p[0]]], kicked[t][point_at[p[1]]], kicked[t][point_at[p[2]]])) {
            slivers++;
        } else if (vu != maths) {
            differs(run, t, "a volume triangle's sign", vu, maths);
            return;
        }
    }
}

static void check_run(uint32_t run) {
    PortDrawMatrix camera[4], view, bones[4];
    PortDrawShadowTriangle tris[TRIANGLES];
    PortDrawShadow shadow;
    PortShadowSetting setting = {(const PortDrawMatrix *)camera, (const PortDrawMatrix *)bones, &shadow};
    uint32_t count[4] = {TRIANGLES - 1, 0x11, 0, 0};
    uint32_t subtract[4] = {0x240, 0, 0x1B, 0}, add[4] = {0x40, 0, 0x1B, 0};
    float centre[4] = {1728.0f, 1824.0f, 0, 0}, scale[4];

    make_camera(camera, view);
    for (int b = 0; b < 4; b++) {
        make_bone(view, bones[b]);
    }
    make_shadow(&shadow);
    for (int t = 0; t < TRIANGLES; t++) {
        make_triangle(&tris[t]);
    }
    scale[0] = shadow.scale[0];
    scale[1] = shadow.scale[1];
    scale[2] = scale[3] = 1.0f;
    put(0x00, camera, sizeof(camera));
    put(0x18, bones, sizeof(bones));
    put(TOP, tris, sizeof(tris));
    put(PACKET + 1, count, sizeof(count));
    put(PACKET + 2, centre, sizeof(centre));
    put(PACKET + 3, subtract, sizeof(subtract));
    put(PACKET + 4, scale, sizeof(scale));
    put(PACKET + 5, add, sizeof(add));
    put(PACKET + 16, shadow.light, sizeof(shadow.light));
    memset(was_kicked, 0, sizeof(was_kicked));
    port_vu1_start(ENTRY_SHADOW, TOP, 0);
    for (int t = 0; t < TRIANGLES; t++) {
        PortShadowPlaced m = port_shadow_place(&setting, &tris[t]);

        triangles++;
        if (was_kicked[t] != m.drawn) {
            if (fabsf(m.facing) < EDGE_ON) {
                edge_on++;
            } else {
                differs(run, t, "drawn", was_kicked[t], m.drawn);
            }
            continue;
        }
        if (m.drawn) {
            drawn++;
            compare(run, t, &m);
        }
    }
}

int main(void) {
    port_options.vu1 = PORT_VU1_C;
    port_options.renderer = PORT_RENDERER_NONE;
    port_vif1_reset();
    port_vu1_reset();
    upload_program();
    data = port_vu1_data();
    rng = 4321u;
    for (uint32_t run = 1; run <= RUNS; run++) {
        check_run(run);
    }
    subtracting = kinds[1];
    printf("shadow_maths: %llu triangles, %llu drawn and compared with VU1's packets, %llu unlike, %llu edge-on drawn "
           "by one only; of the sides and caps %llu add, %llu subtract, %llu slivers signed otherwise\n",
           triangles, drawn, differences, edge_on, kinds[0], subtracting, slivers);
    CHECK(differences == 0);
    CHECK(drawn > triangles / 10 && drawn < triangles / 2 && kinds[0] > 0 && kinds[1] > 0);
    if (failures != 0) {
        fprintf(stderr, "shadow_maths: %d failures\n", failures);
        return 1;
    }
    printf("shadow_maths: ok\n");
    return 0;
}
