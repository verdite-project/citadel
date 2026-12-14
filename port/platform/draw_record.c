/* The draw records (port/include/port/draw_record.h): kept in rings (the records, their batches, the chain's state:
   cameras and fogs, and the point lights sent), long enough for the check to meet them when the frame's chain runs
   (the frame they were made in; a frame has a few hundred records and a few thousand batches at most: the draw
   census, docs/plans/native-renderer.md), the animated textures (at most 4 a frame) and the billboard draws and
   their particles (4a), the kagg records and their triangles (4c), the 2D packets (5a, copied). What the game sends
   by reference (cameras, the default fog, the point lights, the particles, the triangles) is read at
   port_draw_frame_sent. One thread: the game's. */
#include <stdlib.h>
#include <string.h>

#include "draw_record_internal.h"
#include "port/draw_record.h"

#define RECORDS 4096u /* powers of two that divide 32768 (a record's MARK has 15 bits) and 16384 (a state's, 14) */
#define STATES 4096u
#define BATCHES 65536u
#define POINT_LIGHT_SETS 4096u
#define ANIMATIONS 16u /* four frames' */
#define BILLBOARD_DRAWS 1024u
#define PARTICLES 32768u
#define SHADOWS 1024u
#define SHADOW_TRIANGLES 65536u
#define FLATS 1024u /* a frame's 2D packets: 14-191 in the census's areas, more in a menu */
#define VIF_MARK 0x07000000u
#define MARK_BITS 0x7FFFu
#define STATE_MARK_BITS 0x3FFFu
#define BATCH_MARK_BITS 0x3FFFu

static DrawRecordKept records[RECORDS];
static DrawBatchKept batches[BATCHES];
static DrawStateKept states[STATES];
static DrawPointLightsKept point_light_sets[POINT_LIGHT_SETS];
static PortDrawAnimation animations[ANIMATIONS];
static uint32_t animation_serial;
static DrawBillboardsKept billboard_draws[BILLBOARD_DRAWS];
static uint32_t billboards_serial;
static struct {
    PortDrawParticle value;        /* as the frame sent it */
    const PortDrawParticle *at;    /* the game's (read when the frame is sent; the check looks again at the run) */
    int read;
} particles[PARTICLES];
static uint64_t particle_serial;
static uint64_t particles_read;    /* the serials below this one's are read */
static DrawShadowKept shadows[SHADOWS];
static uint32_t shadow_serial;
static uint32_t shadows_read;      /* the serials below this one's have their triangles copied */
static PortDrawShadowTriangle shadow_triangles[SHADOW_TRIANGLES];
static uint64_t shadow_triangle_serial;
static PortDrawFlat flats[FLATS];
static uint32_t flat_serial;
static uint32_t record_serial; /* the next one's */
static uint32_t records_sent;  /* the serials below this one's were made before the frame was last sent */
static uint64_t batch_serial;
static uint32_t state_serial;
static uint64_t point_light_serial;
static uint32_t states_read;           /* the serials below these are read */
static uint64_t point_light_sets_read;
static int native; /* --draw native: the renderer draws the batches, not VU1 */

/* the state set last */
static struct {
    PortDrawWaves waves;
    int32_t effect_colour[4];
} state;

int port_draw_records_on(void) {
    return native || port_draw_check_on();
}

void port_draw_set_native(int on) {
    native = on != 0;
}

int port_draw_native_on(void) {
    return native;
}

/* the next state's slot, cleared; NULL when records are off */
static DrawStateKept *new_state(DrawStateKind kind) {
    DrawStateKept *kept;

    if (!port_draw_records_on()) {
        return NULL;
    }
    kept = &states[state_serial % STATES];
    memset(kept, 0, sizeof(*kept));
    kept->kind = kind;
    kept->serial = state_serial++;
    return kept;
}

static uint32_t state_mark(const DrawStateKept *kept) {
    return kept == NULL ? 0 : VIF_MARK | DRAW_MARK_STATE | (kept->serial & STATE_MARK_BITS);
}

uint32_t port_draw_camera(const PortDrawMatrix matrices[4], const PortDrawMatrix *view) {
    DrawStateKept *kept = new_state(DRAW_STATE_CAMERA);

    if (kept != NULL) {
        kept->matrices_at = matrices;
        kept->view_at = view;
        kept->has_view = view != NULL;
    }
    return state_mark(kept);
}

uint32_t port_draw_fog(const PortDrawFog *fog) {
    DrawStateKept *kept = new_state(DRAW_STATE_FOG);

    if (kept != NULL) {
        kept->fog = *fog;
    }
    return state_mark(kept);
}

