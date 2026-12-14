/* The draw records' maths (port/platform/model_maths.c) against VU1's mesh programs (port/platform/vu1_mesh.c), on
   made-up draws in every mode the programs have (port/include/port/model_samples.h): each sample's record and state
   written into VU1's memory where the game sends them, its block sent through VIF1 as the game's DMA sends it, the
   set-up (0x000) and the batch's program run, and each strip VU1 is about to kick compared vertex by vertex with
   port_model_place over the block's conversion (port_model_vertices): the place on the screen to a sixteenth, S/Q,
   T/Q and Q, the colours (within VU1's truncation), the fog's F, and which triangles are drawn.

   The game's own draws are compared the same way while it runs (STA_SCENE_RECORD_CHECK=1); this covers the modes it
   was not seen to use: morphs, S T from the screen (flat and waved), the positions' wave, files in floats. */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/draw_record.h"
#include "port/gs_backend.h"
#include "port/host.h"
#include "port/model_maths.h"
#include "port/model_samples.h"
#include "port/model_vertices.h"
#include "port/platform.h"
#include "port/zones.h"

/* ---- What vu1.c, vu1_mesh.c and vif1.c need from the rest of the port ------------------------------------- */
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

/* ---- The record check's taps: the strips VU1 kicks, kept for the comparison ------------------------------- */
#define STRIPS_KEPT 2
typedef struct Strip {
    uint8_t qwords[1 + 3 * 31][16];
    int light_mapped;
} Strip;
static Strip strips[STRIPS_KEPT];
static int strip_count;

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

void port_draw_check_shadow(const uint8_t *data, PortDrawShadowKick kick) {
    (void)data;
    (void)kick;
}

void port_draw_check_billboard(const uint8_t *data, uint32_t packet_at) {
    (void)data;
    (void)packet_at;
}

