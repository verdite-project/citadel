/* STA_SCENE_RECORD_CHECK=1: each draw record against what VU1 was given (port/include/port/draw_record.h).

   VIF1 meets a record's MARK in its set-up packet; the mesh batches VU1 runs after it are the record's batches, in
   order. A camera's or a fog's MARK, in the tag that sends it, makes it VU1's for what follows. At each batch's run, before the program touches anything, VU1's data memory is read back into the record's
   terms (the camera, the bones, the mode word's effects, morphs and clip test, the lights, the fog ...) and each
   field compared with the record's: bit for bit, since both are the same bytes, sent once by the DMA controller and
   once copied by the game. The batch's vertices are not unpacked here: the check finds the record's vertex block
   among what channel 1 sent since the last run (the file's bytes do not change while it is loaded).

   Where VU1's memory holds the game's input:
     0x00-0x0F the camera's four matrices      0x10-0x13 the view          0x18 on: the bones, four qwords each
     0x28 the mode word (x effects, y morphs, z morph mode, w the blended bones and the clip test)
     0x29 the default light    0x2A the frame's first qword (x the vertex format, y the point lights, z 0)
     0x2B-0x34 the lights      0x38 the morph weights      0x3C on: the point lights, two qwords each
     0x54-0x57 the material's colours (an effect's: 0x54-0x55, 0x56 its colour)
     0x59 the fog              0x5B, 0x5E the waves
     TOP, TOP+1 the batch's GIF tag (its vertex count and PRIM); 0xA6 the light map pass's (0x094)

   Each field's mismatches are counted; the first few of each written to stderr with the record's mesh and
   identity, and the counts at exit. A point light unlike VU1's but like the game's memory at the chain's run is
   counted apart, as written after the frame was sent: Glow_SetParams writes both of a glow's registers in the next
   frame's update, and the port's DMA controller runs a sent chain at the next kernel call, later than the PS2's would
   start it; the record keeps the frame's (port/platform/dmac.c). One thread: the game's. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <math.h>

#include "draw_record_internal.h"
#include "port/billboard_maths.h"
#include "port/draw_record.h"
#include "port/model_maths.h"
#include "port/model_vertices.h"
#include "port/shadow_maths.h"

#define VU1_QWORDS 1024
#define ENTRY_SETUP 0x000
#define ENTRY_LIGHT_MAP 0x094
#define ENTRY_CLIP 0x096
#define ENTRY_NOCLIP 0x372
#define ENTRY_BILLBOARDS 0x4EE
#define ENTRY_SHADOW 0x678
#define ENTRY_FLAT 0x786
/* (4c) the shadow program's packet: its first buffer after TOP, and in it the constants' qwords */
#define SHADOW_PACKET 0x121
#define SHADOW_COUNT 1
#define SHADOW_CENTRE 2
#define SHADOW_SCALE 4
#define SHADOW_LIGHT 16
#define SHADOW_BONES 0x18
/* a triangle this near edge-on to the light (shadow_maths.h's facing) VU1's float decides its own way: drawn or not
   it is counted apart (5 in 2 million, at most 4e-5: corners thousands from the origin, the light hundreds long) */
#define SHADOW_EDGE_ON 1e-4f
#define SHADOW_SUBTRACT 0x240u /* PRMODE's word: context 2 (subtracts); 0x40 context 1 (adds) */
#define SHOWN_EACH 4 /* mismatches written out per field */
#define SENDS_KEPT 16
/* (4a) a particle's corners: XYZF2's and UV's sixteenths, and a little for the VU's float where they are large
   (its rounding toward zero, in its own order, leaves one in a thousand a sixteenth and a bit off) */
#define PARTICLE_SIXTEENTHS 2.0
#define PARTICLE_PART 2e-5
/* ... and more near the eye, as 1/w: VU1's w is the sum of the camera's terms, thousands, down to tens, and loses its
   last bits (61 corners in 668,000 at w 17 to 79, at most 0.3 pixel or 1e-4 of the depth) */
#define PARTICLE_NEAR_W 1000.0

typedef enum {
    FIELD_CAMERA,
    FIELD_VIEW,
    FIELD_BONES,
    FIELD_EFFECTS,
    FIELD_MORPH_COUNT,
    FIELD_MORPH_MODE,
    FIELD_BONE_COUNT,
    FIELD_CLIP_TEST,
    FIELD_DEFAULT_LIGHT,
    FIELD_VERTEX_FORMAT,
    FIELD_POINT_LIGHT_COUNT,
    FIELD_LIGHT_MAP_STATE,
    FIELD_LIGHTS,
    FIELD_MORPH_WEIGHTS,
    FIELD_POINT_LIGHTS,
    FIELD_MATERIAL,
    FIELD_FOG,
    FIELD_WAVES,
    FIELD_PASS,
    FIELD_VERTEX_COUNT,
    FIELD_PRIM,
    FIELD_VERTICES,
    FIELD_PLACE,
    FIELD_DEPTH,
    FIELD_STQ,
    FIELD_COLOUR,
    FIELD_FOG_F,
    FIELD_KICK,
    FIELD_PARTICLE_CAMERA,
    FIELD_PARTICLE_RAISE,
    FIELD_PARTICLE,
    FIELD_PARTICLE_DRAWN,
    FIELD_PARTICLE_PRIM,
    FIELD_PARTICLE_COLOUR,
    FIELD_CORNER_PLACE,
    FIELD_CORNER_DEPTH,
    FIELD_CORNER_ST,
    FIELD_SHADOW_CAMERA,
    FIELD_SHADOW_BONES,
    FIELD_SHADOW_CONSTANTS,
    FIELD_SHADOW_TRIANGLES,
    FIELD_SHADOW_DRAWN,
    FIELD_SHADOW_POINT,
    FIELD_SHADOW_DEPTH,
    FIELD_SHADOW_SIGN,
    FIELD_FLAT_PACKET,
    FIELD_FLAT_PRIM,
    FIELD_FLAT_COUNT,
    FIELD_FLAT_PLACE,
    FIELD_FLAT_DEPTH,
    FIELD_FLAT_COLOUR,
    FIELD_FLAT_UV,
    FIELD_FLAT_DRAWS,
    FIELD_COUNT
} Field;

static const char *const field_names[FIELD_COUNT] = {
    [FIELD_CAMERA] = "camera (0x00-0x0F)",
    [FIELD_VIEW] = "view (0x10-0x13)",
    [FIELD_BONES] = "bones (0x18 on)",
    [FIELD_EFFECTS] = "effects (40.x)",
    [FIELD_MORPH_COUNT] = "morph count (40.y)",
    [FIELD_MORPH_MODE] = "morph mode (40.z)",
    [FIELD_BONE_COUNT] = "bones blended (40.w & 3)",
    [FIELD_CLIP_TEST] = "clip test (40.w & 0xC)",
    [FIELD_DEFAULT_LIGHT] = "default light (0x29)",
    [FIELD_VERTEX_FORMAT] = "vertex format (42.x)",
    [FIELD_POINT_LIGHT_COUNT] = "point light count (42.y)",
    [FIELD_LIGHT_MAP_STATE] = "light map state (42.z)",
    [FIELD_LIGHTS] = "lights (0x2B-0x34)",
    [FIELD_MORPH_WEIGHTS] = "morph weights (0x38)",
    [FIELD_POINT_LIGHTS] = "point lights (0x3C on)",
    [FIELD_MATERIAL] = "material (0x54-0x57)",
    [FIELD_FOG] = "fog (0x59)",
    [FIELD_WAVES] = "waves (0x5B, 0x5E)",
    [FIELD_PASS] = "pass (the program run)",
    [FIELD_VERTEX_COUNT] = "vertex count (the GIF tag's NLOOP)",
    [FIELD_PRIM] = "PRIM (the GIF tag's)",
    [FIELD_VERTICES] = "vertices (the block sent)",
    [FIELD_PLACE] = "2b: place (XYZF2's x y, 1/16 pixel)",
    [FIELD_DEPTH] = "2b: depth (XYZF2's z)",
    [FIELD_STQ] = "2b: S T Q",
    [FIELD_COLOUR] = "2b: colour (RGBA)",
    [FIELD_FOG_F] = "2b: fog (XYZF2's F)",
    [FIELD_KICK] = "2b: drawn or not (XYZF2's ADC)",
    [FIELD_PARTICLE_CAMERA] = "4a: a particle's camera (0x00-0x0F)",
    [FIELD_PARTICLE_RAISE] = "4a: the raise (TOP)",
    [FIELD_PARTICLE] = "4a: the particle (TOP + 2 to 4)",
    [FIELD_PARTICLE_DRAWN] = "4a: a particle drawn or not (kicked)",
    [FIELD_PARTICLE_PRIM] = "4a: a particle's PRIM",
    [FIELD_PARTICLE_COLOUR] = "4a: a particle's colour (RGBAQ)",
    [FIELD_CORNER_PLACE] = "4a: a corner's place (XYZF2's x y, 1/16 pixel)",
    [FIELD_CORNER_DEPTH] = "4a: a corner's depth (XYZF2's z)",
    [FIELD_CORNER_ST] = "4a: a corner's S T (UV, 1/16 texel)",
    [FIELD_SHADOW_CAMERA] = "4c: a shadow's camera (0x00-0x0F)",
    [FIELD_SHADOW_BONES] = "4c: a shadow's bones (0x18 on, the record before's)",
    [FIELD_SHADOW_CONSTANTS] = "4c: a shadow's count, centre, scale or light (TOP + 0x122 on)",
    [FIELD_SHADOW_TRIANGLES] = "4c: a shadow's triangles (TOP on)",
    [FIELD_SHADOW_DRAWN] = "4c: a triangle drawn or not (kicked)",
    [FIELD_SHADOW_POINT] = "4c: a volume's point (XYZ2's x y, 1/16 pixel)",
    [FIELD_SHADOW_DEPTH] = "4c: a volume's depth (XYZ2's z)",
    [FIELD_SHADOW_SIGN] = "4c: a volume triangle's sign (PRMODE's context)",
    [FIELD_FLAT_PACKET] = "5a: a 2D packet not read (not PACKED, a register not the 2D's, too many vertices)",
    [FIELD_FLAT_PRIM] = "5a: a 2D packet's PRIM",
    [FIELD_FLAT_COUNT] = "5a: a 2D packet's vertex count",
    [FIELD_FLAT_PLACE] = "5a: a 2D vertex's place (XYZ's x y)",
    [FIELD_FLAT_DEPTH] = "5a: a 2D vertex's depth (XYZ's z)",
    [FIELD_FLAT_COLOUR] = "5a: a 2D vertex's colour (RGBAQ)",
    [FIELD_FLAT_UV] = "5a: a 2D vertex's texture place (UV or ST)",
    [FIELD_FLAT_DRAWS] = "5a: a 2D vertex drawing or not (ADC)",
};

