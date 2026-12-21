/* Pending native records at a vblank. Only the game owns these references.
   EE data and globals have fixed addresses in a same-build state. Host
   texture allocations and converted vertex buffers never do. */
#ifndef PORT_DRAW_STATE_H
#define PORT_DRAW_STATE_H

#include "port/model_texture.h"
#include "port/savestate.h"

typedef struct PendingDrawState PendingDrawState;
struct PendingDrawState {
    PortStateIo *io;
    const PortModelTexture *(*file_slot)(uint32_t);
    /* The image table is shared across mesh, particle and UI records.
       It exists only during this state transfer. */
    const PortModelTexture **images;
    uint32_t count, capacity;
    int missing;
    int (*image)(PendingDrawState *, const PortModelTexture **);
};

int port_pending_image(PendingDrawState *s, const PortModelTexture **ref);
int port_draw_pending(PendingDrawState *s);
int port_ui_pending(PendingDrawState *s);
void port_draw_layers_state(PortStateIo *io);
struct PortModelBatchVertices *port_draw_restore_blocks(size_t *count);
const PortModelTexture *port_game_texture_slot(uint32_t slot);

#endif
