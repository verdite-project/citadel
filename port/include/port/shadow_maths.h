/* What VU1's shadow program (MSCAL 0x678, port/platform/vu1_screen_model.c) does to a kagg triangle, as plain float
   maths (docs/plans/native-renderer.md, step 4c): what STA_SCENE_RECORD_CHECK compares with VU1's packets triangle by
   triangle, and what --draw native places the shadow's volumes by (4d).

   The triangle's corners go through their bones to the world. One facing away from the light (its normal, (B - A) x
   (C - A), against the light's direction below 0) is drawn out along it: each corner and the corner moved by the
   light go through the camera's clip matrix; a corner outside the clip test's view (any of |x|, |y|, |z| past |w|)
   drops the triangle. A moved corner outside it is brought back: behind the eye (w below 0), onto the clip space's
   plane z = 1, again until it is not; then back along the edge to the corner as far as the farthest plane it is
   outside. Both go to the screen through the camera's third matrix (clip space to the GS's), over w, scaled about
   the shadow's centre, in sixteenths (FTOI4: VU1 truncates them, and decides the sides' signs from those).

   The volume is ten points kicked as a strip, A B C its corners and a b c their moved ones: B C A a B b C c a b, its
   eight triangles the cap (B C A), the three sides (two triangles each) and the far cap (c a b). Each triangle adds
   to the count or subtracts from it (the GS's context 1 or 2) by which way its side faces on the screen.

   Matrices are VU layout (draw_record.h's): m[i] is a column. No state; any thread. */
#ifndef PORT_SHADOW_MATHS_H
#define PORT_SHADOW_MATHS_H

#include <stdint.h>

#include "port/draw_record.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PORT_SHADOW_STRIP 10    /* the strip's points */
#define PORT_SHADOW_TRIANGLES 8 /* its triangles: t is points t, t + 1, t + 2 */

/* A point on the GS's screen: x, y with the GS's offset, in pixels, and z; each in whole sixteenths as VU1 kicks
   them (FTOI4). The packets are XYZF2, whose Z is the word's bits 4 to 27: the GS's Z is z's whole part (24 bits). */
typedef struct PortShadowPoint {
    float x, y, z;
} PortShadowPoint;

typedef struct PortShadowPlaced {
    int drawn;                                /* 0: faces the light, or a corner outside the clip test's view */
    float facing; /* the normal's dot with the light over the two edges' lengths (B - A, C - A) and the light's:
                     below 0 faces away; near 0 edge-on, where VU1's float (its corners' rounding) decides its own way */
    PortShadowPoint strip[PORT_SHADOW_STRIP]; /* B C A a B b C c a b */
    uint32_t subtracts;                       /* bit t: triangle t subtracts from the count; else it adds */
} PortShadowPlaced;

/* What places a kagg record's triangles: the chain's camera (VU1 0x00-0x0F: its second matrix the clip test's, its
   third clip space to the screen), the bones the record before it sent (VU1 0x18 on: four, a corner's w picks one)
   and the record's light, centre and scale */
typedef struct PortShadowSetting {
    const PortDrawMatrix *camera; /* four */
    const PortDrawMatrix *bones;  /* four */
    const PortDrawShadow *shadow;
} PortShadowSetting;

PortShadowPlaced port_shadow_place(const PortShadowSetting *setting, const PortDrawShadowTriangle *triangle);

#ifdef __cplusplus
}
#endif

#endif
