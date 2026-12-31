/* The draw records (port/platform/draw_record.c) and their check against VU1 (draw_record_check.c): a VU1 memory
   image filled as the game's packets fill it passes; each field changed is found; the camera and point lights are
   read when the frame is sent, not when they were handed over; runs without a record and record batches not run are
   counted; a MARK finds its record after the serial wraps past 15 bits. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "draw_record_internal.h"
#include "draw_state.h"
#include "port/ui_record.h"
#include "port/draw_record.h"
#include "port/gs_backend.h"
#include "port/draw_census.h"
#include "port/model_samples.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

#define TOP 0x100u

static uint8_t vu[1024 * 16];
static uint8_t vertex_block[48 * 16]; /* stands in for a batch's bytes in the model file */

static void put(uint32_t q, const void *bytes, size_t size) {
    memcpy(vu + q * 16, bytes, size);
}

static void put_word(uint32_t q, int field, uint32_t w) {
    memcpy(vu + q * 16 + field * 4, &w, 4);
}

static PortDrawRecord make_record(void) {
    PortDrawRecord r;

    memset(&r, 0, sizeof(r));
    r.identity = UINT64_C(0x123456789);
    r.mesh = 2;
    r.flags = PORT_DRAW_CLIP_TEST;
    r.vertex_format = PORT_VERTICES_INT_SIXTEENTHS;
    r.bone_count = 2;
    for (int b = 0; b < 2; b++) {
        for (int i = 0; i < 16; i++) {
            r.bones[b][i / 4][i % 4] = (float)(b * 16 + i) + 0.5f;
        }
    }
    r.morph_count = 1;
    r.morph_weights[0] = 0.25f;
    r.morph_weights[1] = 0.75f;
    r.ripple = 2;
    r.position_wave = 1;
    r.default_light[0] = 1.0f;
    r.lights.ambient[1] = 0.5f;
    r.lights.direction[3][2] = -1.0f;
    r.lights.extra_colour[0] = 2.0f;
    r.point_light_count = 1;
    return r;
}

static PortDrawBatch make_batch(void) {
    PortDrawBatch b;

    memset(&b, 0, sizeof(b));
    b.file = vertex_block;
    b.vertices_sent = vertex_block;
    b.vertex_qwords = 48;
    b.vertex_count = 12;
    b.pass = PORT_PASS_CLIPPED;
    b.prim = PORT_PRIM_GOURAUD | PORT_PRIM_TEXTURED | PORT_PRIM_FOG;
    b.material[0][0] = 0x800;
    b.material[3][3] = -4;
    b.material_rows = 4;
    return b;
}

/* VU1's memory as the game's packets leave it for r and b */
static void fill_vu(const PortDrawRecord *r, const PortDrawBatch *b, const PortDrawMatrix camera[4],
                    const PortDrawPointLight *point, const PortDrawFog *fog, const PortDrawWaves *waves) {
    uint64_t tag;
    uint32_t prim = 0x3;

    memset(vu, 0xEE, sizeof(vu));
    put(0x00, camera, 4 * sizeof(PortDrawMatrix));
    put(0x10, camera[1], sizeof(PortDrawMatrix)); /* (the view: the same numbers as the second, for the test) */
    put(0x18, r->bones, r->bone_count * 64);
    put_word(0x28, 0, r->ripple | r->position_wave << 4);
    put_word(0x28, 1, r->morph_count);
    put_word(0x28, 2, r->morph_mode);
    put_word(0x28, 3, (r->bone_count - 1) | 4);
    put(0x29, r->default_light, 16);
    put_word(0x2A, 0, (uint32_t)r->vertex_format);
    put_word(0x2A, 1, r->point_light_count);
    put_word(0x2A, 2, 0);
    put(0x2B, &r->lights, sizeof(r->lights));
    put(0x38, r->morph_weights, 16);
    put(0x3C, point, sizeof(*point));
    put(0x54, b->material, sizeof(b->material));
    put(0x59, fog, sizeof(*fog));
    put(0x5B, waves->ripple, 16);
    put(0x5E, waves->position, 16);
    prim |= 1u << 3 | 1u << 4 | 1u << 5;
    tag = b->vertex_count | (1ull << 46) | ((uint64_t)prim << 47);
    put(TOP, &tag, 8);
}

static PortDrawMatrix camera[4];
static PortDrawPointLight point = {{1, 2, 3, 4}, {5, 6, 7, 8}};
static PortDrawFog fog = {{0, 0, 100.0f, -2.0f}};
static PortDrawWaves waves = {{0.1f, 3.14f, 2, 0.01f}, {0.2f, 3.14f, 4, 0.02f}};
static uint32_t fog_mark; /* the last build_frame's */

/* One frame as the game builds it (a camera, point lights, a record of batch_count batches), sent; returns the
   record's MARK, *camera_mark the camera's */