static int on = -1; /* -1: not read yet */
static PortDrawCheckTally tally;
static uint64_t field_mismatches[FIELD_COUNT];
static uint64_t point_lights_written_after; /* batches whose point lights the game wrote after the send */
static uint64_t shown_mismatches; /* written to stderr so far (port_draw_check_frame says when there are new) */
static uint64_t reported_mismatches;
static uint64_t frames;

/* the camera and fog met last in the chain, as VU1 has them */
static PortDrawMatrix camera_matrices[4];
static PortDrawMatrix camera_view;
static PortDrawFog chain_fog;
static int camera_known, view_known, fog_known;

/* the record met last and how many of its batches VU1 has run */
static const DrawRecordKept *current;
static uint32_t current_serial;
static uint32_t batches_run;
static int setup_run; /* its set-up (0x000) has run */

/* the batch VU1 is running, for its strips (port_draw_check_strip) */
static struct {
    const DrawRecordKept *record;
    const DrawBatchKept *batch;
    uint32_t pc, index;
    int input_alike;         /* every field of its input as VU1's */
    int point_lights_late;   /* VU1's point lights are the game's written after the send: the maths take VU1's */
} running;

/* (4a) the billboard draw met last, how many of its particles VU1 has run, and the particle VU1 is running: its
   maths, to meet the packet it kicks (or does not) */
static const DrawBillboardsKept *billboards;
static uint32_t particles_run;
static struct {
    int pending;  /* a particle's input was alike: its packet is compared at the kick */
    int kicked;
    uint32_t serial; /* its draw's and its number, for the messages */
    uint32_t index;
    float cosine; /* (its turn's, for the messages) */
    PortBillboardPlaced placed;
} particle;
static uint64_t particle_prims[8]; /* the particles' PRIM types (4 | the game's bits) */
static uint64_t particles_written_after; /* particles VU1 ran as the game wrote them after the frame was sent */
static uint64_t particles_fogged, particles_textured, particles_fst; /* PRIM's FGE, TME, FST */
static uint64_t particles_shown, particles_drawn; /* marked shown; drawn by the maths (shown and in view) */

/* (4c) the kagg record met last, whether VU1 has run it, and the run under way: its triangles' maths met in order,
   each one the maths draw meeting VU1's kick */
static const DrawShadowKept *shadow;
static uint32_t shadow_serial_met;
static int shadow_ran;
static struct {
    int pending; /* the run's input was alike: its triangles are compared */
    PortShadowSetting setting;
    PortDrawMatrix bones[4];
    uint32_t next;     /* the next triangle not yet met */
    uint32_t triangle; /* the one being compared (for the messages) */
} shadow_run;
static uint64_t shadow_drawn, shadow_subtracting; /* triangles the maths draw; volume triangles that subtract */
static uint64_t shadow_edge_on; /* triangles VU1 drew or not unlike the maths, edge-on to the light */
static uint64_t shadow_slivers; /* volume triangles signed unlike the maths, no wider than the tolerance */

/* (5a) the 2D record met last, until its run */
static const PortDrawFlat *flat;
static uint32_t flat_serial_met;
static uint64_t flat_types[8];          /* the 2D's PRIM types (point .. sprite) */
static uint64_t flats_textured, flats_from_file, flats_animated; /* TME; the record naming a file's, an animation's */
static uint64_t flats_fogged, flats_context2; /* FGE; CTXT */

/* a triangle drawn by one and not the other: unlike, unless edge-on */
static int shadow_drawn_unlike(float facing) {
    if (fabsf(facing) < SHADOW_EDGE_ON) {
        shadow_edge_on++;
        return 0;
    }
    return 1;
}

/* what channel 1 sent since the last run */
static struct {
    const void *data;
    uint32_t qwords;
} sends[SENDS_KEPT];
static unsigned send_count;

