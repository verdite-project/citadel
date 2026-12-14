/* What VU1's billboard program (MSCAL 0x4EE, port/platform/vu1_billboard.c) does to an effect's particle, as plain
   float maths (docs/plans/native-renderer.md, step 4a): the reference the renderer's vertex shader is written from
   (scn_billboard.vert, 4b), and what STA_SCENE_RECORD_CHECK compares with VU1's packet particle by particle.

   The particle's place goes through the camera's first matrix to the screen and its second to the clip test's space;
   outside the test's view (any of |x|, |y|, |z| past |w|), or not marked shown, it is not drawn. Its size goes
   through the fourth matrix's first two columns (the projection: the size as the screen sees it at the eye's
   distance), both divided by the place's w. The square's corners are that size from the place on the screen,
   turned by the particle's angle (its cosine; the sine taken as the root of 1 - cos^2, so 0 or more: the game
   flips the cosine's sign for the other half turn), and raised by the draw's raise in depth. Its S T are its
   rectangle's corners, in texels.

   Two things are kept from the VU because they show: the colour reaches the GS through a float add (0 + the colour's
   bits), so a colour whose top bits make a denormal (alpha 0 and blue under 0x80) comes out 0; and the corners'
   order with the texture's (PORT_DRAW_PARTICLE_ST_TURNED). Not kept: FTOI4's truncation of the place and S T (the
   GPU takes them in float), the fog's F (the effects fog their alpha themselves, Sfx_DrawBillboard), and the middle
   two corners' depth: the program never sets those registers' z, so VU1 adds the place's depth to what was left
   there. After a billboard that is its own corner as a whole number (FTOI4), which the VU reads as a denormal, 0; after
   another program, whatever that one left (3% of the particles drawn). Here they have the place's depth, and
   STA_SCENE_RECORD_CHECK does not compare them.

   Matrices are VU layout (draw_record.h's): m[i] is a column. No state; any thread. */
#ifndef PORT_BILLBOARD_MATHS_H
#define PORT_BILLBOARD_MATHS_H

#include <stdint.h>

#include "port/draw_record.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A corner on the GS's screen: x, y in pixels with the GS's offset, z its depth (whole units, as the GS's Z), u v in
   texels */
typedef struct PortBillboardCorner {
    float x, y, z;
    float u, v;
} PortBillboardCorner;

typedef struct PortBillboardPlaced {
    int drawn;                          /* 0: not drawn (not shown, or its place outside the clip test's view) */
    uint32_t prim;                      /* the GS PRIM (11 bits): 4 (a triangle strip) | the particle's bits */
    uint32_t colour;                    /* RGBA as the GS takes it */
    PortBillboardCorner corners[4];     /* as a strip: (-x -y), (-x +y), (+x -y), (+x +y) of the turned size */
    float w;                            /* the place's w on the screen (the eye's distance, as the camera has it) */
} PortBillboardPlaced;

/* The particle placed through camera (the chain's four matrices, VU1 0x00-0x0F) with the draw's raise */
PortBillboardPlaced port_billboard_place(const PortDrawMatrix camera[4], float raise,
                                         const PortDrawParticle *particle);

#ifdef __cplusplus
}
#endif

#endif