static uint32_t build_frame(const PortDrawRecord *r, const PortDrawBatch *b, uint32_t batch_count,
                            uint32_t *camera_mark) {
    const PortDrawPointLight *points[1] = {&point};
    uint32_t mark;

    *camera_mark = port_draw_camera(camera, (const PortDrawMatrix *)&camera[1]);
    fog_mark = port_draw_fog(&fog);
    port_draw_waves(&waves);
    port_draw_point_lights(points, 1);
    mark = port_draw_model(r);
    for (uint32_t n = 0; n < batch_count; n++) {
        port_draw_batch(b);
    }
    port_draw_frame_sent();
    return mark;
}

/* The chain run: the MARKs, the set-up, the vertices sent (qwords of them), the batch at pc */
static void run_chain(uint32_t camera_mark, uint32_t mark, uint32_t qwords, uint32_t pc) {
    port_draw_check_mark(camera_mark & 0xFFFF);
    port_draw_check_mark(fog_mark & 0xFFFF);
    port_draw_check_mark(mark & 0xFFFF);
    port_draw_check_run(0x000, vu, 0);
    port_draw_check_sent(vertex_block, qwords);
    port_draw_check_run(pc, vu, TOP);
}

/* Exercise the same MARK, DMA and MSCAL boundaries that the game uses. The draws are copied here
   because everything handed to the renderer is borrowed only during the call. */
static struct {
    uint64_t identity;
    uint32_t serial, mesh, batch, prim, count;
    PortModelPass pass;
    PortModelSetup setup;
    PortModelMaterial material;
    PortDrawMaterial surface;
    const PortModelTexture *texture;
} received[4];
static size_t received_count;

static void take_draw(const PortGsModel *m) {
    size_t n = received_count++;

    CHECK(n < 4);
    if (n >= 4) {
        return;
    }
    CHECK(m->state->record->identity == m->identity);
    CHECK(m->vertices.vertices != NULL);
    received[n].identity = m->identity;
    received[n].serial = m->serial;
    received[n].mesh = m->mesh;
    received[n].batch = m->batch;
    received[n].prim = m->prim;
    received[n].pass = m->pass;
    received[n].setup = *m->setup;
    received[n].material = m->material;
    received[n].surface = m->surface;
    received[n].texture = m->texture;
    received[n].count = m->vertices.count;
}