static void write_exit_report(void) {
    if (tally.records == 0 && tally.unrecorded == 0 && tally.particles == 0 && tally.shadows == 0 &&
        tally.flats == 0 && tally.flats_unrecorded == 0) {
        fprintf(stderr, "draw record check: no records met\n");
        return;
    }
    fprintf(stderr,
            "draw record check: %llu records, %llu batches checked over %llu frames; %llu batches unlike VU1's, "
            "%llu mesh runs with no record, %llu record batches not run\n",
            (unsigned long long)tally.records, (unsigned long long)tally.batches, (unsigned long long)frames,
            (unsigned long long)tally.mismatches, (unsigned long long)tally.unrecorded,
            (unsigned long long)tally.unrun);
    if (tally.strips != 0 || tally.not_compared != 0) {
        PortModelVerticesTally v = port_model_vertices_tally();

        fprintf(stderr,
                "draw record check: 2b: %llu strips, %llu vertices compared with the record's maths; %llu vertices "
                "unlike VU1's, %llu at w 0 not compared, %llu strips not compared; %llu blocks converted (%llu found "
                "again, %llu not convertible)\n",
                (unsigned long long)tally.strips, (unsigned long long)tally.vertices,
                (unsigned long long)tally.vertex_mismatches, (unsigned long long)tally.degenerate,
                (unsigned long long)tally.not_compared,
                (unsigned long long)v.converted, (unsigned long long)v.found, (unsigned long long)v.not_converted);
    }
    if (tally.particles != 0 || tally.particles_unrecorded != 0) {
        fprintf(stderr,
                "draw record check: 4a: %llu particle runs checked, %llu unlike their record, %llu runs with no "
                "particle recorded, %llu particles not run; %llu compared with the maths, %llu unlike VU1's packet; "
                "PRIM types (point .. sprite): %llu %llu %llu %llu %llu %llu %llu %llu\n",
                (unsigned long long)tally.particles, (unsigned long long)tally.particle_mismatches,
                (unsigned long long)tally.particles_unrecorded, (unsigned long long)tally.particles_unrun,
                (unsigned long long)tally.particles_placed, (unsigned long long)tally.particles_misplaced,
                (unsigned long long)particle_prims[0], (unsigned long long)particle_prims[1],
                (unsigned long long)particle_prims[2], (unsigned long long)particle_prims[3],
                (unsigned long long)particle_prims[4], (unsigned long long)particle_prims[5],
                (unsigned long long)particle_prims[6], (unsigned long long)particle_prims[7]);
    }
    if (tally.particles_placed != 0) {
        fprintf(stderr, "draw record check: 4a: of the particles, %llu shown, %llu drawn; %llu fogged (FGE), %llu "
                "textured (TME), %llu by texels (FST)\n", (unsigned long long)particles_shown,
                (unsigned long long)particles_drawn, (unsigned long long)particles_fogged,
                (unsigned long long)particles_textured, (unsigned long long)particles_fst);
    }
    if (tally.flats != 0 || tally.flats_unrecorded != 0 || tally.flats_unrun != 0) {
        fprintf(stderr,
                "draw record check: 5a: %llu 2D runs checked, %llu unlike their record, %llu runs with no record, %llu "
                "records not run; PRIM types (point .. sprite): %llu %llu %llu %llu %llu %llu %llu %llu; %llu textured "
                "(%llu naming a file's texture, %llu an animation's), %llu fogged, %llu in context 2\n",
                (unsigned long long)tally.flats, (unsigned long long)tally.flat_mismatches,
                (unsigned long long)tally.flats_unrecorded, (unsigned long long)tally.flats_unrun,
                (unsigned long long)flat_types[0], (unsigned long long)flat_types[1],
                (unsigned long long)flat_types[2], (unsigned long long)flat_types[3],
                (unsigned long long)flat_types[4], (unsigned long long)flat_types[5],
                (unsigned long long)flat_types[6], (unsigned long long)flat_types[7],
                (unsigned long long)flats_textured, (unsigned long long)flats_from_file,
                (unsigned long long)flats_animated, (unsigned long long)flats_fogged,
                (unsigned long long)flats_context2);
    }
    if (tally.shadows != 0 || tally.shadows_unrecorded != 0 || tally.shadows_unrun != 0) {
        fprintf(stderr,
                "draw record check: 4c: %llu shadow runs checked, %llu unlike their record, %llu runs with no record, "
                "%llu records not run; %llu triangles compared with the maths (%llu drawn, %llu of their volumes' "
                "triangles subtracting), %llu unlike VU1's, %llu edge-on drawn by one only, %llu slivers signed otherwise\n",
                (unsigned long long)tally.shadows, (unsigned long long)tally.shadow_mismatches,
                (unsigned long long)tally.shadows_unrecorded, (unsigned long long)tally.shadows_unrun,
                (unsigned long long)tally.shadow_triangles, (unsigned long long)shadow_drawn,
                (unsigned long long)shadow_subtracting, (unsigned long long)tally.shadow_misplaced,
                (unsigned long long)shadow_edge_on, (unsigned long long)shadow_slivers);
    }
    if (particles_written_after != 0) {
        fprintf(stderr,
                "draw record check: 4a: %llu particles the game wrote after the frame was sent (the record keeps the "
                "frame's; VU1 has the next frame's)\n",
                (unsigned long long)particles_written_after);
    }
    if (point_lights_written_after != 0) {
        fprintf(stderr,
                "draw record check: %llu batches had point lights the game wrote after the frame was sent (the record "
                "keeps the frame's; VU1 has the next frame's)\n",
                (unsigned long long)point_lights_written_after);
    }
    for (int f = 0; f < FIELD_COUNT; f++) {
        if (field_mismatches[f] != 0) {
            fprintf(stderr, "draw record check:   %s: %llu\n", field_names[f], (unsigned long long)field_mismatches[f]);
        }
    }
}

int port_draw_check_on(void) {
    if (on < 0) {
        const char *value = getenv("STA_SCENE_RECORD_CHECK");

        on = value != NULL && value[0] != '\0' && strcmp(value, "0") != 0;
        if (on) {
            atexit(write_exit_report);
        }
    }
    return on;
}

/* ---- Reading VU1's memory ------------------------------------------------------------------------------------ */
static const uint8_t *qword_at(const uint8_t *data, uint32_t q) {
    return data + (size_t)(q & (VU1_QWORDS - 1)) * 16;
}

static uint32_t word_at(const uint8_t *data, uint32_t q, int field) {
    uint32_t w;

    memcpy(&w, qword_at(data, q) + field * 4, 4);
    return w;
}

/* the last difference found, for the message: VU1's word at qword q, field f, and the record's */
static struct {
    uint32_t q, vu, record;
    int field;
} difference;

/* 1 if VU1's word (at q, field) is not the record's, which is noted */
static int differs(uint32_t q, int field, uint32_t vu, uint32_t record) {
    if (vu == record) {
        return 0;
    }
    difference.q = q;
    difference.field = field;
    difference.vu = vu;
    difference.record = record;
    return 1;
}

/* qwords from q on, bit for bit, against bytes (whole words); the first word unlike is noted */
static int same_bytes(const uint8_t *data, uint32_t q, const void *bytes, size_t size) {
    const uint8_t *b = bytes;

    for (size_t at = 0; at + 4 <= size; at += 4) {
        uint32_t record;
        uint32_t wq = q + (uint32_t)(at / 16);
        int field = (int)(at % 16) / 4;

        memcpy(&record, b + at, 4);
        if (differs(wq, field, word_at(data, wq, field), record)) {
            return 0;
        }
    }
    return 1;
}

/* ---- The mode word (VU1 0x28) as model.c packs it ------------------------------------------------------------- */
typedef struct {
    uint32_t ripple, position_wave;
    PortScreenSt screen_st;
} Effects;

static Effects effects_of_word(uint32_t x) {
    Effects e;

    e.ripple = x & 3;
    e.position_wave = (x >> 4) & 3;
    e.screen_st = (x & 0x200) ? PORT_SCREEN_ST_FLAT : (x & 0x100) ? PORT_SCREEN_ST_WAVED : PORT_SCREEN_ST_NONE;
    return e;
}

/* PRIM's IIP, TME, FGE, ABE and AA1 as PORT_PRIM_* */
static uint32_t prim_of_tag(const uint8_t *data, uint32_t q) {
    uint64_t tag;
    uint32_t prim;

    memcpy(&tag, qword_at(data, q), 8);
    prim = (uint32_t)(tag >> 47) & 0x7FF;
    return ((prim >> 3) & 1 ? PORT_PRIM_GOURAUD : 0) | ((prim >> 4) & 1 ? PORT_PRIM_TEXTURED : 0) |
           ((prim >> 5) & 1 ? PORT_PRIM_FOG : 0) | ((prim >> 6) & 1 ? PORT_PRIM_BLEND : 0) |
           ((prim >> 7) & 1 ? PORT_PRIM_ANTIALIAS : 0);
}

static uint32_t nloop_of_tag(const uint8_t *data, uint32_t q) {
    return word_at(data, q, 0) & 0x7FFF;
}

static PortDrawPass pass_of(uint32_t pc) {
    return pc == ENTRY_NOCLIP ? PORT_PASS_INSIDE : pc == ENTRY_LIGHT_MAP ? PORT_PASS_LIGHT_MAP : PORT_PASS_CLIPPED;
}

/* ---- Comparing ------------------------------------------------------------------------------------------------ */
static float as_float(uint32_t w) {
    float f;

    memcpy(&f, &w, 4);
    return f;
}

/* (after differs or same_bytes noted the difference) */
static void mismatch(unsigned *found, Field field, const DrawRecordKept *kept, uint32_t batch, uint32_t pc) {
    *found |= 1u;
    field_mismatches[field]++;
    if (field_mismatches[field] <= SHOWN_EACH) {
        fprintf(stderr,
                "draw record check: frame %llu, record %u (mesh %u of %p) batch %u, program 0x%03X: %s unlike VU1's: "
                "0x%02X.%c VU1 0x%08X (%g), record 0x%08X (%g)\n",
                (unsigned long long)frames, kept->serial, kept->record.mesh, kept->record.identity, batch, pc,
                field_names[field], difference.q, "xyzw"[difference.field & 3], difference.vu,
                (double)as_float(difference.vu), difference.record, (double)as_float(difference.record));
        shown_mismatches++;
    }
}

static int vertices_sent(const PortDrawBatch *b) {
    for (unsigned n = 0; n < send_count; n++) {
        if (sends[n].data == b->vertices_sent && sends[n].qwords == b->vertex_qwords) {
            return 1;
        }
    }
    return 0;
}

/* 1 if VU1's point lights are the game's now (written after the frame was sent) */
static int point_lights_now_like_vu1(const DrawPointLightsKept *points, uint32_t count, const uint8_t *data) {
    for (uint32_t i = 0; i < count; i++) {
        if (memcmp(qword_at(data, 0x3C + 2 * i), points->at[i], sizeof(*points->at[i])) != 0) {
            return 0;
        }
    }
    return 1;
}

/* the model's fields (the same for each of its batches: checked at each, since anything run between may change
   them) */
