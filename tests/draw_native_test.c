/* --draw native's handling of the chain's MARKs (port/platform/draw_native.c): a record's set-up made from the
   chain's camera and fog where its first batch is met, and handed over once; each batch handed over with its
   conversion (the first time), pass, PRIM and material; the light map's batch as two passes; a batch MARK with no
   record counted lost; conversions dropped told to the renderer. A textured batch's texture decoded from its file and
   handed over once, named by the batch's passes but the light map's, and dropped told likewise. The light map's pass
   (3e): its light map decoded and named, drawn by the record's pixels; without one, the GS's texture and registers.
   An animated texture (3f): handed over where its MARK is, its layers' textures decoded (a layer whose texture is
   not, left out); a batch that binds it names it. A billboard draw (4b): its particles handed over where its MARK
   is, in runs of one PRIM, those not shown left out, with the chain's camera, the draw's pixels and raise, and its
   texture where the run's PRIM has TME. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "draw_record_internal.h"
#include "port/draw_record.h"
#include "port/gs_backend.h"
#include "port/model_maths.h"
#include "port/model_samples.h"
#include "port/model_textures.h"
#include "port/model_vertices.h"
#include "port/platform.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

/* ---- The renderer, as port/platform/gs.c hands it on: what it was given --------------------------------------- */
static struct {
    unsigned setups, batches, vertices, dropped, textures, textures_dropped;
    uint64_t texture_serial;
    uint32_t texture_width, texture_height, texture_levels, texel0;
    PortModelSetup setup;
    PortGsModelPlace place;
    PortGsModelBatch batch[8];
    uint64_t vertices_serial;
    unsigned animations;
    PortGsAnimation animation;
    unsigned billboard_runs;
    PortGsBillboards billboards[4];
    PortDrawParticle particles[4][4]; /* (each run's first four) */
} given;

void port_gs_model_vertices(uint64_t serial, const PortModelVertex *vertices, uint32_t count,
                            const float (*targets)[4], uint32_t target_count) {
    (void)vertices;
    (void)count;
    (void)targets;
    (void)target_count;
    given.vertices++;
    given.vertices_serial = serial;
}

void port_gs_model_vertices_dropped(uint64_t serial) {
    (void)serial;
    given.dropped++;
}

void port_gs_model_texture(uint64_t serial, const uint32_t *texels, uint32_t width, uint32_t height, uint32_t levels) {
    given.textures++;
    given.texture_serial = serial;
    given.texture_width = width;
    given.texture_height = height;
    given.texture_levels = levels;
    given.texel0 = texels[0];
}

void port_gs_model_texture_dropped(uint64_t serial) {
    (void)serial;
    given.textures_dropped++;
}

void port_gs_model(const PortModelSetup *setup, PortGsModelPlace *place) {
    given.setups++;
    given.setup = *setup;
    given.place = *place;
}

void port_gs_model_animation(const PortGsAnimation *animation) {
    given.animations++;
    given.animation = *animation;
}

void port_gs_billboards(PortGsBillboards *billboards) {
    if (given.billboard_runs < 4) {
        uint32_t n = billboards->particle_count < 4 ? billboards->particle_count : 4;

        given.billboards[given.billboard_runs] = *billboards;
        memcpy(given.particles[given.billboard_runs], billboards->particles, n * sizeof(PortDrawParticle));
    }
    given.billboard_runs++;
}

void port_gs_model_batch(const PortGsModelBatch *batch) {
    if (given.batches < 8) {
        given.batch[given.batches] = *batch;
    }
    given.batches++;
}

/* whether two blocks of 32-bit fields hold the same bits, field by field */
static int same_words(const void *a, const void *b, size_t bytes) {
    for (size_t at = 0; at + 4 <= bytes; at += 4) {
        uint32_t x, y;

        memcpy(&x, (const uint8_t *)a + at, 4);
        memcpy(&y, (const uint8_t *)b + at, 4);
        if (x != y) {
            return 0;
        }
    }
    return 1;
}