static void test_draws(void) {
    PortModelSample s = port_model_sample(49);
    PortModelState inputs = port_model_sample_state(&s);
    PortModelSetup setup;
    PortDrawBatch batch = s.batch;
    const PortDrawPointLight *lights[PORT_DRAW_POINT_LIGHTS];
    uint32_t cm, fm, mark, shadow, bad;

    port_draw_set_renderer(take_draw, 0);
    CHECK(port_draw_records_on());
    CHECK(!port_draw_skip_run(0));
    CHECK(!port_draw_skip_run(0x096));
    port_census_start();
    s.record.identity = UINT64_C(0x123456789);
    s.record.mesh = 7;
    s.record.point_light_count = 1;
    s.point_lights[0] = point;
    for (uint32_t i = 0; i < PORT_DRAW_POINT_LIGHTS; i++) {
        lights[i] = &s.point_lights[i];
    }
    cm = port_draw_camera(s.camera, &s.view);
    fm = port_draw_fog_at(&s.fog);
    port_draw_waves(&s.waves);
    port_draw_point_lights(lights, s.record.point_light_count);
    mark = port_draw_model(&s.record);
    batch.index = 3;
    batch.vertices_sent = s.block;
    batch.pass = PORT_PASS_LIGHT_MAP;
    batch.material_rows = 2;
    port_draw_effect_colour(s.effect_colour);
    port_draw_batch(&batch);
    batch.index = 8; /* four other batches culled */
    batch.pass = PORT_PASS_CLIPPED;
    batch.material_rows = 4;
    batch.material[0][0] = 512;
    batch.prim = PORT_PRIM_BLEND | PORT_PRIM_ANTIALIAS;
    port_draw_batch(&batch);
    shadow = port_draw_model(&s.record); /* no model batches, setup belongs to a volume */
    bad = port_draw_model(&s.record);
    port_draw_batch(&batch);
    batch.vertex_qwords = 1; /* if even the second batch fails to convert, keep the entire mesh on VU1 */
    port_draw_batch(&batch);
    s.camera[0][0][0] += 1.0f;
    port_draw_frame_sent();
    setup = port_model_setup(&inputs);
    s.point_lights[0].colour[0] += 1.0f; /* after send */
    port_draw_mark(cm);
    port_draw_mark(fm);
    port_draw_mark(shadow);
    CHECK(!port_draw_skip_upload(0x6C040018, 4));
    CHECK(!port_draw_skip_run(0));
    CHECK(!port_draw_skip_run(0x678));
    port_draw_mark(bad);
    CHECK(!port_draw_skip_upload(0x6C040018, 4));
    CHECK(!port_draw_skip_run(0));
    CHECK(!port_draw_skip_vertices(s.block, s.batch.vertex_qwords));
    CHECK(!port_draw_skip_run(0x096));
    port_draw_mark(mark);
    CHECK(port_draw_skip_upload(0x6C040018, 4));
    CHECK(!port_draw_skip_upload(0x6C040018, 2));
    CHECK(!port_draw_skip_upload(0x6C100000, 16));
    CHECK(port_draw_skip_run(0));
    CHECK(port_draw_skip_upload(0x6C028000, 2));
    CHECK(port_draw_skip_upload(0x6C0200A6, 2));
    CHECK(!port_draw_skip_upload(0x6C040018, 4));
    CHECK(!port_draw_skip_vertices(s.block, 1));
    CHECK(port_draw_skip_vertices(s.block, s.batch.vertex_qwords));
    CHECK(port_draw_skip_run(0x094));
    CHECK(received_count == 2);
    CHECK(received[0].pass == PORT_MODEL_LIT);
    CHECK(received[0].prim == (4 | s.batch.prim << 3));
    CHECK(received[0].batch == 3);
    CHECK(received[0].material.rows[2][0] == s.effect_colour[0] / 4096.0f);
    CHECK(received[1].pass == PORT_MODEL_LIGHT_MAPPED);
    CHECK(received[1].prim == 0x25C);
    CHECK(port_draw_skip_vertices(s.block, s.batch.vertex_qwords));
    CHECK(port_draw_skip_run(0x096));
    CHECK(received_count == 3);
    CHECK(received[2].batch == 8);
    CHECK(received[2].prim == 0xC4);
    CHECK(received[2].material.rows[0][0] == 0.125f);
    CHECK(!port_draw_skip_run(0x096));
    CHECK(!port_draw_skip_vertices(s.block, s.batch.vertex_qwords));
    CHECK(!port_draw_reference_only());
    for (int i = 0; i < 3; i++) {
        CHECK(received[i].serial == received[0].serial);
        CHECK(received[i].identity == s.record.identity);
        CHECK(received[i].mesh == s.record.mesh);
        CHECK(received[i].count == s.batch.vertex_count);
        CHECK(memcmp(&received[i].setup, &setup, sizeof(setup)) == 0);
    }

    /* Reference mode still submits to the native renderer. VU1 runs and its kicks only go to the reference. */
    port_draw_set_renderer(take_draw, 1);
    mark = port_draw_model(&s.record);
    batch.vertex_qwords = s.batch.vertex_qwords;
    batch.pass = PORT_PASS_INSIDE;
    batch.material_rows = 0; /* an effect before the first material bind */
    port_draw_batch(&batch);
    port_draw_frame_sent();
    port_draw_mark(mark);
    CHECK(!port_draw_skip_upload(0x6C040018, 4));
    CHECK(!port_draw_skip_run(0));
    CHECK(!port_draw_skip_upload(0x6C028000, 2));
    CHECK(!port_draw_skip_vertices(s.block, s.batch.vertex_qwords));
    CHECK(!port_draw_skip_run(0x372));
    CHECK(port_draw_reference_only());
    CHECK(received_count == 4 && received[3].pass == PORT_MODEL_INSIDE);
    port_draw_run_end();
    CHECK(!port_draw_reference_only());
    port_census_frame(1);
    CHECK(port_census_tally(PORT_CENSUS_RECORD_BATCHES).total == 3);
    CHECK(port_census_tally(PORT_CENSUS_RECORD_SKIPPED).total == 3); /* one setup + two batches */
    CHECK(port_census_tally(PORT_CENSUS_RECORD_FALLBACK).total == 2); /* bad block + one unrecorded run */
    CHECK(port_census_tally(PORT_CENSUS_RECORD_LIGHT_MAP).total == 1);
    port_draw_forget();
    port_draw_mark(mark);
    CHECK(!port_draw_skip_run(0));
    port_draw_set_renderer(NULL, 0);
    port_model_vertices_clear();
}