static void check_model(unsigned *found, const DrawRecordKept *k, uint32_t n, uint32_t pc, const uint8_t *data) {
    const PortDrawRecord *r = &k->record;
    Effects e = effects_of_word(word_at(data, 0x28, 0));
    uint32_t bones_w = word_at(data, 0x28, 3);

    const DrawPointLightsKept *points = draw_record_point_lights(k);

    if (differs(0x00, 0, !camera_known, 0) || !same_bytes(data, 0x00, camera_matrices, sizeof(camera_matrices))) {
        mismatch(found, FIELD_CAMERA, k, n, pc);
    }
    if (differs(0x10, 0, !view_known, 0) || !same_bytes(data, 0x10, camera_view, sizeof(camera_view))) {
        mismatch(found, FIELD_VIEW, k, n, pc);
    }
    if (differs(0x18, 0, r->bone_count == 0 || r->bone_count > PORT_DRAW_BONES, 0) ||
        !same_bytes(data, 0x18, r->bones, r->bone_count * sizeof(r->bones[0]))) {
        mismatch(found, FIELD_BONES, k, n, pc);
    }
    if (differs(0x28, 0, e.ripple | e.position_wave << 4 | (uint32_t)e.screen_st << 8,
                r->ripple | r->position_wave << 4 | (uint32_t)r->screen_st << 8)) {
        mismatch(found, FIELD_EFFECTS, k, n, pc);
    }
    if (differs(0x28, 1, word_at(data, 0x28, 1), r->morph_count)) {
        mismatch(found, FIELD_MORPH_COUNT, k, n, pc);
    }
    if (differs(0x28, 2, word_at(data, 0x28, 2), r->morph_mode)) {
        mismatch(found, FIELD_MORPH_MODE, k, n, pc);
    }
    if (differs(0x28, 3, (bones_w & 3) + 1, r->bone_count)) {
        mismatch(found, FIELD_BONE_COUNT, k, n, pc);
    }
    if (differs(0x28, 3, (bones_w & 0xC) != 0, (r->flags & PORT_DRAW_CLIP_TEST) != 0)) {
        mismatch(found, FIELD_CLIP_TEST, k, n, pc);
    }
    if (!same_bytes(data, 0x29, r->default_light, sizeof(r->default_light))) {
        mismatch(found, FIELD_DEFAULT_LIGHT, k, n, pc);
    }
    if (differs(0x2A, 0, word_at(data, 0x2A, 0), (uint32_t)r->vertex_format)) {
        mismatch(found, FIELD_VERTEX_FORMAT, k, n, pc);
    }
    if (differs(0x2A, 1, word_at(data, 0x2A, 1), r->point_light_count)) {
        mismatch(found, FIELD_POINT_LIGHT_COUNT, k, n, pc);
    }
    if (differs(0x2A, 2, word_at(data, 0x2A, 2), 0)) {
        mismatch(found, FIELD_LIGHT_MAP_STATE, k, n, pc);
    }
    if (!same_bytes(data, 0x2B, &r->lights, sizeof(r->lights))) {
        mismatch(found, FIELD_LIGHTS, k, n, pc);
    }
    if (r->morph_count != 0 && (differs(0x38, 0, r->morph_count + 1 > PORT_DRAW_MORPH_WEIGHTS, 0) ||
                                !same_bytes(data, 0x38, r->morph_weights, (r->morph_count + 1) * sizeof(float)))) {
        mismatch(found, FIELD_MORPH_WEIGHTS, k, n, pc);
    }
    if (r->point_light_count != 0 &&
        (differs(0x3C, 0, points == NULL || !points->read || r->point_light_count > points->count, 0) ||
         !same_bytes(data, 0x3C, points->lights, r->point_light_count * sizeof(points->lights[0])))) {
        if (points != NULL && points->read && r->point_light_count <= points->count &&
            point_lights_now_like_vu1(points, r->point_light_count, data)) {
            point_lights_written_after++;
            running.point_lights_late = 1;
        } else {
            mismatch(found, FIELD_POINT_LIGHTS, k, n, pc);
        }
    }
    if (differs(0x59, 0, !fog_known, 0) || !same_bytes(data, 0x59, &chain_fog, sizeof(chain_fog))) {
        mismatch(found, FIELD_FOG, k, n, pc);
    }
    if (!same_bytes(data, 0x5B, k->waves.ripple, sizeof(k->waves.ripple)) ||
        !same_bytes(data, 0x5E, k->waves.position, sizeof(k->waves.position))) {
        mismatch(found, FIELD_WAVES, k, n, pc);
    }
}

static void check_batch(unsigned *found, const DrawRecordKept *k, uint32_t n, uint32_t pc, const uint8_t *data,
                        uint32_t top) {
    const DrawBatchKept *kept = draw_record_batch(k, n);
    const PortDrawBatch *b;

    if (kept == NULL) {
        differs(0, 0, 1, 0);
        mismatch(found, FIELD_VERTICES, k, n, pc);
        return;
    }
    b = &kept->batch;
    if (b->material_rows >= 4 ? !same_bytes(data, 0x54, b->material, sizeof(b->material))
                              : !same_bytes(data, 0x54, b->material, 2 * sizeof(b->material[0])) ||
                                    !same_bytes(data, 0x56, kept->effect_colour, sizeof(kept->effect_colour))) {
        mismatch(found, FIELD_MATERIAL, k, n, pc);
    }
    if (differs(0, 0, (uint32_t)pass_of(pc), (uint32_t)b->pass)) {
        mismatch(found, FIELD_PASS, k, n, pc);
    }
    if (differs(top, 0, nloop_of_tag(data, top), b->vertex_count) ||
        (b->pass == PORT_PASS_LIGHT_MAP && differs(0xA6, 0, nloop_of_tag(data, 0xA6), b->vertex_count))) {
        mismatch(found, FIELD_VERTEX_COUNT, k, n, pc);
    }
    if (differs(top, 1, prim_of_tag(data, top), b->prim)) {
        mismatch(found, FIELD_PRIM, k, n, pc);
    }
    if (differs(0, 0, !vertices_sent(b), 0)) {
        mismatch(found, FIELD_VERTICES, k, n, pc);
    }
}

/* the record met last is done with: its batches not run are counted */
static void close_current(void) {
    if (current != NULL && draw_record_find(current_serial) == current && batches_run < current->batch_count) {
        tally.unrun += current->batch_count - batches_run;
    }
    current = NULL;
}

/* ---- Step 4a: the billboards ------------------------------------------------------------------------------------ */
/* (after differs or same_bytes noted the difference, or with VU1's and the maths' values) */
static void particle_mismatch(Field field, double vu, double maths) {
    field_mismatches[field]++;
    if (field_mismatches[field] <= SHOWN_EACH) {
        fprintf(stderr,
                "draw record check: frame %llu, billboard draw %u particle %u (its cosine %.7g, w %.7g): %s unlike "
                "VU1's: VU1 %.7g, record %.7g\n",
                (unsigned long long)frames, particle.serial, particle.index, (double)particle.cosine,
                (double)particle.placed.w,
                field_names[field], vu, maths);
        shown_mismatches++;
    }
}

/* a particle met with no kick: unlike, where the maths draw it */
static void finish_particle(void) {
    if (particle.pending && !particle.kicked && particle.placed.drawn) {
        particle_mismatch(FIELD_PARTICLE_DRAWN, 0, 1);
        tally.particles_misplaced++;
    }
    particle.pending = 0;
}

static void close_billboards(void) {
    finish_particle();
    if (billboards != NULL && billboards->serial == particle.serial && particles_run < billboards->particle_count) {
        tally.particles_unrun += billboards->particle_count - particles_run;
    }
    billboards = NULL;
}

/* a billboards' MARK: the particle runs after it are its draw's */
static void billboards_met(const DrawStateKept *met) {
    close_billboards();
    billboards = met != NULL && met->read ? draw_record_billboards(met) : NULL;
    particles_run = 0;
    particle.serial = billboards != NULL ? billboards->serial : 0;
}

