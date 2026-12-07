/* PNG writing (port/platform/png.c) */
#ifndef PORT_PNG_H
#define PORT_PNG_H

#include <stdint.h>

/* Writes rgba (width * height pixels, R in the low byte, alpha ignored) to path as an RGB PNG; 1 when written. */
int port_png_write(const char *path, const uint32_t *rgba, uint32_t width, uint32_t height);

#endif