static void test_materials(void) {
    PortModelSample sample = port_model_sample(92);
    PortDrawBatch batch = sample.batch;
    uint32_t pixels[256] = {0x80ABCDEFu};
    const PortModelTexture *light = port_model_light_map(pixels);
    uint32_t mark, cm, fm, reset;

    received_count = 0;
    port_draw_set_renderer(take_draw, 0);
    port_census_start();
    port_draw_texture_begin();
    cm = port_draw_camera(sample.camera, &sample.view);
    fm = port_draw_fog(&sample.fog);
    port_draw_fog_colour(fm, 0x563412);
    sample.record.point_light_count = 0;
    sample.record.flags |= PORT_DRAW_EFFECT;
    mark = port_draw_model(&sample.record);
    batch.vertices_sent = sample.block;
    batch.pass = PORT_PASS_LIGHT_MAP;
    batch.prim = PORT_PRIM_TEXTURED | PORT_PRIM_FOG;
    batch.surface = (PortDrawMaterial){.valid = 1, .fog = 1, .textured = 1, .alpha_test = 1, .alpha_ref = 42,
                                       .depth_test = 2, .depth_write = 1, .linear = 1};
    batch.texture = light;
    batch.light_map = light;
    port_draw_batch(&batch);
    reset = port_draw_effect_reset();
    port_draw_texture_native(4);
    port_draw_texture_bind(4);
    port_draw_texture_upload(4, 1024);
    port_draw_texture_native(5);
    port_draw_texture_bind(5);
    port_draw_texture_bind(5); /* also needed by packets */
    port_draw_animation_source(8);
    port_draw_texture_bind(8);
    port_draw_animation_target(9, 1);
    port_draw_texture_reset();
    port_draw_frame_sent();
    CHECK(port_draw_skip_texture(PORT_TEXTURE_MARK | 4));
    CHECK(!port_draw_skip_texture(PORT_TEXTURE_MARK | 5));
    CHECK(!port_draw_skip_texture(PORT_TEXTURE_MARK | 6));
    CHECK(port_draw_skip_texture(PORT_ANIMATION_MARK | 9));
    CHECK(port_draw_skip_texture(PORT_LIGHT_MAP_MARK));
    port_draw_mark(cm);
    port_draw_mark(fm);
    port_draw_mark(reset); /* precedes this draw in chain order */
    port_draw_mark(mark);
    CHECK(port_draw_skip_run(0));
    CHECK(port_draw_skip_run(0x094));
    CHECK(received_count == 2);
    CHECK(received[0].surface.valid && received[0].surface.fog_rgb == 0x563412);
    CHECK(received[0].surface.alpha_ref == 42 && !received[0].surface.depth_write);
    CHECK(received[1].surface.context == 1 && received[1].texture == light);
    CHECK(!received[1].surface.depth_write); /* off in both contexts after an effect */
    CHECK(received[1].surface.blend && received[1].surface.alpha_b == 2);
    port_census_frame(1);
    CHECK(port_census_tally(PORT_CENSUS_MATERIAL_NATIVE).total == 2);
    CHECK(port_census_tally(PORT_CENSUS_SKIPPED_BYTES).total == 2048);
    port_draw_forget(); /* restoring a state with pending packets */
    CHECK(!port_draw_skip_texture(PORT_TEXTURE_MARK | 4));
    CHECK(!port_draw_skip_texture(PORT_ANIMATION_MARK | 9));
    CHECK(!port_draw_skip_texture(PORT_LIGHT_MAP_MARK));
    port_draw_texture_begin();
    port_draw_animation_source(8);
    port_draw_texture_bind(8);
    port_draw_texture_bind(8);
    port_draw_animation_target(9, 1);
    port_draw_texture_reset();
    port_draw_frame_sent();
    CHECK(!port_draw_skip_texture(PORT_ANIMATION_MARK | 9));
    port_draw_set_renderer(take_draw, 1);
    port_draw_texture_begin();
    port_draw_texture_native(4);
    port_draw_texture_bind(4);
    port_draw_texture_reset();
    port_draw_frame_sent();
    CHECK(!port_draw_skip_texture(PORT_TEXTURE_MARK | 4));
    port_draw_set_renderer(NULL, 0);
    port_draw_forget();
}

static PortGsShadow volume;
static unsigned volume_count;

static void take_shadow(const PortGsShadow *s) {
    volume = *s;
    volume_count++;
}

