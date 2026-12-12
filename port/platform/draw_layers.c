/* The game's draw layers as its frame's DMA chain goes through them (port/include/port/draw_layers.h). */
#include "port/draw_layers.h"

/* gs_packet.c's layer table: GsLayer entries of two qwords, 0x220 a layer (GsPkt_SetLayer: 0x210 + slot + layer *
   0x220; GsPkt_SetLayerRange and SetLayerTop within the same span), 3264 of them (Gfx_InitLayerChain) */
#define ENTRY_BYTES 32u
#define ENTRIES_A_LAYER 0x220u
#define ENTRIES 3264u
#define FIRST_VIEW_LAYER 5u

static uint32_t table;  /* the frame's table's EE address; 0: none sent yet */
static int view_fixed;  /* the chain is in a view layer */

void port_draw_layers_sent(uint32_t table_address) {
    table = table_address;
    view_fixed = 0;
}

void port_draw_layers_chain_begins(void) {
    view_fixed = 0;
}

void port_draw_layers_tag(uint32_t tag_address) {
    if (table == 0 || tag_address < table || tag_address - table >= ENTRIES * ENTRY_BYTES) {
        return; /* (a packet's tag: the chain stays in the layer of the entry it came from) */
    }
    view_fixed = (tag_address - table) / ENTRY_BYTES / ENTRIES_A_LAYER >= FIRST_VIEW_LAYER;
}

int port_draw_layers_view_fixed(void) {
    return view_fixed;
}
