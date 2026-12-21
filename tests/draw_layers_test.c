/* The game's draw layers as its frame's DMA chain goes through them (port/platform/draw_layers.c) */
#include <stdio.h>

#include "port/draw_layers.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

/* The EE address of the table's entry for layer, slot as GsPkt_SetLayer has it (0x210 + slot + layer * 0x220) */
static uint32_t entry(uint32_t table, int layer, int slot) {
    return table + (uint32_t)(0x210 + slot + layer * 0x220) * 32u;
}

int main(void) {
    const uint32_t table = 0x01019820u;

    CHECK(!port_draw_layers_view_fixed()); /* (no frame sent yet) */
    port_draw_layers_tag(entry(table, 5, 0));
    CHECK(!port_draw_layers_view_fixed());

    port_draw_layers_sent(table);
    port_draw_layers_chain_begins();
    port_draw_layers_tag(table); /* the first entry: the world's */
    CHECK(!port_draw_layers_view_fixed());
    port_draw_layers_tag(entry(table, 4, 0)); /* the effects */
    port_draw_layers_tag(0x01100000u);        /* a packet's tag: still layer 4 */
    CHECK(port_draw_layers_current() == 4);
    CHECK(!port_draw_layers_view_fixed());
    port_draw_layers_tag(entry(table, 5, 0)); /* the arms and the held item */
    CHECK(port_draw_layers_view_fixed());
    port_draw_layers_tag(0x01100040u); /* their packets */
    CHECK(port_draw_layers_current() == 5);
    CHECK(port_draw_layers_view_fixed());
    port_draw_layers_tag(entry(table, 5, -2)); /* the menus */
    CHECK(port_draw_layers_view_fixed());
    port_draw_layers_tag(table + 3264u * 32u); /* (past the table: the chain's END) */
    CHECK(port_draw_layers_view_fixed());
    /* the rest of layer 5 is the world's: the map's see-through pass (the water, SetLayerTop(5)) and the effects sorted
       by depth (SetLayerB(5, slot): 0x10 + slot) */
    port_draw_layers_tag(table + (uint32_t)(0x0F + 5 * 0x220) * 32u);
    CHECK(!port_draw_layers_view_fixed());
    port_draw_layers_tag(table + (uint32_t)(0x10 + 300 + 5 * 0x220) * 32u);
    CHECK(!port_draw_layers_view_fixed());
    port_draw_layers_tag(entry(table, 5, 0));
    CHECK(port_draw_layers_view_fixed());

    /* another chain on channel 1 (an upload): no layer of the frame's */
    port_draw_layers_chain_begins();
    port_draw_layers_tag(0x01200000u);
    CHECK(port_draw_layers_current() == 0);
    CHECK(!port_draw_layers_view_fixed());
    /* the next frame's chain, from the other table */
    port_draw_layers_sent(0x01033040u);
    CHECK(!port_draw_layers_view_fixed());
    port_draw_layers_tag(entry(table, 5, 0)); /* (the old table's: not this frame's) */
    CHECK(!port_draw_layers_view_fixed());

    if (failures != 0) {
        printf("draw_layers: %d failed\n", failures);
        return 1;
    }
    printf("draw_layers: all passed\n");
    return 0;
}