static void test_shadow(void) {
    uint32_t block[8] = {0x6D038000, 0x0001FFF0, 0x00010020, 0, 0, 0, 0};
    float dir[] = {1, -2, 3, 50};
    PortDrawRecord r = make_record();
    port_census_start();
    port_draw_set_renderer(take_draw, 0);
    port_draw_set_shadow_renderer(take_shadow);
    uint32_t empty = port_draw_model(&r);
    port_draw_frame_sent();
    port_draw_mark(empty);
    CHECK(port_draw_skip_run(0)); /* no model batches and no shadow draws */
    CHECK(!port_draw_skip_run(0)); /* consumed only once */
    uint32_t cm = port_draw_camera(camera, NULL);
    uint32_t mark = port_draw_model(&r);
    port_draw_shadow(block, 2, 1, dir, 320, 112);
    port_draw_shadow(block, 2, 1, dir, 256, 256);
    port_draw_frame_sent();
    port_draw_mark(cm);
    port_draw_mark(mark);
    CHECK(port_draw_skip_upload(0x6C040018, 4));
    CHECK(port_draw_skip_run(0));
    CHECK(port_draw_skip_vertices(block, 2));
    CHECK(!port_draw_skip_vertices(block, 1));
    CHECK(port_draw_skip_upload(0x6C228121, 34));
    CHECK(port_draw_skip_run(0x678));
    CHECK(volume_count == 1 && volume.batch == 0 && volume.count == 1);
    CHECK(volume.mesh == r.mesh && volume.identity == r.identity && volume.bone_count == 2);
    CHECK(volume.extrusion[1] == -100 && volume.scale[0] == 0.5f && volume.scale[1] == 0.25f);
    CHECK(volume.vertices[0].position[0] == -1 && volume.vertices[0].position[2] == 2 && volume.vertices[0].bone == 1);
    CHECK(port_draw_skip_run(0x678));
    CHECK(volume_count == 2 && volume.batch == 1 && !port_draw_skip_vertices(block, 2));
    block[2] |= 0x00020000; /* a bone not supplied: leave setup and both batches for VU1 */
    port_draw_mark(mark);
    CHECK(!port_draw_skip_upload(0x6C040018, 4));
    CHECK(!port_draw_skip_run(0));
    CHECK(!port_draw_skip_run(0x678));
    block[2] = 0;
    port_draw_set_renderer(take_draw, 1);
    port_draw_mark(mark);
    CHECK(!port_draw_skip_run(0));
    CHECK(!port_draw_skip_vertices(block, 2));
    CHECK(!port_draw_skip_upload(0x6C228121, 34));
    CHECK(!port_draw_skip_run(0x678) && port_draw_reference_only());
    port_draw_run_end();
    CHECK(volume_count == 3 && volume.batch == 0);
    port_census_frame(1);
    CHECK(port_census_tally(PORT_CENSUS_SHADOW_RECORDS).total == 3);
    CHECK(port_census_tally(PORT_CENSUS_SHADOW_SKIPPED).total == 2);
    CHECK(port_census_tally(PORT_CENSUS_SHADOW_FALLBACK).total == 1);
    port_draw_set_shadow_renderer(NULL);
    port_draw_set_renderer(NULL, 0);
    port_draw_forget();
}

static PortGsBillboard sprite;
static unsigned sprite_count;

static void take_particle(const PortGsBillboard *draw) {
    sprite = *draw;
    sprite_count++;
}

static void test_particles(void) {
    /* Same three qwords as FxPrim and 0x4EE. The emitter can reuse a slot without changing its address. */
    struct {
        float pos[3], cosine, uv[4], size[2];
        uint32_t rgba, flags;
    } input = {{3, 4, 5}, -0.75f, {0.5f, 1, 32, 63.5f}, {70, 20}, 0x80302010, 0x1958};
    PortModelTexture tex = {0};
    PortDrawMatrix view = {{0}};
    uint32_t cm, mark;

    CHECK(sizeof(input) == 48);
    CHECK(!port_draw_billboards_on());
    CHECK(!port_draw_billboard(&input, 1, 0, &tex));
    port_census_start();
    port_draw_set_renderer(take_draw, 0);
    port_draw_set_billboard_renderer(take_particle);
    CHECK(port_draw_billboards_on());
    cm = port_draw_camera(camera, &view);
    mark = port_draw_billboard(&input, UINT64_C(0x111223344), 200, &tex);
    view[1][1] = 0.25f;
    camera[3][0][1] = -3;
    port_draw_frame_sent();
    port_draw_mark(mark);
    CHECK(!port_draw_skip_run(0x4EE)); /* no camera yet */
    port_draw_mark(cm);
    port_draw_mark(mark);
    CHECK(port_draw_skip_upload(0x6C018000, 1));
    CHECK(port_draw_skip_upload(0x6C01C001, 1));
    CHECK(port_draw_skip_upload(0x6C03C002, 3));
    CHECK(!port_draw_skip_upload(0x6C03C002, 2));
    CHECK(port_draw_skip_run(0x4EE));
    CHECK(!port_draw_skip_upload(0x6C03C002, 3));
    CHECK(sprite_count == 1 && sprite.prim == 0x15C && sprite.flip_uv);
    CHECK(sprite.rgba == input.rgba && sprite.identity == UINT64_C(0x111223344));
    CHECK(sprite.position[0] == 3 && sprite.cosine == -0.75f && sprite.uv[3] == 63.5f);
    CHECK(sprite.size[0] == 70 && sprite.depth_bias == 200 && sprite.texture == &tex);
    CHECK(sprite.camera[3][0][1] == -3 && sprite.view[1][1] == 0.25f);
    input.flags &= ~0x800u;
    port_draw_mark(mark);
    CHECK(port_draw_skip_run(0x4EE) && sprite_count == 1); /* disabled */
    port_draw_set_renderer(take_draw, 1);
    input.flags = 0x948;
    mark = port_draw_billboard(&input, 2, 0, &tex);
    port_draw_frame_sent();
    port_draw_mark(mark);
    CHECK(!port_draw_skip_upload(0x6C03C002, 3));
    CHECK(!port_draw_skip_run(0x4EE) && port_draw_reference_only());
    CHECK(sprite_count == 2 && sprite.identity == 2 && sprite.prim == 0x14C);
    CHECK(!sprite.flip_uv && sprite.texture == NULL && sprite.depth_bias == 0);
    port_draw_run_end();
    port_draw_frame_sent();
    port_draw_mark(mark);
    CHECK(!port_draw_skip_run(0x4EE) && !port_draw_reference_only()); /* stale */
    port_census_frame(2);
    CHECK(port_census_tally(PORT_CENSUS_PARTICLES).total == 2);
    CHECK(port_census_tally(PORT_CENSUS_PARTICLES_SKIPPED).total == 2);
    CHECK(port_census_tally(PORT_CENSUS_PARTICLES_FALLBACK).total == 2);
    port_draw_set_billboard_renderer(NULL);
    port_draw_set_renderer(NULL, 0);
    port_draw_forget();
}

