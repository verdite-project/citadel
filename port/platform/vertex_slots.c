/* A vertex buffer of its own for each of the window's last pictures (port/include/port/vertex_slots.h) */
#include "port/vertex_slots.h"

#define FIRST_THAT_WAITS 3004014

PortFlushKind port_vertex_slots_flush_kind(int sdl_version) {
    return sdl_version >= FIRST_THAT_WAITS ? PORT_FLUSH_WAITS : PORT_FLUSH_HANDS_OVER;
}

void port_vertex_slots_begin(PortVertexSlots *slots, const PortVertexSlotCalls *calls) {
    const uint64_t picture = slots->pictures++;
    /* every third buffer: a picture flushed in up to three parts (the full map drawn into a texture of its own between:
       port/ui/overlay.cpp) has the next two too. The first is left out: SDL is back at it when it had to wait for the
       GPU in the middle of a picture. */
    const uint32_t buffer = 1 + 3 * (uint32_t)(picture % PORT_VERTEX_SLOTS);

    if (slots->flush == PORT_FLUSH_WAITS) {
        calls->flush();
        if (picture == 0) {
            calls->unseen(PORT_VERTEX_SLOT_TRIANGLES);
        }
        return;
    }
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
