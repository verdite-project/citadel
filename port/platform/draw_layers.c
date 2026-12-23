/* The game's draw layers as its frame's DMA chain goes through them (port/include/port/draw_layers.h). */
#include "port/draw_layers.h"
#include "draw_state.h"

/* gs_packet.c's layer table: GsLayer entries of two qwords, 0x220 a layer (GsPkt_SetLayer: 0x210 + slot + layer *
   0x220; GsPkt_SetLayerRange and SetLayerTop within the same span), 3264 of them (Gfx_InitLayerChain) */
#define ENTRY_BYTES 32u
#define ENTRIES_A_LAYER 0x220u
#define ENTRIES 3264u
#define VIEW_LAYER 5u
/* Each layer's entries: 0x00-0x0E GsPkt_SetLayerRange's, 0x0F SetLayerTop's, 0x10-0x20F SetLayerB's (sorted by
   depth, the nearest last), 0x210 on SetLayer's (0x210 + slot, slot -2 to 0: drawn over the rest) */
#define FRONT_ENTRY 0x20Eu

static uint32_t table;  /* the frame's table's EE address; 0: none sent yet */
static uint32_t layer;
static int view_fixed;  /* the chain is in layer 5's front entries */

void port_draw_layers_sent(uint32_t table_address) {
    table = table_address;
    view_fixed = 0;
    layer = 0;
}

void port_draw_layers_chain_begins(void) {
    view_fixed = 0;
    layer = 0;
}

void port_draw_layers_tag(uint32_t tag_address) {
    if (table == 0 || tag_address < table || tag_address - table >= ENTRIES * ENTRY_BYTES) {
        return; /* (a packet's tag: the chain stays in the layer of the entry it came from) */
    }
    {
        uint32_t index = (tag_address - table) / ENTRY_BYTES;

        layer = index / ENTRIES_A_LAYER;
        view_fixed = layer >= VIEW_LAYER && index % ENTRIES_A_LAYER >= FRONT_ENTRY;
    }
}

uint32_t port_draw_layers_current(void) {
    return layer;
}

int port_draw_layers_view_fixed(void) {
    return view_fixed;
}

void port_draw_layers_state(PortStateIo *io) {
    PORT_STATE(io, table);
    PORT_STATE(io, layer);
    PORT_STATE(io, view_fixed);
}