/* a 0x4EE run: its input against the particle's record; alike, the maths made for its packet */
static void particle_run(const uint8_t *data, uint32_t top) {
    const PortDrawParticle *p;
    float raise;

    if (billboards != NULL && billboards->serial != particle.serial) {
        billboards = NULL; /* (no longer kept) */
    }
    p = billboards != NULL && particles_run < billboards->particle_count
            ? draw_record_particle(billboards, particles_run)
            : NULL;
    particle.index = particles_run++;
    if (p == NULL || !camera_known) {
        tally.particles_unrecorded++;
        return;
    }
    tally.particles++;
    raise = billboards->draw.raise;
    if (!same_bytes(data, 0x00, camera_matrices, sizeof(camera_matrices))) {
        particle_mismatch(FIELD_PARTICLE_CAMERA, difference.vu, difference.record);
    } else if (differs(top, 2, word_at(data, top, 2), *(const uint32_t *)(const void *)&raise)) {
        particle_mismatch(FIELD_PARTICLE_RAISE, as_float(difference.vu), raise);
    } else if (!same_bytes(data, top + 2, p, sizeof(*p))) {
        const PortDrawParticle *now = draw_record_particle_at(billboards, particle.index);

        if (now != NULL && same_bytes(data, top + 2, now, sizeof(*now))) {
            particles_written_after++; /* (VU1 has what the game wrote after the send: not the record's to keep) */
            return;
        }
        particle_mismatch(FIELD_PARTICLE, difference.vu, difference.record);
    } else {
        particle.placed = port_billboard_place((const PortDrawMatrix *)camera_matrices, raise, p);
        particle.cosine = p->cosine;
        particle.pending = 1;
        particle.kicked = 0;
        tally.particles_placed++;
        particle_prims[particle.placed.prim & 7]++;
        particles_drawn += particle.placed.drawn != 0;
        particles_shown += (p->flags & PORT_DRAW_PARTICLE_SHOWN) != 0;
        particles_fogged += (particle.placed.prim & 0x20u) != 0; /* (FGE) */
        particles_textured += (particle.placed.prim & 0x10u) != 0;
        particles_fst += (particle.placed.prim & 0x100u) != 0;
        return;
    }
    tally.particle_mismatches++;
}

/* XYZF2's and UV's words against the maths' (in sixteenths), as 2b's tolerance has it */
static int corner_unlike(const uint8_t *data, uint32_t q, int lane, float maths, Field field) {
    double vu = (double)(int32_t)word_at(data, q, lane), m = (double)maths * 16.0;
    double w = fabs((double)particle.placed.w);
    double part = PARTICLE_PART * (w < PARTICLE_NEAR_W ? PARTICLE_NEAR_W / fmax(w, 1.0) : 1.0);

    if (fabs(vu - m) <= PARTICLE_SIXTEENTHS + part * fabs(m)) {
        return 0;
    }
    particle_mismatch(field, vu / 16.0, maths);
    return 1;
}

/* the packet at its GIF tag: PRIM, RGBAQ, then UV and XYZF2 for each corner */
static int packet_unlike(const uint8_t *data, uint32_t at, const PortBillboardPlaced *m) {
    if ((word_at(data, at + 1, 0) & PORT_DRAW_PARTICLE_PRIM) != m->prim) { /* (the GS's 11 bits) */
        particle_mismatch(FIELD_PARTICLE_PRIM, word_at(data, at + 1, 0), m->prim);
        return 1;
    }
    if (word_at(data, at + 2, 0) != m->colour) {
        particle_mismatch(FIELD_PARTICLE_COLOUR, word_at(data, at + 2, 0), m->colour);
        return 1;
    }
    for (uint32_t k = 0; k < 4; k++) {
        const PortBillboardCorner *c = &m->corners[k];
        uint32_t uv = at + 3 + 2 * k, xyz = uv + 1;

        /* (not the middle corners' depth: VU1 adds the place's to what another program left; billboard_maths.h) */
        int depth_set = k == 0 || k == 3;

        if (corner_unlike(data, xyz, 0, c->x, FIELD_CORNER_PLACE) ||
            corner_unlike(data, xyz, 1, c->y, FIELD_CORNER_PLACE) ||
            (depth_set && corner_unlike(data, xyz, 2, c->z, FIELD_CORNER_DEPTH)) ||
            corner_unlike(data, uv, 0, c->u, FIELD_CORNER_ST) || corner_unlike(data, uv, 1, c->v, FIELD_CORNER_ST)) {
            return 1;
        }
    }
    return 0;
}

void port_draw_check_billboard(const uint8_t *data, uint32_t packet_at) {
    if (!particle.pending) {
        return;
    }
    particle.kicked = 1;
    if (!particle.placed.drawn) {
        particle_mismatch(FIELD_PARTICLE_DRAWN, 1, 0);
        tally.particles_misplaced++;
        return;
    }
    tally.particles_misplaced += packet_unlike(data, packet_at, &particle.placed) ? 1u : 0u;
}

/* ---- Step 4c: the shadows' volumes ----------------------------------------------------------------------------- */
static void shadow_mismatch(Field field, uint32_t triangle, float facing, double vu, double maths) {
    field_mismatches[field]++;
    if (field_mismatches[field] <= SHOWN_EACH) {
        fprintf(stderr,
                "draw record check: frame %llu, kagg record %u triangle %u (facing %.4g): %s unlike VU1's: VU1 %.7g, "
                "record %.7g\n",
                (unsigned long long)frames, shadow_serial_met, triangle, (double)facing, field_names[field], vu,
                maths);
        shown_mismatches++;
    }
}

/* the triangles before `until` VU1 did not kick: unlike where the maths draw them */
static void shadow_skip_to(uint32_t until) {
    for (; shadow_run.next < until; shadow_run.next++) {
        const PortDrawShadowTriangle *t = draw_record_shadow_triangle(shadow, shadow_run.next);
        PortShadowPlaced m = port_shadow_place(&shadow_run.setting, t);

        tally.shadow_triangles++;
        if (m.drawn && shadow_drawn_unlike(m.facing)) {
            shadow_mismatch(FIELD_SHADOW_DRAWN, shadow_run.next, m.facing, 0, 1);
            tally.shadow_misplaced++;
        }
        shadow_drawn += m.drawn != 0;
    }
}

static void finish_shadow_run(void) {
    if (shadow_run.pending && shadow != NULL && shadow->serial == shadow_serial_met) {
        shadow_skip_to(shadow->triangle_count);
    }
    shadow_run.pending = 0;
}

static void close_shadow(void) {
    finish_shadow_run();
    if (shadow != NULL && shadow->serial == shadow_serial_met && !shadow_ran) {
        tally.shadows_unrun++;
    }
    shadow = NULL;
}

/* a kagg record's MARK: the shadow run after it is its own */
static void shadow_met(const DrawStateKept *met) {
    close_shadow();
    shadow = met != NULL && met->read ? draw_record_shadow(met) : NULL;
    shadow_serial_met = shadow != NULL ? shadow->serial : 0;
    shadow_ran = 0;
}

/* the packet's constants (TOP + 0x121 on) against the record's */
static int shadow_constants_alike(const uint8_t *data, uint32_t packet, const PortDrawShadow *s) {
    return !differs(packet + SHADOW_COUNT, 0, word_at(data, packet + SHADOW_COUNT, 0), s->triangle_count - 1) &&
           same_bytes(data, packet + SHADOW_CENTRE, s->centre, sizeof(s->centre)) &&
           same_bytes(data, packet + SHADOW_SCALE, s->scale, sizeof(s->scale)) &&
           same_bytes(data, packet + SHADOW_LIGHT, s->light, sizeof(s->light));
}

/* the triangles at TOP against the record's copy */
static int shadow_triangles_alike(const uint8_t *data, uint32_t top) {
    for (uint32_t n = 0; n < shadow->triangle_count; n++) {
        const PortDrawShadowTriangle *t = draw_record_shadow_triangle(shadow, n);

        if (t == NULL || !same_bytes(data, top + 3 * n, t, sizeof(*t))) {
            return 0;
        }
    }
    return 1;
}

/* a 0x678 run: its input against the kagg record and the record before it (the bones); alike, its triangles are
   met in order with the maths */
static void shadow_run_met(const uint8_t *data, uint32_t top) {
    Field unlike = FIELD_COUNT;

    if (shadow != NULL && shadow->serial != shadow_serial_met) {
        shadow = NULL; /* (no longer kept) */
    }
    if (shadow == NULL || shadow_ran || !camera_known || current == NULL ||
        shadow->triangle_count != shadow->shadow.triangle_count) {
        tally.shadows_unrecorded++;
        return;
    }
    shadow_ran = 1;
    tally.shadows++;
    memset(shadow_run.bones, 0, sizeof(shadow_run.bones));
    memcpy(shadow_run.bones, current->record.bones, current->record.bone_count * sizeof(shadow_run.bones[0]));
    if (!same_bytes(data, 0x00, camera_matrices, sizeof(camera_matrices))) {
        unlike = FIELD_SHADOW_CAMERA;
    } else if (!same_bytes(data, SHADOW_BONES, shadow_run.bones, current->record.bone_count * sizeof(shadow_run.bones[0]))) {
        unlike = FIELD_SHADOW_BONES;
    } else if (!shadow_constants_alike(data, top + SHADOW_PACKET, &shadow->shadow)) {
        unlike = FIELD_SHADOW_CONSTANTS;
    } else if (!shadow_triangles_alike(data, top)) {
        unlike = FIELD_SHADOW_TRIANGLES;
    }
    if (unlike != FIELD_COUNT) {
        shadow_mismatch(unlike, 0, 0.0f, difference.vu, difference.record);
        tally.shadow_mismatches++;
        return;
    }
    shadow_run.setting.camera = (const PortDrawMatrix *)camera_matrices;
    shadow_run.setting.bones = (const PortDrawMatrix *)shadow_run.bones;
    shadow_run.setting.shadow = &shadow->shadow;
    shadow_run.next = 0;
    shadow_run.pending = 1;
}