static PortGsBeam ray;
static unsigned ray_count;

static void take_beam(const PortGsBeam *draw) {
    ray = *draw;
    ray_count++;
}

static void test_beams(void) {
    PortDrawBeam laser = {.identity = 7, .from = {9, 45, 180}, .to = {0, 0, 1000}, .half_width = 0.5f, .spot_radius = 4,
                          .rgba = 0x801010FF};
    PortDrawMatrix view = {{0}};
    uint32_t cm, mark;

    CHECK(!port_draw_beams_on() && port_draw_beam(&laser) == 0);
    port_draw_set_renderer(take_draw, 0);
    port_draw_set_beam_renderer(take_beam);
    CHECK(port_draw_beams_on());
    cm = port_draw_camera(camera, &view);
    mark = port_draw_beam(&laser);
    /* a MARK none of the others' readers takes for theirs */
    CHECK((mark >> 24) == 0x07 && ((mark >> 16) & 0xFF) == 9);
    laser.to[2] = 5; /* (its own copy) */
    port_draw_mark(cm);
    port_draw_mark(mark);
    CHECK(ray_count == 0); /* not sent yet */
    port_draw_frame_sent();
    port_draw_mark(mark);
    CHECK(ray_count == 0); /* no camera yet */
    port_draw_mark(cm);
    port_draw_mark(mark);
    CHECK(ray_count == 1 && ray.beam.identity == 7 && ray.beam.to[2] == 1000 && ray.beam.from[1] == 45);
    CHECK(ray.beam.rgba == 0x801010FF && ray.surface.blend && ray.surface.depth_test == 2 && !ray.surface.depth_write);
    port_draw_mark(mark + 1);
    CHECK(ray_count == 1); /* never made */
    port_draw_frame_sent();
    port_draw_mark(cm);
    port_draw_mark(mark);
    CHECK(ray_count == 1); /* stale */
    port_draw_set_beam_renderer(NULL);
    CHECK(!port_draw_beams_on());
    port_draw_set_renderer(NULL, 0);
    port_draw_forget();
}

typedef struct {
    PortStateIo io;
    size_t at;
    unsigned char data[65536];
} TestState;

static void state_bytes(PortStateIo *io, void *p, size_t bytes) {
    TestState *s = (TestState *)io;
    if (bytes > sizeof(s->data) - s->at) abort();
    if (io->loading) memcpy(p, s->data + s->at, bytes);
    else memcpy(s->data + s->at, p, bytes);
    s->at += bytes;
}

static int restored_ui(const PortGsUi *ui) {
    CHECK(ui->count == 1 && ui->texture == received[0].texture);
    CHECK(ui->quads[0].identity == 101 && ui->quads[0].v[1].rgba == 0x88776543);
    return PORT_UI_RECORDED;
}

/* Freeze a frame after building it, while the camera is still an EE
   reference and the material and HUD share a transient texture. */
