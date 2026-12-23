/* Made-up model draws in the game's ranges, for the checks of the draw records' maths (step 2b): the test against
   VU1's programs (tests/model_maths_test.c) and the GPU's check of the shader (STA_SCENE_MODEL_CHECK). Each is a
   record with the chain's state, one batch and its block as a model file holds it, in every mode VU1's mesh
   programs have, including those the game was not seen to use (2026-12-12: morphs, S T from the screen, the
   positions' wave, files in floats): a camera looking at the model, rigid bones, lights, point lights near it, fog
   (now and then the game's huge "most", whose fixed-point bits decide what is drawn), the waves.

   No state; any thread. */
#ifndef PORT_MODEL_SAMPLES_H
#define PORT_MODEL_SAMPLES_H

#include <stdint.h>

#include "port/draw_record.h"
#include "port/model_maths.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PORT_MODEL_SAMPLE_BLOCK_QWORDS 256 /* at most: 31 vertices and their morph targets */

typedef struct PortModelSample {
    PortDrawRecord record;
    PortDrawMatrix camera[4];
    PortDrawMatrix view;
    PortDrawFog fog;
    PortDrawWaves waves;
    PortDrawPointLight point_lights[PORT_DRAW_POINT_LIGHTS];
    PortDrawBatch batch;          /* pass, vertex count, PRIM, material; its block below (file and offsets unset) */
    int32_t effect_colour[4];
    uint32_t block[PORT_MODEL_SAMPLE_BLOCK_QWORDS * 4]; /* the batch's VIF codes and data, batch.vertex_qwords */
} PortModelSample;

/* The sample a seed makes (the same each time) */
PortModelSample port_model_sample(uint32_t seed);

/* Its record and state, for port_model_setup (pointing into sample) */
PortModelState port_model_sample_state(const PortModelSample *sample);

/* Which of a batch's passes its program draws first (PortDrawBatch.pass's: 0x372 the inside one, else lit) */
PortModelPass port_model_sample_first_pass(const PortModelSample *sample);

#ifdef __cplusplus
}
#endif

#endif
