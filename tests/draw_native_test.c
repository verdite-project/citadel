/* --draw native's handling of the chain's MARKs (port/platform/draw_native.c): a record's set-up made from the
   chain's camera and fog where its first batch is met, and handed over once; each batch handed over with its
   conversion (the first time), pass, PRIM and material; the light map's batch as two passes; a batch MARK with no
   record counted lost; conversions dropped told to the renderer. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "draw_record_internal.h"
#include "port/draw_record.h"
#include "port/gs_backend.h"
#include "port/model_maths.h"
#include "port/model_samples.h"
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
    unsigned setups, batches, vertices, dropped;
    PortModelSetup setup;
    PortGsModelPlace place;
    PortGsModelBatch batch[8];
    uint64_t vertices_serial;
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

void port_gs_model(const PortModelSetup *setup, PortGsModelPlace *place) {
    given.setups++;
    given.setup = *setup;
    given.place = *place;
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
    memset(&given, 0, sizeof(given));
    b.pass = PORT_PASS_INSIDE;
    build(&s, b, 1);
    run(1);
    CHECK(given.batches == 1 && given.batch[0].pass == PORT_MODEL_INSIDE);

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

    port_model_vertices_clear();
    if (failures != 0) {
        return EXIT_FAILURE;
    }
    printf("draw_native_test: all passed\n");
    return EXIT_SUCCESS;
}