/* ---- A texture's table, as the game's files hold it (port/include/port/model_textures.h): a 4 x 4 PSMCT32
   texture's one level, its texels first + i ------------------------------------------------------------------------ */
#define TEXTURE_TABLE_BYTES (16 + 16 * 8 + 64)
static uint8_t texture_table[TEXTURE_TABLE_BYTES];
static uint8_t light_map_table[TEXTURE_TABLE_BYTES];
static uint8_t billboard_table[TEXTURE_TABLE_BYTES];

static PortDrawTexture make_texture(uint8_t *table, uint32_t first) {
    static const uint32_t chain[8][4] = {
        {0x6000000Bu, 0, 0, 0},           {0, 0, 0, 0x5100000Au},   {4, 0x10000000u, 0xE, 0},
        {0xFFFFFFFFu, 0xFFFFFFFFu, 0x3F, 0}, {0, 0, 0x51, 0}, {4, 4, 0x52, 0}, {0, 0, 0x53, 0},
        {0x8004u, 0x08000000u, 0, 0},
    };
    PortDrawTexture t;

    memcpy(table + 16, chain, sizeof(chain));
    for (uint32_t i = 0; i < 16; i++) {
        uint32_t texel = first + i;

        memcpy(table + 16 + sizeof(chain) + (size_t)4 * i, &texel, 4);
    }
    memset(&t, 0, sizeof(t));
    t.table_sent = table;
    t.level_offset[0] = 16;
    t.tex0 = (uint64_t)2 << 26 | (uint64_t)2 << 30; /* PSMCT32, 4 x 4 */
    return t;
}

/* ---- A frame as the game builds it, and its chain run -------------------------------------------------------- */
static uint32_t camera_mark, fog_mark, record_mark, batch_marks[2];

static void build(const PortModelSample *s, PortDrawBatch b, uint32_t batch_count) {
    const PortDrawPointLight *points[PORT_DRAW_POINT_LIGHTS];

    for (uint32_t i = 0; i < PORT_DRAW_POINT_LIGHTS; i++) {
        points[i] = &s->point_lights[i];
    }
    camera_mark = port_draw_camera(s->camera, &s->view);
    fog_mark = port_draw_fog(&s->fog);
    port_draw_waves(&s->waves);
    port_draw_point_lights(points, s->record.point_light_count);
    port_draw_effect_colour(s->effect_colour);
    record_mark = port_draw_model(&s->record);
    for (uint32_t n = 0; n < batch_count; n++) {
        batch_marks[n] = port_draw_batch(&b);
    }
    port_draw_frame_sent();
}

static void run(uint32_t batch_count) {
    port_draw_native_mark(camera_mark & 0xFFFF);
    port_draw_native_mark(fog_mark & 0xFFFF);
    port_draw_native_mark(record_mark & 0xFFFF);
    for (uint32_t n = 0; n < batch_count; n++) {
        port_draw_native_mark(batch_marks[n] & 0xFFFF);
    }
}

/* A billboard draw of five particles: two textured strips, one not shown, then an untextured one and a textured
   one again (a run each) */
