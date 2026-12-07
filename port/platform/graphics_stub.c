/* TEMPORARY: where VIF1, VU1 and the GS will be (Holyland's port/platform/vif1.c, vu1.c, gs.c and its
   renderers). Until then the graphics packets are taken and dropped, so the game can boot headless. */
#include "port/host.h"
#include "port/platform.h"

void port_vif1_reset(void) {
}

void port_vu1_reset(void) {
}

void port_vif1_feed(const uint32_t *words, size_t count) {
    (void)words;
    (void)count;
    PORT_TODO("VIF1 (the graphics are dropped)");
}

void port_gs_gif(int path, const void *data, size_t bytes) {
    (void)path;
    (void)data;
    (void)bytes;
    PORT_TODO("the GS (the graphics are dropped)");
}

void port_gs_vblank(void) {
}
