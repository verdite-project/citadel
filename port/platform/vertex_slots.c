/* A vertex buffer of its own for each of the window's last pictures (port/include/port/vertex_slots.h) */
#include "port/vertex_slots.h"

void port_vertex_slots_begin(PortVertexSlots *slots, const PortVertexSlotCalls *calls) {
    const uint64_t picture = slots->pictures++;
    /* every other buffer: a picture flushed in two parts has the next one too. The first is left out: SDL is back at it
       when it had to wait for the GPU in the middle of a picture. */
    const uint32_t buffer = 1 + 2 * (uint32_t)(picture % PORT_VERTEX_SLOTS);

    calls->flush(); /* the clear, without vertices: the picture's command buffer begins, and SDL's count with it */
    for (uint32_t i = 0; i < buffer; i++) {
        calls->unseen(1);
        calls->flush();
    }
    calls->unseen(1); /* (the start of the picture's own) */
    if (picture < PORT_VERTEX_SLOTS) {
        calls->unseen(PORT_VERTEX_SLOT_TRIANGLES);
    }
}