static void test_pending(void) {
    static TestState buffer;
    PortModelSample sample = port_model_sample(92);
    PortDrawBatch batch = sample.batch;
    uint32_t pixels[256] = {0x80321145};
    uint32_t packet[8] = {1, 2, 3, 4};
    PortGsUiQuad quad = {.triangles = 3, .identity = 101};
    quad.v[1].rgba = 0x88776543;
    port_draw_forget();
    port_draw_set_renderer(take_draw, 0);
    port_ui_set_renderer(restored_ui);
    port_draw_texture_begin();
    uint32_t camera_mark = port_draw_camera(sample.camera, &sample.view);
    uint32_t saved_fog_mark = port_draw_fog_at(&sample.fog);
    sample.record.identity = 1234;
    sample.record.point_light_count = 0;
    sample.record.flags = PORT_DRAW_MAP_PART;
    uint32_t mark = port_draw_model(&sample.record);
    uint32_t reset = port_draw_effect_reset();
    batch.vertices_sent = sample.block;
    batch.prim = PORT_PRIM_TEXTURED;
    batch.pass = PORT_PASS_LIGHT_MAP;
    batch.surface = (PortDrawMaterial){.valid = 1, .textured = 1, .depth_write = 1, .depth_test = 2};
    batch.texture = batch.light_map = port_model_light_map(pixels);
    port_draw_batch(&batch);
    uint32_t ui = port_ui_batch(&quad, 1, 0x15c, batch.texture, packet, 2);
    port_draw_texture_native(4);
    port_draw_texture_bind(4);
    port_draw_texture_reset();
    buffer.io.bytes = state_bytes;
    PendingDrawState save = {.io = &buffer.io, .image = port_pending_image};
    CHECK(port_draw_pending(&save) && port_ui_pending(&save));
    CHECK(save.count == 1);
    size_t bytes = buffer.at;
    free(save.images);

    /* A different session can reuse every serial and texture address. */
    port_draw_forget();
    port_ui_forget();
    port_model_vertices_clear();
    pixels[0] = 0xFFFFFFFFu;
    port_model_light_map(pixels);
    port_draw_model(&sample.record);
    port_draw_frame_sent();
    port_draw_forget();
    port_ui_forget();
    buffer.io.loading = 1;
    buffer.at = 0;
    PendingDrawState load = {.io = &buffer.io, .image = port_pending_image};
    CHECK(port_draw_pending(&load) && port_ui_pending(&load));
    CHECK(load.count == 1 && !load.missing && buffer.at == bytes);
    free(load.images);
    received_count = 0;
    port_draw_frame_sent();
    CHECK(port_draw_skip_texture(PORT_TEXTURE_MARK | 4));
    port_draw_mark(camera_mark);
    port_draw_mark(saved_fog_mark);
    port_draw_mark(reset);
    port_draw_mark(mark);
    CHECK(port_draw_skip_run(0) && port_draw_skip_run(0x094));
    CHECK(received_count == 2 && received[0].identity == 1234);
    CHECK(received[0].surface.depth_write); /* a map part is not an effect */
    CHECK(received[0].texture && received[0].texture->rgba[0] == 0x80321145u);
    CHECK(received[1].texture == received[0].texture);
    port_ui_mark(ui & 0xffffu);
    CHECK(port_ui_skip_run(0x786, (const uint8_t *)packet, 0));
    port_ui_set_renderer(NULL);
    port_draw_set_renderer(NULL, 0);
    port_draw_forget();
    port_model_vertices_clear();
}

