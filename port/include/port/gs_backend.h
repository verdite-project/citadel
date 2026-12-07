/* A GS renderer behind port/platform/gs.c: paraLLEl-GS (port/gs/gs_parallel.cpp, --renderer gs). All calls on the
   game's thread. */
#ifndef PORT_GS_BACKEND_H
#define PORT_GS_BACKEND_H

#include <stddef.h>
#include <stdint.h>

#define PORT_GS_FRAME_PIXELS (2048u * 2048u)

/* A picture as scanned out: width * height pixels, R in the low byte. */
typedef struct {
    uint32_t width, height;
    uint32_t *rgba; /* PORT_GS_FRAME_PIXELS, the caller's */
} PortGsFrame;

/* Starts the renderer on a Vulkan device; 0 when there is none it can use (it says why on stderr). */
int port_gs_backend_open(void);
/* Takes it down (before exit). Nothing may call it after. */
void port_gs_backend_close(void);
/* A GIF packet on PATH1, 2 or 3: whole qwords. */
void port_gs_backend_gif(int path, const void *data, size_t bytes);
/* A vblank: the privileged registers PMODE..BGCOLOR (0xF0 bytes, a register every 16 bytes) and the field (0 even,
   1 odd). With frame, the picture is read back into it; returns 1 when it was. */
int port_gs_backend_vsync(const uint64_t *privileged, int field, PortGsFrame *frame);

#endif