/* a point's word (x, y or z) against the maths', in sixteenths, as 4a's tolerance has it */
static int shadow_point_unlike(const uint8_t *data, uint32_t q, int lane, float maths) {
    double vu = (double)(int32_t)word_at(data, q, lane), m = (double)maths * 16.0;

    if (fabs(vu - m) <= PARTICLE_SIXTEENTHS + PARTICLE_PART * fabs(m)) {
        return 0;
    }
    shadow_mismatch(lane == 2 ? FIELD_SHADOW_DEPTH : FIELD_SHADOW_POINT, shadow_run.triangle, 0.0f, vu / 16.0,
                    maths);
    return 1;
}

/* a volume triangle no wider than the points' tolerance (2 sixteenths), from VU1's points: its sign draws nothing
   either way (a far end clipped onto the screen's edge, VU1's float a sixteenth inside it) */
static int sliver(const uint8_t *data, uint32_t a, uint32_t b, uint32_t c) {
    double ax = (int32_t)word_at(data, a, 0), ay = (int32_t)word_at(data, a, 1);
    double ab[2] = {(int32_t)word_at(data, b, 0) - ax, (int32_t)word_at(data, b, 1) - ay};
    double ac[2] = {(int32_t)word_at(data, c, 0) - ax, (int32_t)word_at(data, c, 1) - ay};
    double bc[2] = {ac[0] - ab[0], ac[1] - ab[1]};
    double longest = fmax(hypot(ab[0], ab[1]), fmax(hypot(ac[0], ac[1]), hypot(bc[0], bc[1])));

    return longest == 0.0 || fabs(ab[0] * ac[1] - ab[1] * ac[0]) / longest <= 2.0;
}

/* the packet at its GIF tag against the maths: the strip's points and each triangle's PRMODE */
/* each PRMODE VU1 writes: where in the packet, the volume triangle it signs (bit t of PortShadowPlaced.subtracts:
   a side's two triangles share one) and the strip's three points whose turn decides it (B C A a B b C c a b) */
static const struct {
    uint32_t qword, triangle, points[3];
} shadow_signs[6] = {{3, 0, {0, 1, 2}}, {5, 1, {1, 7, 2}}, {7, 2, {2, 3, 4}}, {10, 4, {4, 5, 6}}, {13, 6, {1, 7, 2}},
              {15, 7, {7, 8, 9}}};

static int shadow_packet_unlike(const uint8_t *data, uint32_t at, const PortShadowPlaced *m) {
    static const uint32_t point_at[PORT_SHADOW_STRIP] = {1, 2, 4, 6, 8, 9, 11, 12, 14, 16};

    for (int k = 0; k < PORT_SHADOW_STRIP; k++) {
        const PortShadowPoint *p = &m->strip[k];
        uint32_t q = at + point_at[k];

        if (shadow_point_unlike(data, q, 0, p->x) || shadow_point_unlike(data, q, 1, p->y) ||
            shadow_point_unlike(data, q, 2, p->z)) {
            return 1;
        }
    }
    for (int i = 0; i < 6; i++) {
        const uint32_t *p = shadow_signs[i].points;
        uint32_t vu = word_at(data, at + shadow_signs[i].qword, 0) == SHADOW_SUBTRACT;
        uint32_t maths = (m->subtracts >> shadow_signs[i].triangle) & 1u;

        if (vu != maths && sliver(data, at + point_at[p[0]], at + point_at[p[1]], at + point_at[p[2]])) {
            shadow_slivers++;
        } else if (vu != maths) {
            shadow_mismatch(FIELD_SHADOW_SIGN, shadow_run.triangle, m->facing, vu, maths);
            return 1;
        }
    }
    return 0;
}

void port_draw_check_shadow(const uint8_t *data, PortDrawShadowKick kick) {
    PortShadowPlaced m;

    if (!shadow_run.pending || shadow == NULL || kick.triangle >= shadow->triangle_count ||
        kick.triangle < shadow_run.next) {
        return;
    }
    shadow_skip_to(kick.triangle);
    m = port_shadow_place(&shadow_run.setting, draw_record_shadow_triangle(shadow, kick.triangle));
    shadow_run.next = kick.triangle + 1;
    shadow_run.triangle = kick.triangle;
    tally.shadow_triangles++;
    if (!m.drawn) {
        if (shadow_drawn_unlike(m.facing)) {
            shadow_mismatch(FIELD_SHADOW_DRAWN, kick.triangle, m.facing, 1, 0);
            tally.shadow_misplaced++;
        }
        return;
    }
    shadow_drawn++;
    for (int t = 0; t < PORT_SHADOW_TRIANGLES; t++) {
        shadow_subtracting += (m.subtracts >> t) & 1u;
    }
    tally.shadow_misplaced += shadow_packet_unlike(data, kick.packet_at, &m) ? 1u : 0u;
}

/* ---- Step 5a: the 2D --------------------------------------------------------------------------------------------- */
#define GIF_PRIM 0x0u
#define GIF_RGBAQ 0x1u
#define GIF_ST 0x2u
#define GIF_UV 0x3u
#define GIF_XYZF2 0x4u
#define GIF_XYZ2 0x5u
#define GIF_AD 0xEu
#define GIF_TAGS_MOST 16u /* a 2D packet has one; more is not a packet of the three's */
#define FLAT_TME 0x10u
#define FLAT_FGE 0x20u
#define FLAT_CTXT 0x200u
#define XYZ_ADC 0x8000u

static void flat_mismatch(Field field, uint32_t vertex, double vu, double record) {
    field_mismatches[field]++;
    if (field_mismatches[field] <= SHOWN_EACH) {
        fprintf(stderr,
                "draw record check: frame %llu, 2D record %u vertex %u: %s unlike VU1's: VU1 %.7g, record %.7g\n",
                (unsigned long long)frames, flat_serial_met, vertex, field_names[field], vu, record);
        shown_mismatches++;
    }
}

/* a vertex's place as XYZF2 (F: its Z is the word's bits 4 to 27) or XYZ2 takes it, and whether it draws */
static void flat_place(PortDrawFlatVertex *v, const uint8_t *data, uint32_t q, int has_f) {
    v->x = (float)(word_at(data, q, 0) & 0xFFFFu) / 16.0f;
    v->y = (float)(word_at(data, q, 1) & 0xFFFFu) / 16.0f;
    v->z = has_f ? (word_at(data, q, 2) >> 4) & 0xFFFFFFu : word_at(data, q, 2);
    v->draws = (word_at(data, q, 3) & XYZ_ADC) == 0;
}

/* one PACKED register's qword into the vertex under way (a place adds the vertex); 0 when it is not the 2D's */
static int flat_register(PortDrawFlat *out, PortDrawFlatVertex *v, uint32_t reg, const uint8_t *data, uint32_t q) {
    switch (reg) {
    case GIF_AD:
        if ((word_at(data, q, 2) & 0xFFu) == GIF_PRIM) {
            out->prim = word_at(data, q, 0) & 0x7FFu;
            return 1;
        }
        if ((word_at(data, q, 2) & 0xFFu) == GIF_RGBAQ) {
            v->colour = word_at(data, q, 0);
            return 1;
        }
        return 0;
    case GIF_RGBAQ:
        v->colour = (word_at(data, q, 0) & 0xFFu) | (word_at(data, q, 1) & 0xFFu) << 8 |
                    (word_at(data, q, 2) & 0xFFu) << 16 | (word_at(data, q, 3) & 0xFFu) << 24;
        return 1;
    case GIF_ST:
        v->u = as_float(word_at(data, q, 0));
        v->v = as_float(word_at(data, q, 1));
        return 1;
    case GIF_UV:
        v->u = (float)(word_at(data, q, 0) & 0x3FFFu) / 16.0f;
        v->v = (float)(word_at(data, q, 1) & 0x3FFFu) / 16.0f;
        return 1;
    case GIF_XYZF2:
    case GIF_XYZ2:
        if (out->vertex_count == PORT_DRAW_FLAT_VERTICES) {
            return 0;
        }
        flat_place(v, data, q, reg == GIF_XYZF2);
        out->vertices[out->vertex_count++] = *v;
        return 1;
    default:
        return 0;
    }
}

/* the packet VU1 kicks at TOP (PACKED GIF tags to the one with EOP) in a 2D record's terms; 0 when it is not one the
   three build */
