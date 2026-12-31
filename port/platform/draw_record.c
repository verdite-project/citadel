/* The draw records (port/include/port/draw_record.h): kept in rings (the records, their batches, the chain's state:
   cameras and fogs, and the point lights sent), long enough for the check to meet them when the frame's chain runs
   (the frame they were made in; a frame has a few hundred records and a few thousand batches at most: the draw
   census, docs/plans/native-renderer.md). What the game sends by reference (cameras, the default fog, the point
   lights) is read at port_draw_frame_sent. One thread: the game's. */
#include <stdlib.h>
#include <string.h>

#include "draw_record_internal.h"
#include "draw_state.h"
#include "port/draw_record.h"
#include "port/draw_census.h"
#include "port/gs_backend.h"
#include "port/shadow_pass.h"
#include "port/ui_record.h"
#include "port/world_move.h"

#define RECORDS 4096u /* powers of two that divide 32768: a MARK's 15 bits name one slot */
#define STATES 4096u
#define BATCHES 65536u
#define POINT_LIGHT_SETS 4096u
#define VIF_MARK 0x07000000u
#define MARK_BITS 0x7FFFu
#define BILLBOARD_MARK (VIF_MARK | 0x10000u) /* MARK's unused NUM field distinguishes the effects */
#define PARTICLES 8192u
/* (NUM 2 and 4 to 8 are ui_record.h's, screen_pass.h's, draw_record.h's and shadow_pass.h's) */
#define BEAM_MARK (VIF_MARK | 0x90000u)
#define BEAMS 64u /* (a frame draws one) */
#define SKELETONS 2048u /* (a frame draws a few hundred models at most) */
#define JOINTS 32768u

typedef struct {
    const void *sprite;
    uint64_t identity, serial, frame;
    float bias;
    const PortModelTexture *texture;
    PortDrawMaterial surface;
} Billboard;

typedef struct {
    PortDrawBeam is;
    uint64_t serial, frame;
} Beam;

typedef struct {
    const uint8_t *block;
    uint32_t qwords, count;
    float extrusion[3], scale[2];
} ShadowBatch;

static ShadowBatch shadows[RECORDS];
static uint64_t shadow_serial;
static void (*draw_shadow)(const PortGsShadow *);

static Billboard particles[PARTICLES];
static uint64_t particle_serial, frames_sent;
static void (*draw_particle)(const PortGsBillboard *);

static Beam beams[BEAMS];
static uint64_t beam_serial;
static void (*render_beam)(const PortGsBeam *);

static DrawRecordKept records[RECORDS];
static DrawBatchKept batches[BATCHES];
static DrawStateKept states[STATES];
static DrawPointLightsKept point_light_sets[POINT_LIGHT_SETS];
typedef struct {
    PortDrawSkeleton is; /* (without its joints) */
    uint64_t first;      /* its first joint's serial */
} Skeleton;

static Skeleton skeletons[SKELETONS];
static PortDrawJoint joints[JOINTS];
static uint64_t skeleton_serial, joint_serial;
static uint64_t record_serial; /* the next one's */
static uint64_t batch_serial;
static uint64_t state_serial;
static uint64_t point_light_serial;
static uint64_t states_read;           /* the serials below these are read */
static uint64_t point_light_sets_read;

/* the state set last */
static struct {
    PortDrawWaves waves;
    int32_t effect_colour[4];
} state;

static void (*render)(const PortGsModel *);
static int also_vu1, compare_lighting, native_fog;
static int reference_only;
/* Positions immediately before the last send and at its end. A vblank
   can land with that DMA pending or the next layer chain already built. */
typedef struct DrawCursor {
    uint64_t records, batches, shadows, states, lights, particles, beams;
} DrawCursor;
static DrawCursor previous, submitted;
typedef struct DrawShadowPlan {
    uint64_t first, end, frame;
    PortGsShadowPass pass;
    int ready;
} DrawShadowPlan;

static DrawShadowPlan before_shadow, sent_shadow;
static int shadow_pass_active, shadow_pass_fallback;
static struct {
    PortDrawMatrix camera[4], view;
    PortDrawFog fog;
    uint32_t fog_rgb;
    int has_camera, has_view, has_fog, effect_reset;
    const Billboard *particle;
    const DrawRecordKept *record;
    PortDrawPointLight reference_lights[PORT_DRAW_POINT_LIGHTS];
    PortModelState inputs;
    PortModelSetup setup;
    uint32_t next;
    int ready, started;
} chain;

void port_draw_set_renderer(void (*draw)(const PortGsModel *), int need_packets) {
    render = draw;
    also_vu1 = need_packets || port_draw_check_on();
    const char *materials = getenv("STA_NATIVE_MATERIALS");
    compare_lighting = also_vu1 && materials && strcmp(materials, "0") == 0;
    native_fog = draw && !need_packets && (!materials || strcmp(materials, "0") != 0);
}

void port_draw_set_shadow_renderer(void (*draw)(const PortGsShadow *)) {
    draw_shadow = draw;
    shadow_pass_fallback = draw && getenv("STA_SHADOW_PASS_FALLBACK") != NULL;
}

void port_draw_set_billboard_renderer(void (*draw)(const PortGsBillboard *)) {
    draw_particle = draw;
}

int port_draw_billboards_on(void) {
    return draw_particle != NULL;
}

uint32_t port_draw_billboard(const void *sprite, uint64_t identity, float depth_bias, const PortModelTexture *texture) {
    if (!draw_particle || !sprite) {
        return 0;
    }
    uint64_t serial = particle_serial++;
    particles[serial % PARTICLES] = (Billboard){sprite, identity, serial, frames_sent, depth_bias, texture, {0}};
    return BILLBOARD_MARK | (uint32_t)(serial & 0xFFFFu);
}

