/* The game's draw layers, as its frame's DMA chain goes through them (port/platform/draw_layers.c).

   The game sorts what it draws into layers (gs_packet.c): a table of entries in the VU1 packet buffer, 0x220 a layer,
   each the head of a chain of packets, the table walked in order by the one DMA chain Gfx_SendPacket starts each
   frame. Layer 5's front entries (GsPkt_SetLayer's, slots -2 to 0) are drawn over the rest in the view's own space:
   the player's first-person arms and held item (Player_DrawArms, ItemObj_Draw's first_person), their effects
   (Sfx_DrawAll's front_layer), the HUD and the menus. Everything else is the world's: layers 0 to 4 (the map, the
   creatures, the effects) and the rest of layer 5 (the map's see-through pass, translucent base 3 plus a material's
   layer 2: the water; the effects sorted by depth). Until 2026-12-12 all of layer 5 was taken for the view's, and
   the water was never turned: it slid with the camera. The menus' slot -2 is also SetLayerB's nearest two depths
   (slots 510 and 511): a translucent thing sorted there, within 62 units of the eye, is taken for the view's.
   A VU1 batch drawn in the front moves with the view, not with the world: instant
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
/* 1 while the chain is in layer 5's front entries (the view's space), 0 in the world's or in no frame's layer */
int port_draw_layers_view_fixed(void);
uint32_t port_draw_layers_current(void);

#ifdef __cplusplus
}
#endif

#endif
