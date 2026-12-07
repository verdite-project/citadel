/* Developers' hooks, run once a vblank on the game's thread. --event VBLANK:ID: a way to a menu the game opens from
   its map scripts (a save point's is MENU_SAVE_CARD, 10: include/game/ui_types.h); at that vblank the port asks for
   it as a script would (Game_TryRequestEvent, which records the request; the menu opens on the game's next update).
   --trace-player N: the player's position every N vblanks, to tell how far a scripted route gets. */
#include <stdio.h>
#include <stdlib.h>

#include "port/platform.h"

#define MAX_EVENTS 64

int Game_TryRequestEvent(int mode);           /* src/game/core/game_main.c */
int Player_GetPositionIfAny(float xyz[3]); /* src/game/player/player_pos.c (PC) */

static struct {
    long long vblank;
    int id;
} events[MAX_EVENTS];
static int event_count;

int port_dev_event_add(const char *spec) {
    long long vblank;
    int id, used = 0;

    if (event_count >= MAX_EVENTS || sscanf(spec, "%lld:%d%n", &vblank, &id, &used) != 2 || spec[used] != '\0' ||
        vblank < 0 || id < 0 || id > 0xFF) {
        return 0;
    }
    events[event_count].vblank = vblank;
    events[event_count].id = id;
    event_count++;
    return 1;
}

void port_dev_events_vblank(long long vblank) {
    float xyz[3];

    if (port_options.trace_player_every > 0 && vblank % port_options.trace_player_every == 0 &&
        Player_GetPositionIfAny(xyz)) {
        port_log("player at vblank %lld: %.0f %.0f %.0f", vblank, xyz[0], xyz[1], xyz[2]);
    }
    for (int i = 0; i < event_count; i++) {
        if (events[i].vblank == vblank) {
            port_log("event %d at vblank %lld: %s", events[i].id, vblank,
                     Game_TryRequestEvent(events[i].id) ? "requested" : "refused (busy)");
        }
    }
}