uint32_t port_draw_fog_at(const PortDrawFog *fog) {
    DrawStateKept *kept = new_state(DRAW_STATE_FOG);

    if (kept != NULL) {
        kept->fog_at = fog;
    }
    return state_mark(kept);
}

uint32_t port_draw_animation(const PortDrawAnimation *animation) {
    DrawStateKept *kept = new_state(DRAW_STATE_ANIMATION);

    if (kept != NULL) {
        animations[animation_serial % ANIMATIONS] = *animation;
        kept->animation = animation_serial++;
    }
    return state_mark(kept);
}

uint32_t port_draw_billboards(const PortDrawBillboards *billboards) {
    DrawStateKept *kept = new_state(DRAW_STATE_BILLBOARDS);
    DrawBillboardsKept *draw;

    if (kept == NULL) {
        return 0;
    }
    draw = &billboard_draws[billboards_serial % BILLBOARD_DRAWS];
    draw->draw = *billboards;
    draw->serial = billboards_serial;
    draw->particle_count = 0;
    draw->first_particle = particle_serial;
    kept->billboards = billboards_serial++;
    return state_mark(kept);
}

void port_draw_particle(const PortDrawParticle *particle) {
    DrawBillboardsKept *draw;

    if (!port_draw_records_on() || billboards_serial == 0) {
        return;
    }
    draw = &billboard_draws[(billboards_serial - 1) % BILLBOARD_DRAWS];
    particles[particle_serial % PARTICLES].at = particle;
    particles[particle_serial % PARTICLES].read = 0;
    particle_serial++;
    draw->particle_count++;
}

uint32_t port_draw_shadow(const PortDrawShadow *shadow) {
    DrawStateKept *kept = new_state(DRAW_STATE_SHADOW);
    DrawShadowKept *k;

    if (kept == NULL) {
        return 0;
    }
    k = &shadows[shadow_serial % SHADOWS];
    memset(k, 0, sizeof(*k));
    k->shadow = *shadow;
    k->serial = shadow_serial;
    kept->shadow = shadow_serial++;
    return state_mark(kept);
}

uint32_t port_draw_shadow_stretch(const PortDrawShadowStretch *stretch) {
    DrawStateKept *kept = new_state(DRAW_STATE_SHADOW_STRETCH);

    if (kept == NULL) {
        return 0;
    }
    kept->shadow_colour = stretch->colour;
    return state_mark(kept);
}

uint32_t port_draw_flat(const PortDrawFlat *flat) {
    DrawStateKept *kept = new_state(DRAW_STATE_FLAT);

    if (kept == NULL) {
        return 0;
    }
    flats[flat_serial % FLATS] = *flat;
    if (flats[flat_serial % FLATS].vertex_count > PORT_DRAW_FLAT_VERTICES) {
        flats[flat_serial % FLATS].vertex_count = PORT_DRAW_FLAT_VERTICES;
    }
    kept->flat = flat_serial++;
    return state_mark(kept);
}

/* a kagg record's triangles copied into the ring */
static void copy_triangles(DrawShadowKept *k) {
    uint32_t count = k->shadow.corners_sent != NULL ? k->shadow.triangle_count : 0;

    if (count > SHADOW_TRIANGLES) {
        count = SHADOW_TRIANGLES;
    }
    k->first_triangle = shadow_triangle_serial;
    k->triangle_count = count;
    for (uint32_t n = 0; n < count; n++) {
        PortDrawShadowTriangle *t = &shadow_triangles[shadow_triangle_serial++ % SHADOW_TRIANGLES];
        const int16_t *from = k->shadow.corners_sent + (size_t)n * 12;

        for (int i = 0; i < 12; i++) {
            t->corners[i / 4][i % 4] = from[i]; /* (VIF's V4-16 unpack: each widened, its sign kept) */
        }
    }
    k->read = 1;
}

void port_draw_waves(const PortDrawWaves *waves) {
    state.waves = *waves;
}

void port_draw_point_lights(const PortDrawPointLight *const lights[], uint32_t count) {
    DrawPointLightsKept *kept;

    if (!port_draw_records_on()) {
        return;
    }
    if (count > PORT_DRAW_POINT_LIGHTS) {
        count = PORT_DRAW_POINT_LIGHTS;
    }
    kept = &point_light_sets[point_light_serial % POINT_LIGHT_SETS];
    memset(kept, 0, sizeof(*kept));
    memcpy(kept->at, lights, count * sizeof(*lights));
    kept->count = count;
    point_light_serial++;
}