static void check_billboards(const PortModelSample *s) {
    PortDrawParticle particles[5];
    PortDrawBillboards draw;
    uint32_t mark;
    PortDrawNativeTally before = port_draw_native_tally(), t;

    memset(particles, 0, sizeof(particles));
    for (int i = 0; i < 5; i++) {
        particles[i].place[0] = (float)i;
        particles[i].size[0] = particles[i].size[1] = 8.0f;
        particles[i].colour = 0x40804020u + (uint32_t)i;
        particles[i].flags = 0x150u | PORT_DRAW_PARTICLE_SHOWN; /* TME, ABE, FST */
    }
    particles[2].flags &= ~PORT_DRAW_PARTICLE_SHOWN;
    particles[3].flags = 0x40u | PORT_DRAW_PARTICLE_SHOWN; /* ABE alone */
    memset(&draw, 0, sizeof(draw));
    draw.raise = 200.0f;
    draw.texture = make_texture(billboard_table, 0x10203040u);
    draw.pixels.depth_test = PORT_DEPTH_TEST_GREATER;
    draw.pixels.blend[0] = 0;
    draw.pixels.blend[1] = 1;
    draw.pixels.blend[3] = 1;

    memset(&given, 0, sizeof(given));
    camera_mark = port_draw_camera(s->camera, &s->view);
    mark = port_draw_billboards(&draw);
    CHECK(mark != 0);
    for (int i = 0; i < 5; i++) {
        port_draw_particle(&particles[i]);
    }
    particles[0].colour = 0x7F000000u; /* (by reference: as the frame sends it) */
    port_draw_frame_sent();
    port_draw_native_mark(camera_mark & 0xFFFF);
    port_draw_native_mark(mark & 0xFFFF);

    CHECK(given.billboard_runs == 3);
    CHECK(given.billboards[0].particle_count == 2 && given.billboards[0].prim == 0x154u);
    CHECK(given.billboards[1].particle_count == 1 && given.billboards[1].prim == 0x44u);
    CHECK(given.billboards[2].particle_count == 1 && given.billboards[2].prim == 0x154u);
    CHECK(given.particles[0][0].colour == 0x7F000000u && given.particles[0][1].place[0] == 1.0f);
    CHECK(given.particles[1][0].place[0] == 3.0f && given.particles[2][0].place[0] == 4.0f);
    CHECK(given.billboards[0].texture != 0 && given.billboards[0].texture == given.texture_serial);
    CHECK(given.billboards[1].texture == 0 && given.billboards[2].texture == given.texture_serial);
    CHECK(given.textures == 1 && given.texel0 == 0x10203040u); /* (decoded once) */
    CHECK(given.billboards[0].raise == 200.0f && given.billboards[0].pixels.depth_test == PORT_DEPTH_TEST_GREATER);
    CHECK(same_words(given.billboards[0].camera, s->camera, sizeof(given.billboards[0].camera)));
    CHECK(same_words(given.billboards[0].view, s->view, sizeof(given.billboards[0].view)));
    t = port_draw_native_tally();
    CHECK(t.billboards - before.billboards == 3 && t.particles - before.particles == 4);
    CHECK(t.billboards_textured_by_gs == before.billboards_textured_by_gs && t.particles_fogged == before.particles_fogged);
}