static int read_flat_packet(const uint8_t *data, uint32_t top, PortDrawFlat *out) {
    PortDrawFlatVertex v;
    uint32_t q = top;

    memset(out, 0, sizeof(*out));
    memset(&v, 0, sizeof(v));
    for (uint32_t tags = 0; tags < GIF_TAGS_MOST; tags++) {
        uint64_t tag, regs;
        uint32_t nloop, nreg;

        memcpy(&tag, qword_at(data, q), 8);
        memcpy(&regs, qword_at(data, q) + 8, 8);
        q++;
        nloop = (uint32_t)(tag & 0x7FFF);
        nreg = (uint32_t)(tag >> 60) == 0 ? 16u : (uint32_t)(tag >> 60);
        if ((tag >> 46) & 1) {
            out->prim = (uint32_t)(tag >> 47) & 0x7FFu;
        }
        if (((tag >> 58) & 3) != 0) {
            return 0; /* (not PACKED) */
        }
        for (uint32_t l = 0; l < nloop; l++) {
            for (uint32_t r = 0; r < nreg; r++, q++) {
                if (!flat_register(out, &v, (uint32_t)(regs >> (4 * r)) & 0xFu, data, q)) {
                    return 0;
                }
            }
        }
        if ((tag >> 15) & 1) {
            return 1;
        }
    }
    return 0;
}

/* the packet's vertices against the record's: each field as the GS takes it */
static int flat_unlike(const PortDrawFlat *vu, const PortDrawFlat *record) {
    if (vu->prim != record->prim) {
        flat_mismatch(FIELD_FLAT_PRIM, 0, vu->prim, record->prim);
        return 1;
    }
    if (vu->vertex_count != record->vertex_count) {
        flat_mismatch(FIELD_FLAT_COUNT, 0, vu->vertex_count, record->vertex_count);
        return 1;
    }
    for (uint32_t i = 0; i < vu->vertex_count; i++) {
        const PortDrawFlatVertex *a = &vu->vertices[i], *b = &record->vertices[i];

        if (a->x != b->x || a->y != b->y) {
            flat_mismatch(FIELD_FLAT_PLACE, i, a->x != b->x ? a->x : a->y, a->x != b->x ? b->x : b->y);
            return 1;
        }
        if (a->z != b->z) {
            flat_mismatch(FIELD_FLAT_DEPTH, i, a->z, b->z);
            return 1;
        }
        if (a->colour != b->colour) {
            flat_mismatch(FIELD_FLAT_COLOUR, i, a->colour, b->colour);
            return 1;
        }
        if ((vu->prim & FLAT_TME) && (a->u != b->u || a->v != b->v)) {
            flat_mismatch(FIELD_FLAT_UV, i, a->u != b->u ? a->u : a->v, a->u != b->u ? b->u : b->v);
            return 1;
        }
        if (a->draws != b->draws) {
            flat_mismatch(FIELD_FLAT_DRAWS, i, a->draws, b->draws);
            return 1;
        }
    }
    return 0;
}

/* a 2D record met with no run since: not run */
static void close_flat(void) {
    if (flat != NULL) {
        tally.flats_unrun++;
    }
    flat = NULL;
}

/* a 2D record's MARK: the 0x786 run after it is its */
static void flat_met(const DrawStateKept *met) {
    close_flat();
    flat = draw_record_flat(met);
    flat_serial_met = met->flat;
}

/* a 0x786 run: its packet against the record met before it */
static void flat_run(const uint8_t *data, uint32_t top) {
    static PortDrawFlat read; /* (the game's thread alone) */

    if (flat == NULL) {
        tally.flats_unrecorded++;
        return;
    }
    tally.flats++;
    if (!read_flat_packet(data, top, &read)) {
        flat_mismatch(FIELD_FLAT_PACKET, 0, 0, 0);
        tally.flat_mismatches++;
    } else if (flat_unlike(&read, flat)) {
        tally.flat_mismatches++;
    }
    flat_types[flat->prim & 7]++;
    flats_textured += (flat->prim & FLAT_TME) != 0;
    flats_from_file += (flat->prim & FLAT_TME) && flat->texture.table_sent != NULL;
    flats_animated += (flat->prim & FLAT_TME) && flat->texture.animation != 0;
    flats_fogged += (flat->prim & FLAT_FGE) != 0;
    flats_context2 += (flat->prim & FLAT_CTXT) != 0;
    flat = NULL;
}

/* ---- The taps -------------------------------------------------------------------------------------------------- */
/* a camera's or a fog's MARK: VU1's from here on */
static void state_met(uint32_t mark) {
    const DrawStateKept *met = draw_record_state(mark);
    int known = met != NULL && met->read;

    if (met != NULL && met->kind == DRAW_STATE_BILLBOARDS) {
        billboards_met(met);
        return;
    }
    if (met != NULL && met->kind == DRAW_STATE_SHADOW) {
        shadow_met(met);
        return;
    }
    if (met != NULL && met->kind == DRAW_STATE_FLAT) {
        flat_met(met);
        return;
    }
    if (met == NULL || met->kind == DRAW_STATE_CAMERA) {
        camera_known = known;
        if (known) {
            memcpy(camera_matrices, met->matrices, sizeof(camera_matrices));
        }
        if (known && met->has_view) {
            memcpy(camera_view, met->view, sizeof(camera_view));
            view_known = 1;
        }
    }
    if (met == NULL || met->kind == DRAW_STATE_FOG) {
        fog_known = known;
        if (known) {
            chain_fog = met->fog;
        }
    }
}

void port_draw_check_mark(uint32_t mark) {
    if (DRAW_MARK_IS(mark, DRAW_MARK_BATCH)) {
        return; /* (--draw native's: VU1 runs no batch) */
    }
    if (DRAW_MARK_IS(mark, DRAW_MARK_STATE)) {
        state_met(mark);
        return;
    }
    if (current != NULL && (mark & 0xFFFFu) == (current_serial & 0xFFFFu) && !setup_run && batches_run == 0) {
        return; /* (the same record's MARK again, before its set-up) */
    }
    close_current();
    current = draw_record_find(mark);
    current_serial = mark;
    batches_run = 0;
    setup_run = 0;
}

void port_draw_check_sent(const void *data, uint32_t qwords) {
    if (send_count < SENDS_KEPT) {
        sends[send_count].data = data;
        sends[send_count].qwords = qwords;
        send_count++;
    }
}

void port_draw_check_run(uint32_t pc, const uint8_t *data, uint32_t top) {
    unsigned found = 0;

    memset(&running, 0, sizeof(running));
    finish_particle();
    finish_shadow_run();
    if (pc == ENTRY_SHADOW) {
        shadow_run_met(data, top);
        send_count = 0;
        return;
    }
    if (pc == ENTRY_BILLBOARDS) {
        particle_run(data, top);
        send_count = 0;
        return;
    }
    if (pc == ENTRY_FLAT) {
        flat_run(data, top);
        send_count = 0;
        return;
    }
    if (pc != ENTRY_SETUP && pc != ENTRY_LIGHT_MAP && pc != ENTRY_CLIP && pc != ENTRY_NOCLIP) {
        send_count = 0;
        return;
    }
    if (current != NULL && draw_record_find(current_serial) != current) {
        current = NULL; /* (no longer kept) */
    }
    if (pc == ENTRY_SETUP) {
        if (current == NULL || setup_run) {
            tally.unrecorded++;
        } else {
            setup_run = 1;
            tally.records++;
        }
        send_count = 0;
        return;
    }
    if (current == NULL || batches_run >= current->batch_count) {
        tally.unrecorded++;
        send_count = 0;
        return;
    }
    running.point_lights_late = 0;
    check_model(&found, current, batches_run, pc, data);
    check_batch(&found, current, batches_run, pc, data, top);
    running.record = current;
    running.batch = draw_record_batch(current, batches_run);
    running.pc = pc;
    running.index = batches_run;
    running.input_alike = found == 0;
    batches_run++;
    tally.batches++;
    tally.mismatches += found;
    send_count = 0;
}


/* ---- Step 2b: the strip against the record's maths ------------------------------------------------------------ */
/* How near the maths must come to VU1's: XYZF2's x, y and z to a sixteenth (12.4) and a little for the VU's own float
   rounding where they are large; S/Q and T/Q (the texture's place) and Q to 1 part in 10^4; each colour within 1
   (VU1 truncates), the light map's alpha within 2 (it truncates twice); the fog's F within 1. */
#define PLACE_SIXTEENTHS 1.0
#define PLACE_PART 1e-5
#define STQ_PART 1e-4
#define COLOUR_UNITS 1.0
#define LIGHT_MAP_ALPHA_UNITS 2.0
#define FOG_UNITS 1.0