void port_draw_effect_colour(const int32_t colour[4]) {
    memcpy(state.effect_colour, colour, sizeof(state.effect_colour));
}

/* the cameras and point lights sent since the last frame: their values now */
static void read_references(void) {
    for (; states_read < state_serial; states_read++) {
        DrawStateKept *kept = &states[states_read % STATES];

        if (state_serial - states_read > STATES) {
            continue; /* (overwritten: more in a frame than kept) */
        }
        if (kept->matrices_at != NULL) {
            memcpy(kept->matrices, kept->matrices_at, sizeof(kept->matrices));
        }
        if (kept->view_at != NULL) {
            memcpy(kept->view, kept->view_at, sizeof(kept->view));
        }
        if (kept->fog_at != NULL) {
            kept->fog = *kept->fog_at;
        }
        kept->matrices_at = NULL;
        kept->view_at = NULL;
        kept->fog_at = NULL;
        kept->read = 1;
    }
    for (; point_light_sets_read < point_light_serial; point_light_sets_read++) {
        DrawPointLightsKept *kept = &point_light_sets[point_light_sets_read % POINT_LIGHT_SETS];

        if (point_light_serial - point_light_sets_read > POINT_LIGHT_SETS) {
            continue;
        }
        for (uint32_t n = 0; n < kept->count; n++) {
            kept->lights[n] = *kept->at[n]; /* (at stays: the check looks again when the chain runs) */
        }
        kept->read = 1;
    }
    if (particle_serial - particles_read > PARTICLES) {
        particles_read = particle_serial - PARTICLES; /* (more in a frame than kept) */
    }
    for (; particles_read < particle_serial; particles_read++) {
        uint64_t slot = particles_read % PARTICLES;

        if (particles[slot].at != NULL) {
            particles[slot].value = *particles[slot].at;
            particles[slot].read = 1;
        }
    }
    if (shadow_serial - shadows_read > SHADOWS) {
        shadows_read = shadow_serial - SHADOWS;
    }
    for (; shadows_read < shadow_serial; shadows_read++) {
        copy_triangles(&shadows[shadows_read % SHADOWS]);
    }
}

void port_draw_frame_sent(void) {
    if (!port_draw_records_on()) {
        return;
    }
    read_references();
    records_sent = record_serial;
    if (port_draw_check_on()) {
        draw_record_check_frame();
    }
    if (native) {
        draw_native_frame();
    }
}

void port_draw_moved(const void *from, const void *to, uint32_t bytes) {
    uintptr_t start = (uintptr_t)from;
    uint32_t serial = record_serial - records_sent > RECORDS ? record_serial - RECORDS : records_sent;

    if (!port_draw_records_on()) {
        return;
    }
    for (; serial != record_serial; serial++) {
        PortDrawRecord *record = &records[serial % RECORDS].record;
        uintptr_t at = (uintptr_t)record->identity;

        if (at >= start && at - start < bytes) {
            record->identity = (const uint8_t *)to + (at - start);
        }
    }
}

uint32_t port_draw_model(const PortDrawRecord *record) {
    DrawRecordKept *kept;

    if (!port_draw_records_on()) {
        return 0;
    }
    kept = &records[record_serial % RECORDS];
    kept->record = *record;
    kept->waves = state.waves;
    kept->point_lights = point_light_serial; /* (0: none sent yet; else the set before it, serial - 1) */
    kept->serial = record_serial;
    kept->batch_count = 0;
    kept->first_batch = batch_serial;
    record_serial++;
    return VIF_MARK | (kept->serial & MARK_BITS);
}

uint32_t port_draw_batch(const PortDrawBatch *batch) {
    DrawRecordKept *kept;
    DrawBatchKept *slot;
    uint32_t n;

    if (!port_draw_records_on() || record_serial == 0) {
        return 0;
    }
    kept = &records[(record_serial - 1) % RECORDS];
    slot = &batches[batch_serial % BATCHES];
    slot->batch = *batch;
    memcpy(slot->effect_colour, state.effect_colour, sizeof(slot->effect_colour));
    batch_serial++;
    n = kept->batch_count++;
    return native ? VIF_MARK | DRAW_MARK_BATCH | (n & BATCH_MARK_BITS) : 0;
}

const DrawRecordKept *draw_record_find(uint32_t mark) {
    const DrawRecordKept *kept = &records[(mark & MARK_BITS) % RECORDS];

    if (!DRAW_MARK_IS_RECORD(mark) || record_serial == 0 || (kept->serial & MARK_BITS) != (mark & MARK_BITS) ||
        kept->serial >= record_serial || record_serial - kept->serial > RECORDS) {
        return NULL;
    }
    return kept;
}