int main(void) {
    PortModelSample s = port_model_sample(7);
    PortDrawBatch b = s.batch;
    PortModelState state;
    PortModelSetup expected;
    PortDrawNativeTally t;

    s.record.identity = &s; /* (any place: handed on as it is) */
    s.record.mesh = 3;
    b.file = s.block;
    b.vertices_sent = s.block;
    b.pass = PORT_PASS_CLIPPED;
    b.prim = PORT_PRIM_GOURAUD | PORT_PRIM_TEXTURED | PORT_PRIM_FOG;
    b.texture = make_texture(texture_table, 0x80000000u);

    /* off: no MARK for a batch (VU1 draws it) */
    CHECK(!port_draw_native_on());
    port_draw_model(&s.record);
    CHECK(port_draw_batch(&b) == 0);

    port_draw_set_native(1);
    CHECK(port_draw_native_on() && port_draw_records_on());

    /* two batches: the set-up once, from the chain's camera and fog; the conversion handed over once */
    build(&s, b, 2);
    CHECK((batch_marks[0] & 0xFF00C000u) == 0x0700C000u && (batch_marks[1] & 0x3FFFu) == 1);
    CHECK((camera_mark & 0xC000u) == 0x8000u && (record_mark & 0x8000u) == 0);
    run(2);
    state = port_model_sample_state(&s);
    expected = port_model_setup(&state);
    CHECK(given.setups == 1);
    CHECK(same_words(&given.setup, &expected, sizeof(expected)));
    /* its place: the record's identity, mesh and bones, the chain's camera and view */
    CHECK(given.place.identity == (uint64_t)(uintptr_t)s.record.identity && given.place.mesh == s.record.mesh);
    CHECK(given.place.bone_count == s.record.bone_count);
    CHECK(same_words(given.place.bones, s.record.bones, sizeof(given.place.bones)));
    CHECK(same_words(given.place.camera, s.camera, sizeof(given.place.camera)));
    CHECK(same_words(given.place.view, s.view, sizeof(given.place.view)));
    CHECK(given.vertices == 1);
    CHECK(given.batches == 2);
    CHECK(given.batch[0].vertices == given.vertices_serial && given.batch[1].vertices == given.vertices_serial);
    CHECK(given.batch[0].pass == PORT_MODEL_LIT);
    /* its texture decoded from its table, handed over once, named by both */
    CHECK(given.textures == 1 && given.texture_serial != 0);
    CHECK(given.texture_width == 4 && given.texture_height == 4 && given.texture_levels == 1);
    CHECK(given.texel0 == 0x80000000u);
    CHECK(given.batch[0].texture == given.texture_serial && given.batch[1].texture == given.texture_serial);
    CHECK(given.batch[0].prim == (4u | (PORT_PRIM_GOURAUD | PORT_PRIM_TEXTURED | PORT_PRIM_FOG) << 3));
    {
        PortModelMaterial m = port_model_material(&b, s.effect_colour);
        CHECK(same_words(given.batch[0].material, m.rows, sizeof(m.rows)));
    }

    /* the light map's batch: the lit pass, then the light-mapped one with the light map's PRIM; the inside one */
    memset(&given, 0, sizeof(given));
    b.pass = PORT_PASS_LIGHT_MAP;
    build(&s, b, 1);
    run(1);
    CHECK(given.setups == 1 && given.batches == 2 && given.vertices == 0); /* (converted already) */
    CHECK(given.batch[0].pass == PORT_MODEL_LIT && given.batch[1].pass == PORT_MODEL_LIGHT_MAPPED);
    CHECK(given.batch[1].prim == 0x25C);
    /* (the lit pass samples the batch's texture; with no light map in the record, the light-mapped one the GS's, by
       its registers) */
    CHECK(given.textures == 0 && given.batch[0].texture != 0 && given.batch[1].texture == 0);
    CHECK(given.batch[0].has_pixels && !given.batch[1].has_pixels);
    /* with the light map: decoded, handed over once, named by the light-mapped pass, drawn by the record's pixels */
    memset(&given, 0, sizeof(given));
    b.light_map = make_texture(light_map_table, 0x80102030u);
    b.light_map_pixels.depth_test = 1;
    b.light_map_pixels.blend[1] = PORT_BLEND_NONE;
    b.light_map_pixels.blend[3] = PORT_BLEND_DESTINATION;
    build(&s, b, 1);
    run(1);
    CHECK(given.batches == 2 && given.textures == 1 && given.texel0 == 0x80102030u);
    CHECK(given.batch[1].texture == given.texture_serial && given.batch[0].texture != given.texture_serial);
    CHECK(given.batch[1].has_pixels && memcmp(&given.batch[1].pixels, &b.light_map_pixels, sizeof(b.light_map_pixels)) == 0);
    t = port_draw_native_tally();
    CHECK(t.light_maps == 1 && t.light_mapped == 1 && t.light_mapped_by_gs == 1);
    memset(&b.light_map, 0, sizeof(b.light_map));
    memset(&given, 0, sizeof(given));
    b.pass = PORT_PASS_INSIDE;
    build(&s, b, 1);
    run(1);
    CHECK(given.batches == 1 && given.batch[0].pass == PORT_MODEL_INSIDE);
    /* untextured: no texture named */
    memset(&given, 0, sizeof(given));
    b.prim = PORT_PRIM_GOURAUD;
    build(&s, b, 1);
    run(1);
    CHECK(given.batches == 1 && given.batch[0].texture == 0 && given.textures == 0);
    b.prim = PORT_PRIM_GOURAUD | PORT_PRIM_TEXTURED;

    /* an animated texture: handed over where its MARK is met, its layer 0's texture decoded and named, its layer 1
       (no texture of a file's) left out; then a batch that binds it names it */
    {
        static PortDrawAnimation a;
        static uint8_t layer_table[TEXTURE_TABLE_BYTES];
        uint32_t mark;

        memset(&a, 0, sizeof(a));
        a.slot = 2;
        a.width = a.height = 4;
        a.tex1 = 0x60;
        a.vram_base = 0x2340;
        a.layer_count = 2;
        a.layers[0].texture = make_texture(layer_table, 0x80405060u);
        a.layers[0].texture.tex1 = 0x20;
        a.layers[0].colour = 0x80808080u;
        a.layers[0].prim = PORT_PRIM_GOURAUD | PORT_PRIM_TEXTURED;
        a.layers[0].sprite_count = 1;
        a.layers[0].sprites[0].x1 = a.layers[0].sprites[0].y1 = 4.0f;
        a.layers[0].sprites[0].u0 = 1.5f;
        a.layers[1].prim = PORT_PRIM_GOURAUD | PORT_PRIM_TEXTURED | PORT_PRIM_BLEND;
        a.layers[1].sprite_count = 1;
        memset(&given, 0, sizeof(given));
        mark = port_draw_animation(&a);
        CHECK((mark & 0xFF00C000u) == 0x07008000u); /* (a piece of the chain's state) */
        port_draw_frame_sent();
        port_draw_native_mark(mark & 0xFFFF);
        CHECK(given.animations == 1 && given.textures == 1 && given.texel0 == 0x80405060u);
        CHECK(given.animation.slot == 2 && given.animation.width == 4 && given.animation.height == 4);
        CHECK(given.animation.tex1 == 0x60 && given.animation.vram_base == 0x2340);
        CHECK(given.animation.layer_count == 1 && given.animation.layers[0].texture == given.texture_serial);
        CHECK(given.animation.layers[0].tex1 == 0x20 && given.animation.layers[0].colour == 0x80808080u);
        CHECK(given.animation.layers[0].sprite_count == 1 && given.animation.layers[0].sprites[0].u0 == 1.5f);
        t = port_draw_native_tally();
        CHECK(t.animations == 1 && t.layers_not_decoded == 1);

        memset(&given, 0, sizeof(given));
        b.texture.animation = 3; /* (1 + its slot) */
        build(&s, b, 1);
        run(1);
        CHECK(given.batches == 1 && given.batch[0].texture == PORT_GS_ANIMATION_TEXTURE(2));
        CHECK(port_draw_native_tally().animated == 1);
        b.texture.animation = 0;
    }

    check_billboards(&s);

    /* a batch MARK beyond the record's batches: lost, nothing handed over */
    memset(&given, 0, sizeof(given));
    build(&s, b, 1);
    port_draw_native_mark(record_mark & 0xFFFF);
    port_draw_native_mark((batch_marks[0] + 5) & 0xFFFF);
    t = port_draw_native_tally();
    CHECK(t.lost == 1);
    CHECK(given.batches == 0 && given.setups == 0);

    /* unused for long enough, the conversion is dropped and the renderer told */
    for (int f = 0; f < PORT_MODEL_VERTICES_KEPT_FRAMES + 120; f++) {
        port_draw_frame_sent();
    }
    CHECK(given.dropped == 1);
    CHECK(given.textures_dropped == 4); /* (the batch's texture, the light map, the animation's layer, the billboards') */

    port_model_vertices_clear();
    port_model_textures_clear();
    if (failures != 0) {
        return EXIT_FAILURE;
    }
    printf("draw_native_test: all passed\n");
    return EXIT_SUCCESS;
}
