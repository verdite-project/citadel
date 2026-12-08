/* A picture made smaller by a whole factor: each k x k block of pixels averaged, rounded (--compare-renderers at
   --scale 2 or 3: the scene renderer's picture against paraLLEl-GS's, which is the GS's own size). */
#ifndef PORT_PICTURE_SHRINK_H
#define PORT_PICTURE_SHRINK_H

#include <stdint.h>

/* rgba (width x height, R in the low byte) into out, (width / k) x (height / k): 1, or 0 when k is 0 or does not
   divide both sides */
int picture_shrink(const uint32_t *rgba, uint32_t width, uint32_t height, uint32_t k, uint32_t *out);

#endif
