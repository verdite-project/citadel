/* The window's vertices kept apart from those of the pictures the GPU has not drawn yet.

   SDL's Vulkan renderer (3.2, 3.4 and its main branch as of 2026-12-23: SDL_render_vulkan.c, VULKAN_UpdateVertexBuffer
   and VULKAN_ResetCommandList) has one list of vertex buffers for all its command buffers and starts again at the
   first with each picture. A picture handed over while the one before still waits for the GPU or for the screen writes
   over the vertices that one is about to draw with. Mostly they are the same, but when anything drawn has more or fewer
   triangles than before (the automap made again), all that is drawn after it finds its vertices moved along:
   the overlays' text lost letters for a picture.

   SDL has no call to choose the buffer, but each flush that draws something moves on to the next. So a picture is
   begun with a few flushes of one triangle nobody sees, as many as bring it to a buffer that none of the last
   PORT_VERTEX_SLOTS - 1 pictures used. Those flushes write over the start of buffers that may still be waited for: there,
   every picture has the same unseen triangle.

   port/platform/vertex_slots.c; the window's calls to SDL given as functions (tests/vertex_slots_test.c has a model of
   SDL's buffers). The game's thread only. */
#ifndef PORT_VERTEX_SLOTS_H
#define PORT_VERTEX_SLOTS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* More pictures than SDL has under way at once (one for each of the swapchain's images: the driver's least and 2) */
#define PORT_VERTEX_SLOTS 6
/* Room made in each buffer as it is first used: SDL makes a larger buffer only once the GPU is idle, which holds the
   picture up, and would for each buffer whenever the map grew */
#define PORT_VERTEX_SLOT_TRIANGLES 40000

typedef struct {
    void (*flush)(void);                /* what was queued so far handed to the GPU's list (SDL_FlushRenderer) */
    void (*unseen)(uint32_t triangles); /* that many triangles without any area queued, always the same */
} PortVertexSlotCalls;

typedef struct {
    uint64_t pictures; /* begun so far */
} PortVertexSlots;

/* After the picture's clear was queued, before anything else is */
void port_vertex_slots_begin(PortVertexSlots *slots, const PortVertexSlotCalls *calls);

#ifdef __cplusplus
}
#endif

#endif