void port_draw_billboard_material(uint32_t mark, const PortDrawMaterial *surface) {
    Billboard *p = &particles[mark % PARTICLES];
    if ((mark & 0xFFFF0000u) == BILLBOARD_MARK && (p->serial & 0xFFFFu) == (mark & 0xFFFFu)) {
        p->surface = *surface;
    }
}

void port_draw_set_beam_renderer(void (*draw)(const PortGsBeam *)) {
    render_beam = draw;
}

int port_draw_beams_on(void) {
    return render_beam != NULL;
}

uint32_t port_draw_beam(const PortDrawBeam *beam) {
    if (!render_beam) {
        return 0;
    }
    uint64_t serial = beam_serial++;
    beams[serial % BEAMS] = (Beam){*beam, serial, frames_sent};
    return BEAM_MARK | (uint32_t)(serial & 0xFFFFu);
}

/* STA_SAME_LIGHT, to compare whole pictures: the PS2's way of drawing gets the native fog, and native drawing the
   point lights as VU1 reads them, a frame ahead */
static int same_light(void) {
    static int same = -1;

    if (same < 0) {
        same = getenv("STA_SAME_LIGHT") != NULL;
    }
    return same;
}

int port_draw_blend_fog(float total) {
    return !(native_fog || same_light()) || total != 0.0f;
}

int port_draw_native_on(void) {
    return render != NULL;
}

