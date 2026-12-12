/* What VU1's mesh programs do to a model's vertices, as plain float maths (docs/plans/native-renderer.md, step 2b):
   the reference the vertex shader (port/gs/scene/shaders/scn_model.vert) is written from, and what
   STA_SCENE_RECORD_CHECK compares with VU1's output vertex by vertex.

   VU1's set-up (MSCAL 0x000) and its batch programs (0x096, 0x094, 0x372; port/platform/vu1_mesh.c) read as
   formulas, without the VU's arithmetic (its float rounding, FTOI's truncation, its sine's series): the morphs, the
   effects (the texture's ripple, S T from the screen, the positions' wave), the transform by the vertex's bone, the
   fog, the four lights and the point lights, the material's colours, and the light map pass. What the program only
   does for the GS (12.4 positions, the 16-bit wrap, its clipper's pieces) is not done: the GPU divides and clips.
   The fog is the exception, kept as the PS2 has it: the game's fog constants run far past the GS's 8 bits (a "most"
   of 300,000 and more, 2026-12-12), so the F the GS draws with is the low bits of VU1's fixed-point fog, and their
   carry into XYZF2's ADC leaves whole batches undrawn. Which batches the PS2 draws, and how light-mapped ones fade,
   depend on those bits, so F and the carry (PORT_PLACED_FOGGED_OUT) are worked out from them.

   One thing VU1 does is not done: with morphs, its effects come from the wrong register (0x0B3 reads the mode
   word from vf31, where the morphs left their last blended qword), so a morphing batch has a ripple, S T from the
   screen or a wave by accident of its last vertex's bits. The maths take the record's effects. (The game was not seen
   to draw a morph, 2026-12-12; STA_SCENE_RECORD_CHECK would show one unlike VU1's.)

   In two steps, as VU1 and the GPU both take them: port_model_setup once a record (its bones' matrices, lights in
   each bone's space: VU1 0x000), then port_model_place over each batch's vertices. PortModelSetup is laid out as
   std430 lays out scn_model.vert's ModelSetup (vec4s and uvec4s), to be the shader's per-record block as it is.

   Matrices are VU layout, as draw_record.h's: m[i] is a column (v' = m[0] v.x + m[1] v.y + m[2] v.z + m[3] v.w).

   No state; any thread. */
#ifndef PORT_MODEL_MATHS_H
#define PORT_MODEL_MATHS_H

#include <stdint.h>

#include "port/draw_record.h"
#include "port/model_vertices.h"