static void vertex_mismatch(unsigned *found, Field field, const PortModelPlaced *p, uint32_t vertex, uint32_t lane,
                            double vu, double maths) {
    const DrawRecordKept *k = running.record;

    *found |= 1u;
    field_mismatches[field]++;
    if (field_mismatches[field] <= SHOWN_EACH) {
        fprintf(stderr,
                "draw record check: frame %llu, record %u (mesh %u of %p) batch %u, program 0x%03X, vertex %u: %s "
                "unlike VU1's: lane %u VU1 %.6g, maths %.6g (its fog %.6g, w %.6g)\n",
                (unsigned long long)frames, k->serial, k->record.mesh, k->record.identity, running.index, running.pc,
                vertex, field_names[field], lane, vu, maths, (double)p->fog / 512.0, (double)p->screen[3]);
        shown_mismatches++;
    }
}

static int near_enough(double vu, double maths, double units, double part) {
    return fabs(vu - maths) <= units + part * fabs(maths);
}

static float word_float(const uint8_t *data, uint32_t q, int field) {
    return as_float(word_at(data, q, field));
}

/* XYZF2's x, y, z: FTOI4 of the screen point divided by w (saturating) */
static double sixteenths(float coordinate, float w) {
    double v = (double)coordinate / (double)w * 16.0;

    return v > 2147483647.0 ? 2147483647.0 : v < -2147483648.0 ? -2147483648.0 : v;
}

static void check_vertex(unsigned *found, PortModelPass pass, uint32_t i, const PortModelPlaced *p,
                         const uint8_t *data, uint32_t at) {
    uint32_t w = word_at(data, at + 2, 3), vu_fog = (w >> 4) & 0xFF;
    int drawn_not = (p->flags & (PORT_PLACED_NO_KICK | PORT_PLACED_FOGGED_OUT)) != 0;
    float q = 1.0f / p->screen[3];
    double maths_fog = p->fog;
    double fog_apart = fabs((double)vu_fog - maths_fog);

    if (p->screen[3] == 0.0f || !isfinite(p->screen[3])) {
        tally.degenerate++; /* (w 0: no place; the first frames of an area, before its camera is set) */
        return;
    }
    for (uint32_t lane = 0; lane < 3; lane++) {
        double vu = (double)(int32_t)word_at(data, at + 2, (int)lane);
        double maths = sixteenths(p->screen[lane], p->screen[3]);

        if (!near_enough(vu, maths, PLACE_SIXTEENTHS, PLACE_PART)) {
            vertex_mismatch(found, lane < 2 ? FIELD_PLACE : FIELD_DEPTH, p, i, lane, vu, maths);
            break;
        }
    }
    {
        double vu_q = word_float(data, at, 2), maths_q = p->stq[2] * q;

        if (!near_enough(vu_q, maths_q, 0.0, STQ_PART)) {
            vertex_mismatch(found, FIELD_STQ, p, i, 2, vu_q, maths_q);
        } else {
            for (uint32_t lane = 0; lane < 2; lane++) {
                double vu = word_float(data, at, (int)lane) / vu_q, maths = p->stq[lane] / p->stq[2];

                if (!near_enough(vu, maths, STQ_PART, STQ_PART)) {
                    vertex_mismatch(found, FIELD_STQ, p, i, lane, vu, maths);
                    break;
                }
            }
        }
    }
    for (uint32_t lane = 0; lane < 4; lane++) {
        double vu = (double)(int32_t)word_at(data, at + 1, (int)lane), maths = p->colour[lane];
        double units = pass == PORT_MODEL_LIGHT_MAPPED && lane == 3 ? LIGHT_MAP_ALPHA_UNITS : COLOUR_UNITS;

        if (!(vu >= floor(maths) - units && vu <= floor(maths) + units)) {
            vertex_mismatch(found, FIELD_COLOUR, p, i, lane, vu, maths);
            break;
        }
    }
    if (fog_apart > FOG_UNITS && fog_apart < 256.0 - FOG_UNITS && !(p->flags & PORT_PLACED_FOGGED_OUT)) {
        vertex_mismatch(found, FIELD_FOG_F, p, i, 3, vu_fog, maths_fog);
    }
    /* not drawn in the maths: VU1's ADC set; VU1's set and not the maths': a triangle left to its clipper (0x4000) */
    if (drawn_not ? !(w & 0x8000u) : (w & 0x8000u) && !(w & 0x4000u)) {
        vertex_mismatch(found, FIELD_KICK, p, i, 3, (double)(w & 0xC000u), (double)p->flags);
    }
}

/* the point lights the batch's maths take: the record's, or VU1's where the game wrote them after the send */
static const PortDrawPointLight *point_lights_for(const DrawRecordKept *k, const uint8_t *data) {
    static PortDrawPointLight from_vu[PORT_DRAW_POINT_LIGHTS];
    const DrawPointLightsKept *points = draw_record_point_lights(k);

    if (running.point_lights_late) {
        for (uint32_t i = 0; i < PORT_DRAW_POINT_LIGHTS; i++) {
            memcpy(&from_vu[i], qword_at(data, 0x3C + 2 * i), sizeof(from_vu[i]));
        }
        return from_vu;
    }
    return points != NULL ? points->lights : from_vu;
}

void port_draw_check_strip(const uint8_t *data, uint32_t strip_at) {
    static PortModelPlaced placed[256];
    const DrawRecordKept *k = running.record;
    const PortDrawRecord *r;
    const PortDrawBatch *b;
    PortModelPass pass;
    PortModelState state;
    PortModelSetup setup;
    PortModelMaterial material;
    PortModelBatchVertices vertices;
    PortModelMorphLayout morph;

    if (k == NULL || running.batch == NULL) {
        return;
    }
    r = &k->record;
    b = &running.batch->batch;
    if (!running.input_alike || b->vertex_count > 256 || nloop_of_tag(data, strip_at) != b->vertex_count) {
        tally.not_compared++;
        return;
    }
    morph.count = r->morph_count;
    morph.qwords = r->morph_mode;
    vertices = port_model_vertices(b->vertices_sent, b->vertex_qwords, b->vertex_count, r->vertex_format, morph);
    if (vertices.vertices == NULL) {
        tally.not_compared++;
        return;
    }
    pass = word_at(data, 42, 2) == 2 ? PORT_MODEL_LIGHT_MAPPED : running.pc == ENTRY_NOCLIP ? PORT_MODEL_INSIDE
                                                                                           : PORT_MODEL_LIT;
    state.record = r;
    state.camera = (const PortDrawMatrix *)camera_matrices;
    state.view = (const PortDrawMatrix *)&camera_view;
    state.fog = &chain_fog;
    state.waves = &k->waves;
    state.point_lights = point_lights_for(k, data);
    setup = port_model_setup(&state);
    material = port_model_material(b, running.batch->effect_colour);
    port_model_place(&setup, &material, pass, &vertices, placed);
    for (uint32_t i = 0; i < vertices.count; i++) {
        unsigned found = 0;

        check_vertex(&found, pass, i, &placed[i], data, strip_at + 1 + 3 * i);
        tally.vertex_mismatches += found;
    }
    tally.strips++;
    tally.vertices += vertices.count;
}

void draw_record_check_frame(void) {
    close_current();
    close_billboards();
    close_shadow();
    close_flat();
    port_model_vertices_frame(NULL, NULL);
    frames++;
    if (shown_mismatches != reported_mismatches) {
        fprintf(stderr, "draw record check: %llu batches unlike VU1's so far (of %llu)\n",
                (unsigned long long)tally.mismatches, (unsigned long long)tally.batches);
        reported_mismatches = shown_mismatches;
    }
}

void draw_record_check_start(void) {
    on = 1;
    memset(&tally, 0, sizeof(tally));
    memset(field_mismatches, 0, sizeof(field_mismatches));
    point_lights_written_after = 0;
    shown_mismatches = reported_mismatches = 0;
    frames = 0;
    current = NULL;
    memset(&running, 0, sizeof(running));
    send_count = 0;
    camera_known = view_known = fog_known = 0;
    billboards = NULL;
    particles_run = 0;
    memset(&particle, 0, sizeof(particle));
    memset(particle_prims, 0, sizeof(particle_prims));
    particles_written_after = 0;
    particles_fogged = particles_textured = particles_fst = 0;
    particles_shown = particles_drawn = 0;
    shadow = NULL;
    shadow_ran = 0;
    memset(&shadow_run, 0, sizeof(shadow_run));
    shadow_drawn = shadow_subtracting = shadow_edge_on = shadow_slivers = 0;
    flat = NULL;
    flat_serial_met = 0;
    memset(flat_types, 0, sizeof(flat_types));
    flats_textured = flats_from_file = flats_animated = flats_fogged = flats_context2 = 0;
}

PortDrawCheckTally port_draw_check_tally(void) {
    return tally;
}