int port_draw_records_on(void) {
    return render != NULL || draw_particle != NULL || port_draw_check_on();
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
    return kept == NULL ? 0 : VIF_MARK | DRAW_MARK_STATE | (kept->serial & MARK_BITS);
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

uint32_t port_draw_effect_reset(void) {
    return state_mark(new_state(DRAW_STATE_EFFECT_RESET));
}

void port_draw_fog_colour(uint32_t mark, uint32_t rgb) {
    if (mark && draw_record_state(mark)) {
        states[(mark & MARK_BITS) % STATES].fog_rgb = rgb & 0xFFFFFFu;
    }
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
}

/* File uploads use the queue's existing jump as an optional bypass. The frame that owns it
   has to be fully recorded, and the game's allocator must have dropped every file block before
   DMA (Vram_Reset). In particular an untyped bind anywhere keeps the slot's original upload. */
enum { FILE_SLOTS = 256, NATIVE = 1, SHARED = 2, ANIMATION_INPUT = 4, ANIMATION_OUTPUT = 8 };

typedef struct {
    uint8_t usage[FILE_SLOTS];
    uint32_t bytes[FILE_SLOTS], uploads[FILE_SLOTS];
    uint32_t expected;
    int consumer;
    int reset, active, animations;
    uint64_t first_record, first_particle, first_state;
} TexturePlan;

static TexturePlan building, sent;

static int transfers_enabled(void) {
    const char *materials = getenv("STA_NATIVE_MATERIALS");
    return render && !also_vu1 && (!materials || strcmp(materials, "0") != 0) &&
           !getenv("STA_TEXTURE_UPLOAD_FALLBACK") && !getenv("STA_MODEL_TEXTURE_FALLBACK") &&
           !getenv("STA_MODEL_TEXTURE_CHECK") && !getenv("STA_MATERIAL_CHECK");
}

void port_draw_texture_begin(void) {
    building = (TexturePlan){0};
    building.first_record = record_serial;
    building.first_state = state_serial;
    building.first_particle = particle_serial;
    building.animations = 1;
    building.active = transfers_enabled();
}

void port_draw_texture_native(uint32_t slot) {
    building.expected = slot;
    building.consumer = NATIVE;
}

void port_draw_animation_source(uint32_t slot) {
    building.expected = slot;
    building.consumer = ANIMATION_INPUT;
}

void port_draw_animation_target(uint32_t slot, int ready) {
    if (slot < FILE_SLOTS && ready) {
        building.usage[slot] |= ANIMATION_OUTPUT;
    } else {
        building.animations = 0;
    }
}

void port_draw_texture_bind(uint32_t slot) {
    if (slot < FILE_SLOTS) {
        building.usage[slot] |= building.consumer && slot == building.expected ? building.consumer : SHARED;
    }
    building.consumer = 0;
}

void port_draw_texture_reset(void) {
    building.reset = 1;
}

static void count_transfers(uint32_t count, uint32_t bytes, int skipped) {
    port_census_add(PORT_CENSUS_QUEUED_UPLOADS, count);
    port_census_add(PORT_CENSUS_QUEUED_BYTES, bytes);
    port_census_add(skipped ? PORT_CENSUS_SKIPPED_UPLOADS : PORT_CENSUS_TEXTURE_UPLOADS, count);
    port_census_add(skipped ? PORT_CENSUS_SKIPPED_BYTES : PORT_CENSUS_TEXTURE_BYTES, bytes);
}

void port_draw_texture_upload(uint32_t slot, uint32_t bytes) {
    if (building.active && slot < FILE_SLOTS) {
        building.bytes[slot] += bytes;
        building.uploads[slot]++;
    } else {
        count_transfers(1, bytes, 0);
    }
}

static int direct_slot(uint32_t slot) {
    const int users = sent.usage[slot];
    return sent.active && (users == NATIVE ||
            (sent.animations && (users & ANIMATION_INPUT) && !(users & SHARED)));
}

int port_draw_skip_texture(uint32_t mark) {
    uint32_t slot = mark & 0xFFFFu;
    if (mark == PORT_LIGHT_MAP_MARK) {
        count_transfers(1, 16 * 16 * 4, sent.active);
        return sent.active;
    }
    if (!sent.active) {
        return 0;
    }
    if (slot >= FILE_SLOTS) {
        return 0;
    }
    if ((mark & 0xFFFF0000u) == PORT_ANIMATION_MARK) {
        if (sent.animations && (sent.usage[slot] & ANIMATION_OUTPUT)) {
            port_census_add(PORT_CENSUS_SKIPPED_ANIMATIONS, 1);
            return 1;
        }
        return 0;
    }
    if ((mark & 0xFFFF0000u) != PORT_TEXTURE_MARK || !direct_slot(slot)) {
        return 0;
    }
    port_census_add(PORT_CENSUS_SKIPPED_BINDS, 1);
    return 1;
}

/* Resolve the complete frame before bypassing any of its transfers. A material may occur
   in another layer or be shared with a consumer that only understands the original packets. */
static void plan_transfers(void) {
    sent = building;
    building = (TexturePlan){0};
    if (!sent.active || !sent.reset || record_serial - sent.first_record > RECORDS ||
        particle_serial - sent.first_particle > PARTICLES || state_serial - sent.first_state > STATES) {
        sent.active = 0;
        return;
    }
    for (uint32_t i = 0; i < FILE_SLOTS; i++) {
        if ((sent.usage[i] & SHARED) && (sent.usage[i] & (ANIMATION_INPUT | ANIMATION_OUTPUT))) {
            sent.animations = 0;
        }
    }
    for (uint64_t i = sent.first_particle; i < particle_serial; i++) {
        const Billboard *p = &particles[i % PARTICLES];
        uint16_t flags;
        memcpy(&flags, (const uint8_t *)p->sprite + 44, sizeof(flags));
        if (!p->surface.valid || ((flags & 0x10u) && !p->texture)) {
            sent.active = 0;
            return;
        }
    }
    for (uint64_t i = sent.first_record; i < record_serial; i++) {
        const DrawRecordKept *k = &records[i % RECORDS];
        const PortDrawRecord *r = &k->record;
        const DrawPointLightsKept *lights = draw_record_point_lights(k);
        if (!k->batch_count) {
            continue;
        }
        if (!r->bone_count || r->bone_count > PORT_DRAW_BONES || r->morph_count >= PORT_DRAW_MORPH_WEIGHTS ||
            (r->point_light_count && (!lights || !lights->read || r->point_light_count > lights->count)) ||
            batch_serial - k->first_batch > BATCHES) {
            sent.active = 0;
            return;
        }
        for (uint32_t n = 0; n < k->batch_count; n++) {
            DrawBatchKept *item = &batches[(k->first_batch + n) % BATCHES];
            const PortDrawBatch *b = &item->batch;
            if (!b->surface.valid || (b->surface.textured && !b->texture) ||
                (b->material_rows != 4 && b->material_rows != 2 && b->material_rows != 0) ||
                (b->pass == PORT_PASS_LIGHT_MAP && !b->light_map) ||
                !b->vertices_sent || !b->vertex_qwords || b->vertex_count < 3) {
                sent.active = 0;
                return;
            }
            item->vertices = port_model_vertices(b->vertices_sent, b->vertex_qwords, b->vertex_count, r->vertex_format,
                                                (PortModelMorphLayout){r->morph_count, r->morph_mode});
            if (!item->vertices.vertices) {
                sent.active = 0;
                return;
            }
        }
    }
}

void port_draw_frame_sent(void) {
    port_world_frame_sent();
    port_ui_frame_sent();
    sent_shadow = before_shadow;
    before_shadow = (DrawShadowPlan){0};
    shadow_pass_active = 0;
    if (!port_draw_records_on()) {
        return;
    }
    read_references();
    chain.effect_reset = 0;
    previous = submitted;
    submitted = (DrawCursor){record_serial,      batch_serial,    shadow_serial, state_serial,
                             point_light_serial, particle_serial, beam_serial};
    frames_sent++;
    port_model_vertices_frame();
    port_model_texture_frame();
    plan_transfers();
    if (port_census_on()) {
        for (uint32_t i = 0; i < FILE_SLOTS; i++) {
            if (sent.uploads[i]) {
                count_transfers(sent.uploads[i], sent.bytes[i], direct_slot(i));
            }
        }
    }
    if (port_draw_check_on()) {
        draw_record_check_frame();
    }
}

/* NULL: none, or its joints are written over */
static const Skeleton *skeleton_of(uint64_t number) {
    const Skeleton *s = &skeletons[(number - 1) % SKELETONS];

    return number != 0 && number <= skeleton_serial && skeleton_serial - number < SKELETONS &&
                           joint_serial - s->first <= JOINTS
                   ? s
                   : NULL;
}

uint64_t port_draw_skeleton(const PortDrawSkeleton *skeleton) {
    const uint32_t count = skeleton->count;
    const size_t bytes = count * sizeof(joints[0]);
    const Skeleton *last = skeleton_of(skeleton_serial);
    const uint32_t to_end = JOINTS - (uint32_t)(joint_serial % JOINTS);

    if (!port_draw_records_on() || count == 0 || count > PORT_DRAW_JOINTS) {
        return 0;
    }
    if (last != NULL && last->is.identity == skeleton->identity && last->is.count == count &&
        last->is.motion == skeleton->motion && last->is.motion_s == skeleton->motion_s &&
        memcmp(&joints[last->first % JOINTS], skeleton->joints, bytes) == 0) {
        return skeleton_serial;
    }
    if (to_end < count) {
        joint_serial += to_end; /* (kept in one piece) */
    }
    skeletons[skeleton_serial % SKELETONS] = (Skeleton){*skeleton, joint_serial};
    skeletons[skeleton_serial % SKELETONS].is.joints = NULL;
    memcpy(&joints[joint_serial % JOINTS], skeleton->joints, bytes);
    joint_serial += count;
    return ++skeleton_serial;
}

uint32_t port_draw_model(const PortDrawRecord *record) {
    DrawRecordKept *kept;

    if (!port_draw_records_on()) {
        return 0;
    }
    kept = &records[record_serial % RECORDS];
    kept->record = *record;
    kept->frame = frames_sent;
    kept->waves = state.waves;
    kept->point_lights = point_light_serial; /* (0: none sent yet; else the set before it, serial - 1) */
    kept->serial = record_serial;
    kept->batch_count = 0;
    kept->first_shadow = shadow_serial;
    kept->shadow_count = 0;
    kept->first_batch = batch_serial;
    record_serial++;
    return VIF_MARK | (kept->serial & MARK_BITS);
}

void port_draw_shadow(const void *vertices_sent, uint32_t qwords, uint32_t count, const float dir[4],
                      uint32_t width, uint32_t height) {
    if (!draw_shadow || !record_serial) {
        return;
    }
    DrawRecordKept *k = &records[(record_serial - 1) % RECORDS];
    ShadowBatch *s = &shadows[shadow_serial++ % RECORDS];
    s->block = vertices_sent;
    s->qwords = qwords;
    s->count = count;
    for (int i = 0; i < 3; i++) {
        s->extrusion[i] = dir[i] * dir[3];
    }
    s->scale[0] = (float)width / 640.0f;
    s->scale[1] = (float)height / 448.0f;
    k->shadow_count++;
}

void port_draw_batch(const PortDrawBatch *batch) {
    DrawRecordKept *kept;
    DrawBatchKept *slot;

    if (!port_draw_records_on() || record_serial == 0) {
        return;
    }
    kept = &records[(record_serial - 1) % RECORDS];
    slot = &batches[batch_serial % BATCHES];
    slot->batch = *batch;
    slot->vertices = (PortModelBatchVertices){0};
    memcpy(slot->effect_colour, state.effect_colour, sizeof(slot->effect_colour));
    batch_serial++;
    kept->batch_count++;
}

const DrawRecordKept *draw_record_find(uint32_t mark) {
    const DrawRecordKept *kept = &records[(mark & MARK_BITS) % RECORDS];

    if ((mark & DRAW_MARK_STATE) || record_serial == 0 || (kept->serial & MARK_BITS) != (mark & MARK_BITS) ||
        kept->serial >= record_serial || record_serial - kept->serial > RECORDS) {
        return NULL;
    }
    return kept;
}

const DrawStateKept *draw_record_state(uint32_t mark) {
    const DrawStateKept *kept = &states[(mark & MARK_BITS) % STATES];

    if (!(mark & DRAW_MARK_STATE) || state_serial == 0 || (kept->serial & MARK_BITS) != (mark & MARK_BITS) ||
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

/* Keep the real tags as the fallback, including in a pending chain restored from a save state. A record's
   MARK and each MSCAL are ordering points, so a material change between two batches takes effect at exactly
   the same draw as in the packet path. Only a complete record can replace its VU1 programs. */
static int prepare(const DrawRecordKept *k);

/* Its MARK is all there is of a beam in the chain: drawn here, unless the mark is a stale or restored chain's */
static void draw_beam(uint32_t mark) {
    const Beam *b = &beams[mark % BEAMS];
    PortGsBeam draw = {0};

    if (!render_beam || b->serial >= beam_serial || (b->serial & 0xFFFFu) != mark || frames_sent - b->frame != 1 ||
        !chain.has_camera || !chain.has_view) {
        return;
    }
    draw.beam = b->is;
    memcpy(draw.camera, chain.camera, sizeof(draw.camera));
    memcpy(draw.view, chain.view, sizeof(draw.view));
    draw.prim = 4u | ((PORT_PRIM_GOURAUD | PORT_PRIM_BLEND) << 3); /* a strip, context 1 */
    /* source alpha of its colour, added; nearer than or at what is there; no depth of its own */
    draw.surface = (PortDrawMaterial){.valid = 1, .gouraud = 1, .blend = 1, .alpha_b = 2, .alpha_d = 1, .depth_test = 2};
    render_beam(&draw);
}

void port_draw_mark(uint32_t code) {
    uint32_t mark = code & 0xFFFFu;
    if ((code & 0xFFFF0000u) == BILLBOARD_MARK) {
        const Billboard *p = &particles[mark % PARTICLES];
        chain.particle = draw_particle && p->sprite && (p->serial & 0xFFFFu) == mark && frames_sent - p->frame == 1 &&
                         chain.has_camera && chain.has_view ? p : NULL;
        return;
    }
    if ((code & 0xFFFF0000u) == BEAM_MARK) {
        draw_beam(mark);
        return;
    }
    if (port_draw_check_on()) {
        port_draw_check_mark(mark);
    }
    if (!render && !draw_particle) {
        return;
    }
    if (mark & DRAW_MARK_STATE) {
        const DrawStateKept *s = draw_record_state(mark);

        if (!s || !s->read) {
            chain.has_camera = chain.has_view = chain.has_fog = 0;
        } else if (s->kind == DRAW_STATE_EFFECT_RESET) {
            chain.effect_reset = 1;
        } else if (s->kind == DRAW_STATE_FOG) {
            chain.fog = s->fog;
            chain.fog_rgb = s->fog_rgb;
            chain.has_fog = 1;
        } else {
            memcpy(chain.camera, s->matrices, sizeof(chain.camera));
            chain.has_camera = 1;
            if (s->has_view) {
                memcpy(chain.view, s->view, sizeof(chain.view));
                chain.has_view = 1;
            }
        }
    } else {
        chain.record = draw_record_find(mark);
        chain.ready = render && chain.record && prepare(chain.record);
        chain.started = 0;
        chain.next = 0;
    }
}

static const ShadowBatch *shadow_batch(const DrawRecordKept *k, uint32_t n) {
    return &shadows[(k->first_shadow + n) % RECORDS];
}

/* Each KAGG record starts with UNPACK V4-16 at TOP. The triangle corners are signed 12.4 and
   the fourth short is the bone. A different format leaves the complete mesh on the packet path. */
static int shadow_ready(const DrawRecordKept *k) {
    if (!draw_shadow || k->batch_count || shadow_serial - k->first_shadow > RECORDS) {
        return 0;
    }
    for (uint32_t n = 0; n < k->shadow_count; n++) {
        const ShadowBatch *s = shadow_batch(k, n);
        uint32_t code;

        if (!s->block || !s->count || s->count > PORT_SHADOW_TRIANGLES ||
            s->qwords != (4u + 24u * s->count + 15u) / 16u) {
            return 0;
        }
        memcpy(&code, s->block, sizeof(code));
        if (code != (0x6D008000u | (3u * s->count << 16))) {
            return 0;
        }
        for (uint32_t i = 0; i < 3u * s->count; i++) {
            uint16_t bone;
            memcpy(&bone, s->block + 10 + i * 8, sizeof(bone));
            if (bone >= k->record.bone_count) {
                return 0;
            }
        }
    }
    return 1;
}

uint32_t port_shadow_pass_begin(uint32_t width, uint32_t height, uint32_t depth_base, uint32_t depth_width_64,
                                uint32_t depth_psm) {
    if (!draw_shadow || also_vu1 || shadow_pass_fallback || before_shadow.pass.phase != PORT_GS_SHADOW_VOLUME) {
        return 0;
    }
    before_shadow.first = record_serial;
    before_shadow.frame = frames_sent;
    before_shadow.pass = (PortGsShadowPass){PORT_GS_SHADOW_BEGIN, width, height, depth_base, depth_width_64, depth_psm, 0};
    return PORT_SHADOW_BEGIN;
}

uint32_t port_shadow_pass_end(const float colour[4]) {
    uint32_t rgba = 0;

    if (before_shadow.pass.phase != PORT_GS_SHADOW_BEGIN || before_shadow.ready) {
        return 0;
    }
    for (uint32_t c = 0; c < 4; ++c) {
        if (!(colour[c] >= 0.0f && colour[c] <= 1.0f)) {
            return 0;
        }
        rgba |= (uint32_t)(colour[c] * (c == 3 ? 128.0f : 255.0f)) << (8 * c);
    }
    before_shadow.end = record_serial;
    before_shadow.pass.rgba = rgba;
    before_shadow.ready = 1;
    return PORT_SHADOW_END;
}

static int shadow_plan_ready(void) {
    if (!draw_shadow || also_vu1 || shadow_pass_fallback || !sent_shadow.ready || !chain.has_camera ||
        frames_sent - sent_shadow.frame != 1 || sent_shadow.end > submitted.records ||
        record_serial - sent_shadow.first > RECORDS) {
        return 0;
    }
    for (uint64_t i = sent_shadow.first; i < sent_shadow.end; ++i) {
        const DrawRecordKept *k = &records[i % RECORDS];
        if (k->serial != i || (k->shadow_count && !shadow_ready(k))) {
            return 0;
        }
    }
    return 1;
}

int port_shadow_pass_skip(uint32_t mark, uint32_t qwords) {
    if (mark == PORT_SHADOW_MASK) {
        if (shadow_pass_active && (qwords == 3 || qwords == 4)) {
            port_census_add(PORT_CENSUS_SHADOW_MASK_SKIPPED, 1);
            return 1;
        }
        return 0;
    }
    if (mark == PORT_SHADOW_BEGIN && qwords == 8) {
        shadow_pass_active = shadow_plan_ready();
    } else if (mark != PORT_SHADOW_END || qwords != 9) {
        return 0;
    }
    if (!shadow_pass_active) {
        return 0;
    }
    PortGsShadow boundary = {0};
    boundary.pass = sent_shadow.pass;
    if (mark == PORT_SHADOW_END) {
        boundary.pass.phase = PORT_GS_SHADOW_END;
        shadow_pass_active = 0;
        sent_shadow.ready = 0;
        port_census_add(PORT_CENSUS_SHADOW_PASSES, 1);
    }
    draw_shadow(&boundary);
    port_census_add(PORT_CENSUS_SHADOW_MASK_SKIPPED, 1);
    return 1;
}

/* Preflight the entire mesh before bypassing setup. The conversion cache owns the bytes
   until at least the next frame. */
static int prepare(const DrawRecordKept *k) {
    const PortDrawRecord *r = &k->record;
    const DrawPointLightsKept *lights = draw_record_point_lights(k);
    PortModelMorphLayout morph = {r->morph_count, r->morph_mode};

    if (!chain.has_camera || k->serial >= submitted.records || frames_sent - k->frame != 1 ||
        !r->bone_count || r->bone_count > PORT_DRAW_BONES) {
        return 0;
    }
    if (k->shadow_count) {
        return shadow_ready(k);
    }
    if (!chain.has_view || !chain.has_fog || !k->batch_count || r->morph_count >= PORT_DRAW_MORPH_WEIGHTS ||
        (r->point_light_count && (!lights || !lights->read || r->point_light_count > lights->count))) {
        return 0;
    }
    for (uint32_t i = 0; i < k->batch_count; i++) {
        const DrawBatchKept *kept = draw_record_batch(k, i);
        const PortDrawBatch *b = kept ? &kept->batch : NULL;

        if (!b || !b->vertices_sent || !b->vertex_qwords || b->vertex_count < 3 ||
            /* An effect can precede the first material bind (area 80). Its two rows are still zero,
               and its third is the effect colour, just as for a two-row bind. */
            (b->material_rows != 4 && b->material_rows != 2 && b->material_rows != 0)) {
            return 0;
        }
        if (!kept->vertices.vertices) {
            batches[(k->first_batch + i) % BATCHES].vertices =
                port_model_vertices(b->vertices_sent, b->vertex_qwords, b->vertex_count, r->vertex_format, morph);
        }
        if (!kept->vertices.vertices) {
            return 0;
        }
    }
    chain.inputs = (PortModelState){r, chain.camera, &chain.view, &chain.fog, &k->waves, lights ? lights->lights : NULL};
    /* VU1 sees the live double-buffered Glow table at DMA time. Match that
       input for the vertex comparison. Native motion keeps the frame's own
       lights, frozen when the game handed over the frame. */
    if ((compare_lighting || same_light()) && r->point_light_count && lights) {
        for (uint32_t i = 0; i < r->point_light_count; ++i) {
            chain.reference_lights[i] = *lights->at[i];
        }
        chain.inputs.point_lights = chain.reference_lights;
    }
    chain.setup = port_model_setup(&chain.inputs);
    return 1;
}

/* The setup packet's private inputs and the batches' strip and fan tags are consumed only by the model
   programs. Keep lights, materials and all other shared state for VU1 draws later in the chain. */
int port_draw_skip_upload(uint32_t code, uint32_t qwords) {
    if (also_vu1 || ((code >> 16) & 0xFFu) != qwords) {
        return 0;
    }
    if (chain.particle) {
        return code == 0x6C018000 || code == 0x6C01C001 || code == 0x6C03C002;
    }
    if (!chain.ready) {
        return 0;
    }
    if (chain.started) {
        if (chain.record->shadow_count) {
            return code == 0x6C228121;
        }
        return code == 0x6C028000 || code == 0x6C0200A6;
    }
    return code == 0x6C040018 || code == 0x6C04001C || code == 0x6C040020 || code == 0x6C040024 ||
           code == 0x6C010028 || code == 0x6C010029 || code == 0x6C010038 || code == 0x6C020038;
}

int port_draw_skip_vertices(const void *data, uint32_t qwords) {
    if (chain.started && !also_vu1) {
        if (chain.record->shadow_count) {
            const ShadowBatch *s = shadow_batch(chain.record, chain.next);
            return s->block == data && s->qwords == qwords;
        }
        const PortDrawBatch *b = &draw_record_batch(chain.record, chain.next)->batch;

        return b->vertices_sent == data && b->vertex_qwords == qwords;
    }
    return 0;
}

static void count_material(const PortDrawMaterial *m, const PortModelTexture *texture) {
    port_census_add(m->valid ? PORT_CENSUS_MATERIAL_NATIVE : PORT_CENSUS_MATERIAL_FALLBACK, 1);
    if (texture) {
        switch (texture->kind) {
        case PORT_TEXTURE_LIGHT_MAP: port_census_add(PORT_CENSUS_LIGHT_TEXTURE, 1); break;
        case PORT_TEXTURE_ANIMATED: port_census_add(PORT_CENSUS_ANIMATED_TEXTURE, 1); break;
        case PORT_TEXTURE_PALETTE16: port_census_add(PORT_CENSUS_PALETTE_TEXTURE, 1); break;
        default: break;
        }
    }
}

/* FX particles have their own generation identifier. Keep offscreen particles so pictures between can
   move them back into view. Only the game's disabled bit prevents submission here. */
static int draw_billboard(void) {
    const Billboard *p = chain.particle;
    PortGsBillboard draw;
    const uint8_t *src;
    uint16_t flags;

    chain.particle = NULL;
    if (!p) {
        if (draw_particle) {
            port_census_add(PORT_CENSUS_PARTICLES_FALLBACK, 1);
        }
        return 0;
    }
    src = p->sprite;
    memcpy(&flags, src + 44, sizeof(flags));
    if (flags & 0x800) {
        draw.identity = p->identity;
        memcpy(draw.camera, chain.camera, sizeof(draw.camera));
        memcpy(draw.view, chain.view, sizeof(draw.view));
        memcpy(draw.position, src, sizeof(draw.position));
        memcpy(&draw.cosine, src + 12, sizeof(draw.cosine));
        memcpy(draw.uv, src + 16, sizeof(draw.uv));
        memcpy(draw.size, src + 32, sizeof(draw.size));
        memcpy(&draw.rgba, src + 40, sizeof(draw.rgba));
        draw.prim = 4u | (flags & 0x7F8u);
        draw.flip_uv = !!(flags & 0x1000);
        draw.texture = (draw.prim & 0x10) ? p->texture : NULL;
        draw.surface = p->surface;
        draw.surface.gouraud = !!(flags & 8);
        draw.surface.textured = !!(flags & 16);
        draw.surface.fog = !!(flags & 32);
        draw.surface.blend = !!(flags & 64);
        draw.surface.uv = !!(flags & 256);
        draw.surface.fog_rgb = chain.fog_rgb;
        draw.surface.valid &= !draw.surface.textured || draw.texture != NULL;
        count_material(&draw.surface, draw.texture);
        draw.depth_bias = p->bias;
        draw.layer = 0;
        draw.view_fixed = 0;
        port_census_add(PORT_CENSUS_PARTICLES, 1);
        draw_particle(&draw);
    }
    if (!also_vu1) {
        port_census_add(PORT_CENSUS_PARTICLES_SKIPPED, 1);
    }
    reference_only = also_vu1;
    return !also_vu1;
}

static int draw_shadow_batch(const DrawRecordKept *k) {
    if (!chain.started || !k->shadow_count) {
        if (draw_shadow) {
            port_census_add(PORT_CENSUS_SHADOW_FALLBACK, 1);
        }
        return 0;
    }
    const ShadowBatch *s = shadow_batch(k, chain.next);
    PortGsShadow out = {0};
    out.identity = k->record.identity;
    out.mesh = k->record.mesh;
    out.batch = chain.next++;
    out.count = s->count;
    out.bone_count = k->record.bone_count;
    memcpy(out.bones, k->record.bones, sizeof(out.bones));
    memcpy(out.clip, chain.camera[1], sizeof(out.clip));
    memcpy(out.screen, chain.camera[2], sizeof(out.screen));
    memcpy(out.extrusion, s->extrusion, sizeof(out.extrusion));
    memcpy(out.scale, s->scale, sizeof(out.scale));
    for (uint32_t i = 0; i < 3 * s->count; i++) {
        int16_t v[4];
        memcpy(v, s->block + 4 + 8 * i, sizeof(v));
        for (int j = 0; j < 3; j++) {
            out.vertices[i].position[j] = v[j] / 16.0f;
        }
        out.vertices[i].bone = (uint16_t)v[3];
    }
    draw_shadow(&out);
    port_census_add(PORT_CENSUS_SHADOW_RECORDS, 1);
    if (!also_vu1) {
        port_census_add(PORT_CENSUS_SHADOW_SKIPPED, 1);
    }
    if (chain.next == k->shadow_count) {
        port_draw_chain_end();
    }
    reference_only = also_vu1;
    return !also_vu1;
}

int port_draw_skip_run(uint32_t pc) {
    const DrawRecordKept *k = chain.record;
    const DrawBatchKept *kept;
    const PortDrawBatch *b;
    PortGsModel draw = {0};

    if (pc == 0x678) {
        return draw_shadow_batch(k);
    }
    if (pc == 0x4EE) {
        return draw_billboard();
    }
    if (!render) {
        return 0;
    }
    /* The game can upload the bones and then cull every batch. When the shadow
       recorder is also active we know there is no later overlay consuming them. */
    if (pc == 0 && k && draw_shadow && !also_vu1 && k->serial < submitted.records &&
        frames_sent - k->frame == 1 && k->batch_count == 0 && k->shadow_count == 0) {
        port_census_add(PORT_CENSUS_EMPTY_SETUPS, 1);
        port_draw_chain_end();
        return 1;
    }
    if (pc == 0 && chain.ready) {
        chain.started = 1;
        if (!also_vu1) {
            port_census_add(PORT_CENSUS_RECORD_SKIPPED, 1);
        }
        return !also_vu1;
    }
    if (pc != 0x094 && pc != 0x096 && pc != 0x372) {
        return 0;
    }
    if (!chain.started || k->shadow_count) {
        port_census_add(PORT_CENSUS_RECORD_FALLBACK, 1);
        return 0;
    }
    port_census_add(PORT_CENSUS_RECORD_BATCHES, 1);
    if (!also_vu1) {
        port_census_add(PORT_CENSUS_RECORD_SKIPPED, 1);
    }
    kept = draw_record_batch(k, chain.next);
    b = &kept->batch;
    draw.setup = &chain.setup;
    draw.vertices = kept->vertices;
    chain.next++;
    draw.material = port_model_material(b, kept->effect_colour);
    draw.pass = b->pass == PORT_PASS_INSIDE ? PORT_MODEL_INSIDE : PORT_MODEL_LIT;
    draw.prim = 4u | (b->prim << 3); /* Gfx_InitGifTagTables: strip, context 1 */
    draw.identity = k->record.identity;
    draw.mesh = k->record.mesh;
    draw.batch = b->index;
    draw.serial = (uint32_t)k->serial;
    draw.state = &chain.inputs;
    if (skeleton_of(k->record.skeleton) != NULL) {
        const Skeleton *skeleton = skeleton_of(k->record.skeleton);

        draw.skeleton = skeleton->is;
        draw.skeleton.joints = &joints[skeleton->first % JOINTS];
    }
    if (b->prim & PORT_PRIM_TEXTURED) {
        draw.texture = b->texture;
        port_census_add(draw.texture ? PORT_CENSUS_MODEL_TEXTURE : PORT_CENSUS_MODEL_TEXTURE_FALLBACK, 1);
    }
    draw.surface = b->surface;
    if ((k->record.flags & PORT_DRAW_EFFECT) && chain.effect_reset) {
        draw.surface.depth_write = 0;
    }
    draw.surface.fog_rgb = chain.fog_rgb;
    count_material(&draw.surface, draw.texture);
    render(&draw);
    if (b->pass == PORT_PASS_LIGHT_MAP) {
        port_census_add(PORT_CENSUS_RECORD_LIGHT_MAP, 1);
        draw.texture = b->light_map;
        /* The game's second context (GsPkt_ResetFrame) adds the light texture by source alpha. An effect drawn before
           leaves its depth writes off (Gfx_ResetBlendState). */
        draw.surface = (PortDrawMaterial){.valid = draw.texture != NULL, .textured = 1, .gouraud = 1,
            .blend = 1, .alpha_b = 2, .alpha_d = 1, .depth_test = 2, .depth_write = !chain.effect_reset, .linear = 1,
            .texture_alpha = 1, .context = 1};
        count_material(&draw.surface, draw.texture);
        draw.pass = PORT_MODEL_LIGHT_MAPPED;
        draw.prim = 0x25C; /* mdl_light_tex_giftags: textured, blended, context 2 */
        render(&draw);
    }
    if (chain.next == k->batch_count) {
        port_draw_chain_end();
    }
    reference_only = also_vu1;
    return !also_vu1;
}

int port_draw_reference_only(void) {
    return reference_only;
}

void port_draw_run_end(void) {
    reference_only = 0;
}

void port_draw_chain_end(void) {
    chain.particle = NULL;
    chain.record = NULL;
    chain.ready = chain.started = 0;
}

void port_draw_forget(void) {
    draw_record_reset();
    port_model_texture_clear();
}

void draw_record_reset(void) {
    memset(records, 0, sizeof(records));
    memset(states, 0, sizeof(states));
    memset(point_light_sets, 0, sizeof(point_light_sets));
    memset(&chain, 0, sizeof(chain));
    building = sent = (TexturePlan){0};
    memset(particles, 0, sizeof(particles));
    shadow_serial = particle_serial = beam_serial = frames_sent = 0;
    reference_only = 0;
    before_shadow = sent_shadow = (DrawShadowPlan){0};
    shadow_pass_active = 0;
    previous = submitted = (DrawCursor){0};
    record_serial = 0;
    skeleton_serial = joint_serial = 0;
    batch_serial = 0;
    state_serial = 0;
    point_light_serial = 0;
    states_read = 0;
    point_light_sets_read = 0;
    memset(&state, 0, sizeof(state));
}

static uint64_t kept_from(uint64_t first, uint64_t end, uint64_t size) {
    return end > size && end - size > first ? end - size : first;
}

/* The skeletons the kept records name, from the first one's on (the numbers only rise) */
static int skeletons_state(PortStateIo *io, uint64_t first_record) {
    uint64_t number = 0;

    PORT_STATE(io, skeleton_serial);
    PORT_STATE(io, joint_serial);
    for (uint64_t i = first_record; i < record_serial && number == 0; i++) {
        number = records[i % RECORDS].record.skeleton;
    }
    if (number == 0) {
        return 1;
    }
    for (number = kept_from(number - 1, skeleton_serial, SKELETONS); number < skeleton_serial; number++) {
        Skeleton *s = &skeletons[number % SKELETONS];

        PORT_STATE(io, *s);
        if (s->is.count > PORT_DRAW_JOINTS || s->first % JOINTS + s->is.count > JOINTS) {
            return 0;
        }
        port_state_bytes(io, &joints[s->first % JOINTS], s->is.count * sizeof(joints[0]));
    }
    return 1;
}

/* Vblank is never inside a DMA transfer. The in-progress frame and the
   preceding send can still own live marks. Fixed-address EE references
   (camera, mesh and KAGG source, particles) are valid once game RAM and
   globals have been restored. Rebuild converted vertex blocks on demand. */
int port_draw_pending(PendingDrawState *s) {
    PortStateIo *io = s->io;
    PORT_STATE(io, frames_sent);
    PORT_STATE(io, previous);
    PORT_STATE(io, submitted);
    PORT_STATE(io, record_serial);
    PORT_STATE(io, batch_serial);
    PORT_STATE(io, shadow_serial);
    PORT_STATE(io, state_serial);
    PORT_STATE(io, point_light_serial);
    PORT_STATE(io, particle_serial);
    PORT_STATE(io, beam_serial);
    PORT_STATE(io, states_read);
    PORT_STATE(io, point_light_sets_read);
    PORT_STATE(io, state);
    PORT_STATE(io, building);
    PORT_STATE(io, sent);
    PORT_STATE(io, before_shadow);
    PORT_STATE(io, sent_shadow);
    PORT_STATE(io, chain.camera);
    PORT_STATE(io, chain.view);
    PORT_STATE(io, chain.fog);
    PORT_STATE(io, chain.fog_rgb);
    PORT_STATE(io, chain.has_camera);
    PORT_STATE(io, chain.has_view);
    PORT_STATE(io, chain.has_fog);
    PORT_STATE(io, chain.effect_reset);

    for (uint64_t i = kept_from(previous.records, record_serial, RECORDS); i < record_serial; ++i) {
        PORT_STATE(io, records[i % RECORDS]);
    }
    if (!skeletons_state(io, kept_from(previous.records, record_serial, RECORDS))) {
        return 0;
    }
    for (uint64_t i = kept_from(previous.states, state_serial, STATES); i < state_serial; ++i) {
        PORT_STATE(io, states[i % STATES]);
    }
    uint64_t first = previous.lights ? previous.lights - 1 : 0;
    for (uint64_t i = kept_from(first, point_light_serial, POINT_LIGHT_SETS); i < point_light_serial; ++i) {
        PORT_STATE(io, point_light_sets[i % POINT_LIGHT_SETS]);
    }
    for (uint64_t i = kept_from(previous.shadows, shadow_serial, RECORDS); i < shadow_serial; ++i) {
        PORT_STATE(io, shadows[i % RECORDS]);
    }
    for (uint64_t i = kept_from(previous.batches, batch_serial, BATCHES); i < batch_serial; ++i) {
        DrawBatchKept *item = &batches[i % BATCHES];
        PortDrawBatch batch = io->loading ? (PortDrawBatch){0} : item->batch;
        batch.texture = batch.light_map = NULL;
        PORT_STATE(io, batch);
        PORT_STATE(io, item->effect_colour);
        if (io->loading) {
            item->batch = batch;
            item->vertices = (PortModelBatchVertices){0};
        }
        if (!s->image(s, &item->batch.texture) || !s->image(s, &item->batch.light_map)) return 0;
    }
    for (uint64_t i = kept_from(previous.particles, particle_serial, PARTICLES); i < particle_serial; ++i) {
        Billboard *item = &particles[i % PARTICLES];
        Billboard p = io->loading ? (Billboard){0} : *item;
        p.texture = NULL;
        PORT_STATE(io, p);
        if (io->loading) *item = p;
        if (!s->image(s, &item->texture)) return 0;
    }
    for (uint64_t i = kept_from(previous.beams, beam_serial, BEAMS); i < beam_serial; ++i) {
        PORT_STATE(io, beams[i % BEAMS]);
    }
    if (io->loading) {
        building.active &= transfers_enabled();
        sent.active &= transfers_enabled();
    }
    return 1;
}

/* Resolve packed geometry only from the just-submitted frame. The renderer
   checks each block's content key before using it for an extra picture.
   A pool relocation or a changed batch prevents replay of that picture. */
PortModelBatchVertices *port_draw_restore_blocks(size_t *count) {
    *count = 0;
    if (submitted.batches <= previous.batches || submitted.batches - previous.batches > BATCHES ||
        submitted.records - previous.records > RECORDS) return NULL;
    size_t capacity = (size_t)(submitted.batches - previous.batches);
    PortModelBatchVertices *blocks = calloc(capacity, sizeof(*blocks));
    if (!blocks) return NULL;
    for (uint64_t i = previous.records; i < submitted.records; ++i) {
        const DrawRecordKept *k = &records[i % RECORDS];
        PortModelMorphLayout morph = {k->record.morph_count, k->record.morph_mode};
        if (k->serial != i || k->batch_count > capacity - *count) break;
        for (uint32_t n = 0; n < k->batch_count; ++n) {
            const DrawBatchKept *item = draw_record_batch(k, n);
            if (!item || !item->batch.vertices_sent) continue;
            const PortDrawBatch *b = &item->batch;
            PortModelBatchVertices v = port_model_vertices(b->vertices_sent, b->vertex_qwords, b->vertex_count,
                                                         k->record.vertex_format, morph);
            if (v.vertices) blocks[(*count)++] = v;
        }
    }
    return blocks;
}