const DrawStateKept *draw_record_state(uint32_t mark) {
    const DrawStateKept *kept = &states[(mark & STATE_MARK_BITS) % STATES];

    if (!DRAW_MARK_IS(mark, DRAW_MARK_STATE) || state_serial == 0 ||
        (kept->serial & STATE_MARK_BITS) != (mark & STATE_MARK_BITS) ||
        kept->serial >= state_serial || state_serial - kept->serial > STATES) {
        return NULL;
    }
    return kept;
}

const DrawBatchKept *draw_record_batch(const DrawRecordKept *kept, uint32_t n) {
    uint64_t serial = kept->first_batch + n;

    if (n >= kept->batch_count || batch_serial - serial > BATCHES) {
        return NULL;
    }
    return &batches[serial % BATCHES];
}

const PortDrawAnimation *draw_record_animation(const DrawStateKept *kept) {
    if (kept->kind != DRAW_STATE_ANIMATION || animation_serial - kept->animation > ANIMATIONS) {
        return NULL;
    }
    return &animations[kept->animation % ANIMATIONS];
}

const DrawBillboardsKept *draw_record_billboards(const DrawStateKept *kept) {
    if (kept->kind != DRAW_STATE_BILLBOARDS || billboards_serial - kept->billboards > BILLBOARD_DRAWS) {
        return NULL;
    }
    return &billboard_draws[kept->billboards % BILLBOARD_DRAWS];
}

const PortDrawFlat *draw_record_flat(const DrawStateKept *kept) {
    if (kept->kind != DRAW_STATE_FLAT || flat_serial - kept->flat > FLATS) {
        return NULL;
    }
    return &flats[kept->flat % FLATS];
}

const PortDrawParticle *draw_record_particle(const DrawBillboardsKept *kept, uint32_t n) {
    uint64_t serial = kept->first_particle + n;

    if (n >= kept->particle_count || particle_serial - serial > PARTICLES || serial >= particles_read) {
        return NULL;
    }
    return &particles[serial % PARTICLES].value;
}

const PortDrawParticle *draw_record_particle_at(const DrawBillboardsKept *kept, uint32_t n) {
    uint64_t serial = kept->first_particle + n;

    if (n >= kept->particle_count || particle_serial - serial > PARTICLES) {
        return NULL;
    }
    return particles[serial % PARTICLES].at;
}

const DrawShadowKept *draw_record_shadow(const DrawStateKept *kept) {
    if (kept->kind != DRAW_STATE_SHADOW || shadow_serial - kept->shadow > SHADOWS) {
        return NULL;
    }
    return &shadows[kept->shadow % SHADOWS];
}

const PortDrawShadowTriangle *draw_record_shadow_triangle(const DrawShadowKept *kept, uint32_t n) {
    uint64_t serial = kept->first_triangle + n;

    if (!kept->read || n >= kept->triangle_count || shadow_triangle_serial - serial > SHADOW_TRIANGLES) {
        return NULL;
    }
    return &shadow_triangles[serial % SHADOW_TRIANGLES];
}

const DrawPointLightsKept *draw_record_point_lights(const DrawRecordKept *kept) {
    uint64_t serial;

    if (kept->point_lights == 0 || point_light_serial - (kept->point_lights - 1) > POINT_LIGHT_SETS) {
        return NULL;
    }
    serial = kept->point_lights - 1;
    return &point_light_sets[serial % POINT_LIGHT_SETS];
}

uint64_t draw_record_count(void) {
    return record_serial;
}

void draw_record_reset(void) {
    memset(records, 0, sizeof(records));
    memset(states, 0, sizeof(states));
    memset(point_light_sets, 0, sizeof(point_light_sets));
    memset(animations, 0, sizeof(animations));
    animation_serial = 0;
    memset(billboard_draws, 0, sizeof(billboard_draws));
    billboards_serial = 0;
    memset(particles, 0, sizeof(particles));
    particle_serial = 0;
    particles_read = 0;
    memset(shadows, 0, sizeof(shadows));
    shadow_serial = 0;
    shadows_read = 0;
    shadow_triangle_serial = 0;
    memset(flats, 0, sizeof(flats));
    flat_serial = 0;
    record_serial = 0;
    records_sent = 0;
    batch_serial = 0;
    state_serial = 0;
    point_light_serial = 0;
    states_read = 0;
    point_light_sets_read = 0;
    memset(&state, 0, sizeof(state));
}
