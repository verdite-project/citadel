/* The game's world moved as a whole (port/include/port/world_move.h). */
#include "port/world_move.h"

static PortWorldMove now, sent; /* the game's, and the last frame sent's */

void port_world_moved(float x, float y, float z) {
    now.by[0] += x;
    now.by[1] += y;
    now.by[2] += z;
}

void port_world_frame_sent(void) { sent = now; }

PortWorldMove port_world_move(void) { return sent; }