#ifdef __cplusplus
extern "C" {
#endif

/* What a record's batches are drawn with: the record, and the chain's state where its MARK is */
typedef struct PortModelState {
    const PortDrawRecord *record;
    const PortDrawMatrix *camera;   /* [4]: the camera's matrices (VU1 0x00-0x0F): 0 to the screen, 1 to the clip test's
                                       space */
    const PortDrawMatrix *view;     /* the frame's view (0x10-0x13): the light map's normals */
    const PortDrawFog *fog;
    const PortDrawWaves *waves;
    const PortDrawPointLight *point_lights; /* record->point_light_count of them */
} PortModelState;

/* VU1 0x000's work, once a record. Every field 16 bytes or a whole number of them. */
typedef struct PortModelSetup {
    PortDrawMatrix screen[PORT_DRAW_BONES];    /* camera 0 times the bone: the model to the GS's screen (x and y in
                                                  pixels with the GS's offset, z the depth, before the divide by w) */
    PortDrawMatrix clip[PORT_DRAW_BONES];      /* camera 1 times the bone: the clip test's space (inside: |x|, |y|,
                                                  |z| <= w); with the clip test the fog is by its w */
    PortDrawMatrix inverse[PORT_DRAW_BONES];   /* each bone turned back (rigid: its rotation transposed) */
    PortDrawMatrix view;                       /* the frame's view */
    PortDrawMatrix camera;                     /* camera 0 (S T from the screen, waved) */
    PortDrawMatrix wave_back;                  /* inverse[0] turned back (the positions' wave) */
    float light_rows[PORT_DRAW_BONES][4][4];   /* per bone: the four lights' directions in its space, as rows
                                                  (row i: each light's i-th component; row 3 unused) */
    float light_bias[4];                       /* each light's direction's w, plus the default light's z */
    float light_colour[4][4];
    float ambient[4];                          /* (VU1 0x2B: x, y the extra colour's material and vertex parts; z,
                                                  w the third material colour's and the vertex's) */
    float default_light[4];                    /* (0x29: x, y the lit colour's material and vertex parts) */
    float extra_colour[4];
    float point_position[PORT_DRAW_POINT_LIGHTS][4]; /* in the first bone's space; w its falloff (the game's) */
    float point_colour[PORT_DRAW_POINT_LIGHTS][4];   /* w: its own plus the default light's z */
    float fog[4];                              /* x the most, y where it starts, z its scale (VU1 0xBE), w the least */
    float morph_weights[2][4];                 /* the base shape's, then each target's (past morph_count: 0) */
    float ripple[4];                           /* the texture's ripple: phase, (pi), frequency / 512, amount * 512 */
    float position_wave[4];                    /* the positions' wave, the same */
    uint32_t bone_count, point_light_count, clip_test, vertex_format; /* clip_test: 1 with the record's clip test */
    uint32_t morph_count, morph_qwords, effects, unused;              /* effects: PORT_MODEL_EFFECT_* */
} PortModelSetup;

/* PortModelSetup.effects */
#define PORT_MODEL_EFFECT_RIPPLE 0x1u        /* the texture's ripple on S T (record.ripple) */
#define PORT_MODEL_EFFECT_SCREEN_ST 0x2u     /* S T from where the vertex lands on the screen */
#define PORT_MODEL_EFFECT_SCREEN_ST_WAVED 0x4u /* the same, each vertex moved by the ripple's wave first */
#define PORT_MODEL_EFFECT_POSITION_WAVE 0x8u /* the positions moved by their wave */

PortModelSetup port_model_setup(const PortModelState *state);

/* A batch's material colours (PortDrawBatch.material's first three rows, or an effect's two and its colour), as
   VU1 has them: 4.12 turned to floats (1.0: 4096) */
typedef struct PortModelMaterial {
    float rows[3][4];
} PortModelMaterial;

PortModelMaterial port_model_material(const PortDrawBatch *batch, const int32_t effect_colour[4]);

/* Which of VU1's programs a batch's vertices go through (PortDrawBatch.pass): */
typedef enum PortModelPass {
    PORT_MODEL_INSIDE = 0,       /* 0x372 (PORT_PASS_INSIDE): the batch wholly inside the view. Every vertex by the
                                    first bone, the fog by the screen's w, no morphs or effects. (VU1 reads its
                                    positions as format 1's whatever the record says; the game sends it no other) */
    PORT_MODEL_LIT = 1,          /* 0x096 (PORT_PASS_CLIPPED), and 0x094's first pass: each vertex by its bone, the
                                    fog by the clip test's w (or the screen's, without the clip test) */
    PORT_MODEL_LIGHT_MAPPED = 2, /* 0x094's second pass: as PORT_MODEL_LIT, S T from the normals, no lights, white,
                                    the alpha by the fog */
} PortModelPass;

/* PortModelPlaced.flags */
#define PORT_PLACED_NO_KICK 0x1u    /* the vertex's kick bit: the triangle ending here is not drawn */
#define PORT_PLACED_FOGGED_OUT 0x2u /* the fixed-point fog's bit 14 (its carry into ADC): the triangle ending here is
                                       not drawn */

/* A vertex as the batch's pass draws it */
typedef struct PortModelPlaced {
    float screen[4];  /* the GS's screen before the divide (PortModelSetup.screen's) */
    float clip[4];    /* the clip test's space */
    float stq[3];     /* S, T, Q before the divide (the GS's S/Q, T/Q: the texture's place) */
    float fog;        /* the GS's F, 0-255: bits 3-10 of the fog in 1/4096ths (VU1: its FTOI12 << 1, XYZF2 bits
                         4-11) */
    float colour[4];  /* RGBA, 0-255 as the GS's (alpha 128 is 1.0), unrounded */
    uint32_t flags;   /* PORT_PLACED_* */
} PortModelPlaced;

/* The batch's count vertices placed, coloured and fogged as the pass draws them, into out[0 .. count) */
void port_model_place(const PortModelSetup *setup, const PortModelMaterial *material, PortModelPass pass,
                      const PortModelBatchVertices *batch, PortModelPlaced *out);

#ifdef __cplusplus
}
#endif

#endif
