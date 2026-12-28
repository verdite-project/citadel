/* One rectangle of a texture animation's layer drawn into its image, as the GS draws a sprite: the source read nearest
   or bilinear and repeated, times the layer's colour, blended onto what is there. The game draws scrolling and waving
   water, lava and sky this way, every frame, so it works a row at a time in loops the compiler makes vectors of.

   Pure: no state, no allocation (port/platform/texture_layer.c). */
#ifndef PORT_TEXTURE_LAYER_H
#define PORT_TEXTURE_LAYER_H

#include "port/model_texture.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The most a source or a target measures across or down */
#define PORT_TEXTURE_LAYER_MOST 1024

/* Whole pixels of the target, x1 and y1 past the last; the source's corners in sixteenths of a texel */
typedef struct {
    int x0, y0, x1, y1;
    int u0, v0, u1, v1;
} PortTextureRect;

/* 1 when port_texture_layer_draw takes them: the rectangle within the target, the source's size a power of two that
   the texture's own wrapping repeats, the blend's choices the GS's */
int port_texture_layer_valid(const PortTextureLayer *layer, const PortTextureRect *rect, uint32_t width,
                             uint32_t height);
/* Into `target`, `width` pixels across. Only what port_texture_layer_valid takes. */
void port_texture_layer_draw(const PortTextureLayer *layer, const PortTextureRect *rect, uint32_t *target,
                             uint32_t width);

#ifdef __cplusplus
}
#endif

#endif