void port_draw_check_strip(const uint8_t *data, uint32_t strip_at) {
    uint32_t z;

    if (strip_count >= STRIPS_KEPT) {
        return;
    }
    for (uint32_t q = 0; q < 1 + 3 * 31; q++) {
        memcpy(strips[strip_count].qwords[q], data + (size_t)((strip_at + q) & 1023) * 16, 16);
    }
    memcpy(&z, data + (size_t)42 * 16 + 8, 4);
    strips[strip_count].light_mapped = z == 2;
    strip_count++;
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

#define SAMPLES 20000
#define TOP 0xC0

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

static void put_words(uint32_t qword, uint32_t x, uint32_t y, uint32_t z, uint32_t w) {
    uint32_t v[4] = {x, y, z, w};

    put(qword, v, 16);
}

/* the record and the chain's state where the game sends them (draw_record_check.c's map) */
static void put_record(const PortModelSample *s) {
    const PortDrawRecord *r = &s->record;
    uint32_t effects = r->ripple | r->position_wave << 4 |
                       (r->screen_st == PORT_SCREEN_ST_FLAT    ? 0x200u
                        : r->screen_st == PORT_SCREEN_ST_WAVED ? 0x100u
                                                               : 0u);
    float weights[8] = {0};

    put(0x00, s->camera, sizeof(s->camera));
    put(0x10, s->view, sizeof(s->view));
    put(0x18, r->bones, r->bone_count * sizeof(r->bones[0]));
    put_words(0x28, effects, r->morph_count, r->morph_mode,
              (r->bone_count - 1) | ((r->flags & PORT_DRAW_CLIP_TEST) ? 8u : 0u));
    put(0x29, r->default_light, 16);
    put_words(0x2A, (uint32_t)r->vertex_format, r->point_light_count, 0, 0);
    put(0x2B, &r->lights, sizeof(r->lights));
    if (r->morph_count != 0) {
        memcpy(weights, r->morph_weights, (r->morph_count + 1) * sizeof(float));
    }
    put(0x38, weights, sizeof(weights));
    for (uint32_t i = 0; i < r->point_light_count; i++) {
        put(0x3C + 2 * i, &s->point_lights[i], sizeof(s->point_lights[i]));
    }
    put(0x54, s->batch.material, (size_t)s->batch.material_rows * 16);
    if (s->batch.material_rows < 4) {
        put(0x56, s->effect_colour, 16);
    }
    put(0x59, &s->fog, sizeof(s->fog));
    put(0x5B, s->waves.ripple, 16);
    put_words(0x5C, 0x8000u, 0, 0, 0); /* (the packet the effects at 0x5DA and 0x5FB kick: empty) */
    put(0x5E, s->waves.position, 16);
    put_words(0xA6, 0x8000u | s->batch.vertex_count, 0x30000000u, 0x412u, 0); /* the light map pass's tag */
}

static uint32_t pc_of(PortDrawPass pass) {
    return pass == PORT_PASS_INSIDE ? 0x372 : pass == PORT_PASS_LIGHT_MAP ? 0x094 : 0x096;
}

/* the batch: its GIF tag at TOP, its block through VIF1 to TOP + 2 (BASE and OFFSET make TOPS TOP), MSCAL */
static void run_batch(const PortModelSample *s) {
    uint32_t codes[2] = {0x03000000u | TOP, 0x02000000u};
    uint32_t mscal = 0x14000000u | pc_of(s->batch.pass);

    put_words(TOP, 0x8000u | s->batch.vertex_count, 0x30000000u, 0x412u, 0);
    put_words(TOP + 1, 0, 0, 0, 0);
    port_vif1_feed(codes, 2);
    port_vif1_feed(s->block, (size_t)s->batch.vertex_qwords * 4);
    port_vif1_feed(&mscal, 1);
}

/* ---- Comparing (draw_record_check.c's tolerances) ----------------------------------------------------------- */
static unsigned long long vertices_compared, vertex_differences, fog_edges;
static int shown;

static int near_enough(double vu, double maths, double units, double part) {
    return fabs(vu - maths) <= units + part * fabs(maths);
}

static uint32_t word(const uint8_t q[16], int lane) {
    uint32_t w;

    memcpy(&w, q + (ptrdiff_t)lane * 4, 4);
    return w;
}

static float word_float(const uint8_t q[16], int lane) {
    float f;

    memcpy(&f, q + (ptrdiff_t)lane * 4, 4);
    return f;
}

static void differs(const PortModelSample *s, uint32_t seed, uint32_t vertex, const char *what, double vu,
                    double maths) {
    const PortDrawRecord *r = &s->record;

    vertex_differences++;
    if (shown++ < 12) {
        fprintf(stderr,
                "sample %u vertex %u: %s VU1 %.7g, maths %.7g (pass %d format %d bones %u clip %u morphs %u/%u ripple "
                "%u screen %d wave %u)\n",
                seed, vertex, what, vu, maths, (int)s->batch.pass, r->vertex_format, r->bone_count, r->flags,
                r->morph_count, r->morph_mode, r->ripple, r->screen_st, r->position_wave);
    }
}

/* 1 when VU1's fixed-point fog is within a unit of turning bit 14 over: VU1's rounding and the host's may differ by
   one there, and that one is the difference between drawn and not, F 255 and 0 */
static int fog_on_edge(uint32_t vu_w) {
    uint32_t low = (vu_w >> 1) & 0x3FFFu;

    return low <= 1 || low >= 0x3FFE;
}

/* the slack on the place, in parts of it: with the positions' wave, a vertex whose wave lands on VU1's step of 1/32768
   (wave_at) on one side and the host's on the other moves by the step */
static double place_part_for(const PortModelSample *s) {
    return s->record.position_wave != 0 ? 1e-4 : 1e-5;
}

static void compare_vertex(const PortModelSample *s, uint32_t seed, uint32_t i, const PortModelPlaced *p,
                           const uint8_t (*q)[16], PortModelPass pass) {
    const uint8_t *st = q[0], *rgba = q[1], *xyzf = q[2];
    uint32_t w = word(xyzf, 3), vu_fog = (w >> 4) & 0xFF;
    double q_maths = 1.0 / p->screen[3];
    int not_drawn = (p->flags & (PORT_PLACED_NO_KICK | PORT_PLACED_FOGGED_OUT)) != 0;

    vertices_compared++;
    for (int lane = 0; lane < 3; lane++) {
        double vu = (double)(int32_t)word(xyzf, lane), maths = (double)p->screen[lane] * q_maths * 16.0;

        if (!near_enough(vu, maths, 1.0, place_part_for(s))) {
            differs(s, seed, i, lane < 2 ? "place" : "depth", vu, maths);
            return;
        }
    }
    {
        double vu_q = word_float(st, 2), maths_q = p->stq[2] * q_maths;

        if (!near_enough(vu_q, maths_q, 0.0, 1e-4)) {
            differs(s, seed, i, "Q", vu_q, maths_q);
            return;
        }
        for (int lane = 0; lane < 2; lane++) {
            double vu = word_float(st, lane) / vu_q, maths = p->stq[lane] / p->stq[2];

            if (!near_enough(vu, maths, 1e-4, 1e-4)) {
                differs(s, seed, i, lane == 0 ? "S/Q" : "T/Q", vu, maths);
                return;
            }
        }
    }
    for (int lane = 0; lane < 4; lane++) {
        double vu = (double)(int32_t)word(rgba, lane), maths = p->colour[lane];
        double units = pass == PORT_MODEL_LIGHT_MAPPED && lane == 3 ? 2.0 : 1.0;

        if (!(vu >= floor(maths) - units && vu <= floor(maths) + units)) {
            differs(s, seed, i, "colour", vu, maths);
            return;
        }
    }
    if (!(p->flags & PORT_PLACED_FOGGED_OUT) && fabs((double)vu_fog - p->fog) > 1.0 &&
        fabs((double)vu_fog - p->fog) < 255.0) {
        if (fog_on_edge(w)) {
            fog_edges++;
            return;
        }
        differs(s, seed, i, "fog F", vu_fog, p->fog);
        return;
    }
    if (not_drawn ? !(w & 0x8000u) : (w & 0x8000u) && !(w & 0x4000u)) {
        if (fog_on_edge(w)) {
            fog_edges++;
            return;
        }
        differs(s, seed, i, "drawn", (double)(w & 0xC000u), (double)p->flags);
    }
}

/* ---- What was covered -------------------------------------------------------------------------------------- */
static unsigned long long covered_formats[3], covered_passes[3], covered_morphs, covered_eight_weights,
    covered_ripple, covered_screen_st, covered_screen_st_waved, covered_position_wave, covered_point_lights,
    covered_bones[PORT_DRAW_BONES + 1], covered_no_clip_test, covered_fogged_out, covered_no_kick, covered_effect;

static void cover(const PortModelSample *s, const PortModelPlaced *placed, uint32_t count) {
    const PortDrawRecord *r = &s->record;

    covered_formats[r->vertex_format]++;
    covered_passes[s->batch.pass]++;
    covered_morphs += r->morph_count != 0;
    covered_eight_weights += (r->morph_count & 4) != 0;
    covered_ripple += r->ripple != 0;
    covered_screen_st += r->screen_st == PORT_SCREEN_ST_FLAT;
    covered_screen_st_waved += r->screen_st == PORT_SCREEN_ST_WAVED;
    covered_position_wave += r->position_wave != 0;
    covered_point_lights += r->point_light_count != 0;
    covered_bones[r->bone_count]++;
    covered_no_clip_test += !(r->flags & PORT_DRAW_CLIP_TEST) && s->batch.pass != PORT_PASS_INSIDE;
    covered_effect += s->batch.material_rows < 4;
    for (uint32_t i = 0; i < count; i++) {
        covered_fogged_out += (placed[i].flags & PORT_PLACED_FOGGED_OUT) != 0;
        covered_no_kick += (placed[i].flags & PORT_PLACED_NO_KICK) != 0;
    }
}

static unsigned long long strips_compared, strips_missing;

static void check_sample(uint32_t seed) {
    PortModelSample s = port_model_sample(seed);
    PortModelState state = port_model_sample_state(&s);
    PortModelSetup setup = port_model_setup(&state);
    PortModelMaterial material = port_model_material(&s.batch, s.effect_colour);
    PortModelMorphLayout morph = {s.record.morph_count, s.record.morph_mode};
    PortModelBatchVertices vertices =
        port_model_vertices(s.block, s.batch.vertex_qwords, s.batch.vertex_count, s.record.vertex_format, morph);
    int expected = s.batch.pass == PORT_PASS_LIGHT_MAP ? 2 : 1;
    PortModelPlaced placed[31];

    CHECK(vertices.vertices != NULL && vertices.count == s.batch.vertex_count);
    if (vertices.vertices == NULL) {
        return;
    }
    put_record(&s);
    port_vu1_start(0x000, 0, 0);
    strip_count = 0;
    run_batch(&s);
    strips_missing += (unsigned long long)(expected - (strip_count < expected ? strip_count : expected));
    for (int k = 0; k < strip_count && k < expected; k++) {
        PortModelPass pass = strips[k].light_mapped ? PORT_MODEL_LIGHT_MAPPED : port_model_sample_first_pass(&s);

        port_model_place(&setup, &material, pass, &vertices, placed);
        cover(&s, placed, vertices.count);
        for (uint32_t i = 0; i < vertices.count; i++) {
            compare_vertex(&s, seed, i, &placed[i], (const uint8_t(*)[16])strips[k].qwords[1 + 3 * i],
                           pass);
        }
        strips_compared++;
    }
}

/* ---- The converter on its own (port/include/port/model_vertices.h) --------------------------------------------- */
/* one vertex's block as the game's files have it: 3 NOPs, an UNPACK V4-16 (signed, to TOPS + 2), the 16 halves */
static void one_vertex_block(uint32_t block[12], uint32_t unpack) {
    static const int16_t halves[16] = {-3, 5, 7, (int16_t)0x8002, 4096, -2048, 0, 0,
                                       4096, 2048, 4096, 0, 4096, 2048, 1024, 512};

    memset(block, 0, 12 * sizeof(uint32_t));
    block[3] = unpack | 4u << 16;
    for (int h = 0; h < 16; h += 2) {
        block[4 + h / 2] = (uint16_t)halves[h] | (uint32_t)(uint16_t)halves[h + 1] << 16;
    }
}

static int same(float a, float b) {
    return fabsf(a - b) <= 1e-6f;
}

static void check_converter(void) {
    uint32_t block[12], copy[12];
    PortModelMorphLayout none = {0, 0};
    PortModelBatchVertices a, b, c;
    PortModelVerticesTally tally;
    const PortModelVertex *v;

    port_model_vertices_clear();
    one_vertex_block(block, 0x6D008002u);
    a = port_model_vertices(block, 3, 1, PORT_VERTICES_INT, none);
    CHECK(a.vertices != NULL && a.count == 1 && a.target_count == 0);
    if (a.vertices == NULL) {
        return;
    }
    v = &a.vertices[0];
    CHECK(same(v->position[0], -3) && same(v->position[1], 5) && same(v->position[2], 7)); /* signed halves */
    CHECK(v->bone == 2 && v->flags == PORT_VERTEX_NO_KICK);                               /* w: ADC and bone */
    CHECK(same(v->normal[0], 1) && same(v->normal[1], -0.5f) && same(v->normal[2], 0));    /* 1/4096ths */
    CHECK(same(v->st[0], 512) && same(v->st[1], 256) && same(v->st[2], 512));             /* times 512 */
    CHECK(same(v->colour[0], 1) && same(v->colour[1], 0.5f) && same(v->colour[3], 0.125f));

    /* the same bytes elsewhere: the same conversion */
    memcpy(copy, block, sizeof(copy));
    b = port_model_vertices(copy, 3, 1, PORT_VERTICES_INT, none);
    CHECK(b.vertices == a.vertices && b.key == a.key);

    /* format 2: positions in sixteenths */
    c = port_model_vertices(block, 3, 1, PORT_VERTICES_INT_SIXTEENTHS, none);
    CHECK(c.vertices != NULL && c.vertices != a.vertices);
    CHECK(c.vertices != NULL && same(c.vertices[0].position[0], -3.0f / 16) && same(c.vertices[0].normal[0], 1));

    /* an unpack with a mask (or any code but NOP and UNPACK) is not converted */
    one_vertex_block(block, 0x7D008002u);
    CHECK(port_model_vertices(block, 3, 1, PORT_VERTICES_INT, none).vertices == NULL);
    /* a block too short for its vertices is not either */
    one_vertex_block(block, 0x6D008002u);
    CHECK(port_model_vertices(block, 3, 2, PORT_VERTICES_INT, none).vertices == NULL);

    tally = port_model_vertices_tally();
    CHECK(tally.converted == 2 && tally.found == 1 && tally.not_converted == 2 && tally.kept == 2);
    for (int frame = 0; frame <= PORT_MODEL_VERTICES_KEPT_FRAMES + 60; frame++) {
        port_model_vertices_frame(NULL, NULL);
    }
    CHECK(port_model_vertices_tally().kept == 0 && port_model_vertices_tally().kept_bytes == 0);
    port_model_vertices_clear();
}

int main(void) {
    check_converter();
    port_options.vu1 = PORT_VU1_C;
    port_options.renderer = PORT_RENDERER_NONE;
    port_vif1_reset();
    port_vu1_reset();
    upload_program();
    data = port_vu1_data();
    for (uint32_t seed = 1; seed <= SAMPLES; seed++) {
        check_sample(seed);
        if (seed % 1000 == 0) {
            port_model_vertices_frame(NULL, NULL);
        }
    }
    printf("model_maths: %llu strips (%llu missing), %llu vertices compared with VU1's, %llu unlike; %llu fogs on a "
           "carry's edge\n",
           strips_compared, strips_missing, vertices_compared, vertex_differences, fog_edges);
    printf("model_maths: formats %llu %llu %llu, passes %llu %llu %llu, morphs %llu (8 weights %llu), ripple %llu, "
           "screen S T %llu waved %llu, position wave %llu, point lights %llu, bones %llu %llu %llu %llu, no clip test "
           "%llu, effect colours %llu; vertices fogged out %llu, not kicked %llu\n",
           covered_formats[0], covered_formats[1], covered_formats[2], covered_passes[0], covered_passes[1],
           covered_passes[2], covered_morphs, covered_eight_weights, covered_ripple, covered_screen_st,
           covered_screen_st_waved, covered_position_wave, covered_point_lights, covered_bones[1], covered_bones[2],
           covered_bones[3], covered_bones[4], covered_no_clip_test, covered_effect, covered_fogged_out,
           covered_no_kick);
    CHECK(vertex_differences == 0);
    CHECK(strips_missing * 100 < strips_compared); /* (VU1 kicks nothing of a batch wholly off one side) */
    CHECK(fog_edges * 1000 < vertices_compared);
    for (int i = 0; i < 3; i++) {
        CHECK(covered_formats[i] > 100 && covered_passes[i] > 100);
    }
    CHECK(covered_morphs > 100 && covered_eight_weights > 50);
    CHECK(covered_ripple > 100 && covered_screen_st > 100 && covered_screen_st_waved > 100);
    CHECK(covered_position_wave > 100 && covered_point_lights > 100 && covered_no_clip_test > 100);
    CHECK(covered_bones[1] > 100 && covered_bones[4] > 100 && covered_effect > 100);
    CHECK(covered_fogged_out > 100 && covered_no_kick > 100);
    port_model_vertices_clear();
    if (failures != 0) {
        fprintf(stderr, "model_maths: %d failures\n", failures);
        return 1;
    }
    printf("model_maths: ok\n");
    return 0;
}