int main(void) {
    PortDrawRecord r = make_record();
    PortDrawBatch b = make_batch();
    PortDrawCheckTally t;
    uint32_t mark, camera_mark;

    /* off: no records */
#ifdef _WIN32
    _putenv_s("STA_SCENE_RECORD_CHECK", "");
    _putenv_s("STA_NATIVE_MATERIALS", "");
#else
    unsetenv("STA_SCENE_RECORD_CHECK");
    unsetenv("STA_NATIVE_MATERIALS");
#endif
    CHECK(!port_draw_records_on());
    CHECK(port_draw_blend_fog(0)); /* reference mode */
    port_draw_set_renderer(take_draw, 0);
    CHECK(!port_draw_blend_fog(0.0f) && !port_draw_blend_fog(-0.0f));
    CHECK(port_draw_blend_fog(0.001f) && port_draw_blend_fog(1));
    port_draw_set_renderer(take_draw, 1);
    CHECK(port_draw_blend_fog(0.0f)); /* the reference needs the original input */
    port_draw_set_renderer(NULL, 0);
    CHECK(port_draw_model(&r) == 0);
    CHECK(draw_record_count() == 0);

    test_draws();
    test_particles();
    test_beams();
    test_shadow();
    test_materials();
    test_pending();
    draw_record_check_start();
    CHECK(port_draw_records_on());
    for (int i = 0; i < 64; i++) {
        camera[i / 16][(i / 4) % 4][i % 4] = (float)i * 0.25f;
    }

    /* a record and its batch as the game makes them, then as the chain runs: all alike */
    mark = build_frame(&r, &b, 1, &camera_mark);
    CHECK((mark & 0xFF008000u) == 0x07000000u);
    CHECK((camera_mark & 0xFF008000u) == 0x07008000u);
    fill_vu(&r, &b, camera, &point, &fog, &waves);
    run_chain(camera_mark, mark, 48, 0x096);
    port_draw_frame_sent();
    t = port_draw_check_tally();
    CHECK(t.records == 1);
    CHECK(t.batches == 1);
    CHECK(t.mismatches == 0);
    CHECK(t.unrecorded == 0);
    CHECK(t.unrun == 0);

    /* each field changed in VU1's memory is found, once */
    {
        static const struct {
            uint32_t q;
            int field;
        } changes[] = {
            {0x03, 0}, {0x11, 2}, {0x1F, 1}, {0x28, 0}, {0x28, 1}, {0x28, 2}, {0x28, 3}, {0x29, 0}, {0x2A, 0},
            {0x2A, 1}, {0x2A, 2}, {0x30, 3}, {0x38, 1}, {0x3D, 2}, {0x57, 3}, {0x59, 2}, {0x5E, 0}, {TOP, 0},
        };
        uint64_t before = port_draw_check_tally().mismatches;

        for (size_t c = 0; c < sizeof(changes) / sizeof(changes[0]); c++) {
            mark = build_frame(&r, &b, 1, &camera_mark);
            fill_vu(&r, &b, camera, &point, &fog, &waves);
            put_word(changes[c].q, changes[c].field, 0x12345 + (uint32_t)c);
            run_chain(camera_mark, mark, 48, 0x096);
            t = port_draw_check_tally();
            if (t.mismatches != before + c + 1) {
                fprintf(stderr, "change %zu (qword 0x%X.%d) not found\n", c, changes[c].q, changes[c].field);
                failures++;
                before = t.mismatches - c - 1;
            }
        }
    }

    /* the wrong program, and vertices not sent */
    {
        uint64_t before = port_draw_check_tally().mismatches;

        mark = build_frame(&r, &b, 1, &camera_mark);
        fill_vu(&r, &b, camera, &point, &fog, &waves);
        run_chain(camera_mark, mark, 48, 0x372);
        CHECK(port_draw_check_tally().mismatches == before + 1);

        mark = build_frame(&r, &b, 1, &camera_mark);
        run_chain(camera_mark, mark, 47, 0x096);
        CHECK(port_draw_check_tally().mismatches == before + 2);
    }

    /* the camera and point lights as they are when the frame is sent, not when they were handed over */
    {
        const PortDrawPointLight *points[1] = {&point};
        uint64_t before = port_draw_check_tally().mismatches;

        camera_mark = port_draw_camera(camera, (const PortDrawMatrix *)&camera[1]);
        fog_mark = port_draw_fog_at(&fog);
        port_draw_point_lights(points, 1);
        mark = port_draw_model(&r);
        port_draw_batch(&b);
        camera[0][3][1] += 1.0f; /* (Camera_UpdateView, after the build) */
        point.colour[0] = 174.72f; /* (the glows, likewise) */
        fog.params[2] = 50.0f;     /* (and the default fog) */
        port_draw_frame_sent();
        fill_vu(&r, &b, camera, &point, &fog, &waves);
        run_chain(camera_mark, mark, 48, 0x096);
        CHECK(port_draw_check_tally().mismatches == before);

        /* and the chain's camera, not the last one handed over: a record after camera A in the chain but made after
           camera B (another layer's) */
        {
            PortDrawMatrix other[4];
            uint32_t other_mark;

            memcpy(other, camera, sizeof(other));
            other[0][0][0] = -7.0f;
            camera_mark = port_draw_camera(camera, NULL);
            other_mark = port_draw_camera(other, NULL);
            mark = port_draw_model(&r);
            port_draw_batch(&b);
            port_draw_frame_sent();
            fill_vu(&r, &b, camera, &point, &fog, &waves);
            run_chain(camera_mark, mark, 48, 0x096); /* (the view stays the one met before) */
            CHECK(port_draw_check_tally().mismatches == before);
            port_draw_check_mark(other_mark & 0xFFFF); /* (now other's: VU1 still has camera) */
            mark = port_draw_model(&r);
            port_draw_batch(&b);
            port_draw_frame_sent();
            port_draw_check_mark(mark & 0xFFFF);
            port_draw_check_run(0x000, vu, 0);
            port_draw_check_sent(vertex_block, 48);
            port_draw_check_run(0x096, vu, TOP);
            CHECK(port_draw_check_tally().mismatches == before + 1);
        }
    }

    /* a batch run with no record batch left, and a record's batch never run */
    {
        PortDrawCheckTally before = port_draw_check_tally();

        port_draw_check_run(0x096, vu, TOP); /* (the last record's one batch already ran) */
        CHECK(port_draw_check_tally().unrecorded == before.unrecorded + 1);
        mark = build_frame(&r, &b, 2, &camera_mark);
        fill_vu(&r, &b, camera, &point, &fog, &waves);
        run_chain(camera_mark, mark, 48, 0x096);
        port_draw_frame_sent();
        CHECK(port_draw_check_tally().unrun == before.unrun + 1);
    }

    /* past 32768 records, a MARK still finds its own (and not one 4096 before, whose slot it took) */
    draw_record_reset();
    for (uint32_t n = 0; n < 70000; n++) {
        mark = port_draw_model(&r);
    }
    CHECK(draw_record_find(mark & 0xFFFF) != NULL);
    CHECK(draw_record_find(mark & 0xFFFF)->serial == 69999);
    CHECK(draw_record_find((mark - 4096) & 0x7FFF) == NULL);
    CHECK(draw_record_find((mark & 0x7FFF) | 0x8000) == NULL); /* (a camera's or fog's MARK) */

    if (failures == 0) {
        printf("draw_record_test: ok\n");
    }
    return failures != 0;
}
