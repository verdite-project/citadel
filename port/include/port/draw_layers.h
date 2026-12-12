/* The game's draw layers, as its frame's DMA chain goes through them (port/platform/draw_layers.c).

   The game sorts what it draws into layers (gs_packet.c): a table of entries in the VU1 packet buffer, 0x220 a layer,
   each the head of a chain of packets, the table walked in order by the one DMA chain Gfx_SendPacket starts each
   frame. Layers 0 to 4 are the world (the map, the creatures, the effects); layer 5 and on are drawn over it in the
   view's own space: the player's first-person arms and held item (Player_DrawArms, ItemObj_Draw's first_person),
   their effects, the HUD and the menus. A VU1 batch drawn there moves with the view, not with the world: instant
   mouse look (port/include/port/mouse_lead.h) turns the world's batches to the hand and leaves these where the game
   put them on the screen (PortGsMesh::view_fixed), as a turn of the real view would. Turned with the world, the arms
   and the sword swung away from the hand at each turn and came back as the game caught up.

   One thread: the game's (the DMA controller runs on it). */
#ifndef PORT_DRAW_LAYERS_H
#define PORT_DRAW_LAYERS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Gfx_SendPacket: the frame's chain starts at its layer table, at this EE address */
void port_draw_layers_sent(uint32_t table_address);
/* The DMA controller: channel 1 begins a chain (whatever it is in, it is no layer of the frame's until it reads one
   of the table's entries) */
void port_draw_layers_chain_begins(void);
/* ... and reads the tag at this EE address: one of the table's entries puts the chain in that entry's layer */
void port_draw_layers_tag(uint32_t tag_address);
/* 1 while the chain is in a layer drawn in the view's space (5 and on), 0 in the world's or in no frame's layer */
int port_draw_layers_view_fixed(void);

#ifdef __cplusplus
}
#endif

#endif
