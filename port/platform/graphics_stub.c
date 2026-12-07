/* TEMPORARY: where the GS will be (Holyland's port/platform/gs.c and its renderers). Until then the
   GIF packets VIF1 and VU1 make are taken and dropped, so the game can boot headless. */
#include "port/host.h"
#include "port/platform.h"

void port_gs_gif(int path, const void *data, size_t bytes) {
    (void)path;
    (void)data;
    (void)bytes;
    PORT_TODO("the GS (the graphics are dropped)");
}

void port_gs_vblank(void) {
}
