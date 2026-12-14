/* The draw records as port/platform/draw_record.c keeps them, for its check (draw_record_check.c). Private to
   them. One thread: the game's. */
#ifndef PORT_DRAW_RECORD_INTERNAL_H
#define PORT_DRAW_RECORD_INTERNAL_H

#include <stdint.h>

#include "port/draw_record.h"

/* A MARK's kind, its bits 15 and 14: */
#define DRAW_MARK_KIND 0xC000u
#define DRAW_MARK_STATE 0x8000u /* a piece of the chain's state (its serial's low 14 bits below) */
#define DRAW_MARK_BATCH 0xC000u /* (--draw native) a batch of the record met last (its number in it below) */
/* else (bit 15 clear) a record (its serial's low 15 bits) */
#define DRAW_MARK_IS(mark, kind) (((mark) & DRAW_MARK_KIND) == (kind))
#define DRAW_MARK_IS_RECORD(mark) (((mark) & 0x8000u) == 0)

/* A piece of VU1's state the chain sets, where its MARK is: what follows in the chain has it */
typedef enum DrawStateKind {
    DRAW_STATE_CAMERA, /* matrices (VU1 0x00-0x0F), and the view (0x10-0x13) if has_view */
    DRAW_STATE_FOG,    /* VU1 0x59 */
    DRAW_STATE_ANIMATION, /* (3f) an animated texture drawn: the models after it sample it (draw_record_animation) */
    DRAW_STATE_BILLBOARDS, /* (4a) a billboard draw begun: the particles' runs after it are its own
                              (draw_record_billboards) */
    DRAW_STATE_SHADOW,     /* (4c) a kagg record's triangles: the shadow run after it is its own (draw_record_shadow) */
    DRAW_STATE_SHADOW_STRETCH, /* (4d) where the game's shadows' stretch was: its colour (shadow_colour) */
    DRAW_STATE_FLAT,           /* (5a) a 2D packet: the 0x786 run after it is its own (draw_record_flat) */
} DrawStateKind;

/* As the frame's chain sends it: what the game sends by reference read when the frame was sent */
typedef struct DrawStateKept {
    DrawStateKind kind;
    uint32_t serial;
    int read; /* the frame was sent and the references read */
    int has_view;
    PortDrawMatrix matrices[4];
    PortDrawMatrix view;
    PortDrawFog fog;
    const PortDrawMatrix *matrices_at; /* the game's, until read (NULL: a copy) */
    const PortDrawMatrix *view_at;
    const PortDrawFog *fog_at;
    uint32_t animation;  /* (DRAW_STATE_ANIMATION) the animation's serial (draw_record_animation) */
    uint32_t billboards; /* (DRAW_STATE_BILLBOARDS) the draw's serial (draw_record_billboards) */
    uint32_t shadow;     /* (DRAW_STATE_SHADOW) the kagg record's serial (draw_record_shadow) */
    uint32_t shadow_colour; /* (DRAW_STATE_SHADOW_STRETCH) PortDrawShadowStretch.colour */
    uint32_t flat;          /* (DRAW_STATE_FLAT) the 2D record's serial (draw_record_flat) */
} DrawStateKept;

/* A kagg record and its triangles, copied when the frame was sent (draw_record_shadow_triangle) */
typedef struct DrawShadowKept {
    PortDrawShadow shadow;
    uint32_t serial;
    int read;                /* the frame was sent and its triangles copied */
    uint32_t triangle_count; /* copied (all of them, unless more than the ring holds) */
    uint64_t first_triangle; /* the serial of its first */
} DrawShadowKept;

/* A billboard draw and its particles (draw_record_particle) */
typedef struct DrawBillboardsKept {
    PortDrawBillboards draw;
    uint32_t serial;
    uint32_t particle_count;
    uint64_t first_particle; /* the serial of its first particle */
} DrawBillboardsKept;

/* Point lights sent for the models after, read when the frame was sent */
typedef struct DrawPointLightsKept {
    PortDrawPointLight lights[PORT_DRAW_POINT_LIGHTS];
    const PortDrawPointLight *at[PORT_DRAW_POINT_LIGHTS]; /* the game's (Glow.regs: the glows' fixed table) */
    uint32_t count;
    int read;
} DrawPointLightsKept;

/* A record with the state it took when it was made */
typedef struct DrawRecordKept {
    PortDrawRecord record;
    PortDrawWaves waves;
    uint64_t point_lights;     /* the serial of the point lights it took (draw_record_point_lights) */
    uint32_t serial;           /* its number, from 0; its MARK is the low 15 bits */
    uint32_t batch_count;
    uint64_t first_batch;      /* the serial of its first batch */
} DrawRecordKept;

/* A batch with the effect colour set when it was made */
typedef struct DrawBatchKept {
    PortDrawBatch batch;
    int32_t effect_colour[4];
} DrawBatchKept;

/* The record a MARK names, NULL when it is no longer kept (or never was) */
const DrawRecordKept *draw_record_find(uint32_t mark);
/* The state a MARK (DRAW_MARK_STATE) names, NULL when no longer kept */
const DrawStateKept *draw_record_state(uint32_t mark);
/* Its batch n (below batch_count), NULL when no longer kept */
const DrawBatchKept *draw_record_batch(const DrawRecordKept *kept, uint32_t n);
/* The animation an animation's state names, NULL when no longer kept */
const PortDrawAnimation *draw_record_animation(const DrawStateKept *kept);
/* The billboard draw a billboards' state names, NULL when no longer kept */
const DrawBillboardsKept *draw_record_billboards(const DrawStateKept *kept);
/* Its particle n (below particle_count) as the frame sent it, NULL when no longer kept or not read yet */
const PortDrawParticle *draw_record_particle(const DrawBillboardsKept *kept, uint32_t n);
/* (the check's) Where the game keeps it: what the game's memory holds now, NULL when no longer kept */
const PortDrawParticle *draw_record_particle_at(const DrawBillboardsKept *kept, uint32_t n);
/* The kagg record a shadow's state names, NULL when no longer kept */
const DrawShadowKept *draw_record_shadow(const DrawStateKept *kept);
/* Its triangle n as the frame sent it, NULL when no longer kept, not copied or not read yet */
const PortDrawShadowTriangle *draw_record_shadow_triangle(const DrawShadowKept *kept, uint32_t n);
/* The 2D record a flat's state names, NULL when no longer kept */
const PortDrawFlat *draw_record_flat(const DrawStateKept *kept);
/* The point lights a record took, NULL when no longer kept */
const DrawPointLightsKept *draw_record_point_lights(const DrawRecordKept *kept);
/* Records made so far */
uint64_t draw_record_count(void);
/* Forgets every record and the state set (the tests) */
void draw_record_reset(void);
/* (draw_native.c) The frame was sent */
void draw_native_frame(void);
/* (draw_record_check.c) Turns the check on without the variable and clears what it found (the tests) */
void draw_record_check_start(void);
/* (draw_record_check.c) The frame was sent: the checks so far are written to stderr when they found something new */
void draw_record_check_frame(void);

#endif
