/* --event VBLANK:ID: a developer's way to a menu the game opens from its map scripts (a save point's is
   MENU_SAVE_CARD, 10: include/game/ui_types.h). At that vblank the port asks for it as a script would
   (Game_TryRequestEvent, which records the request; the menu opens on the game's next update). Game's thread. */
#include <stdio.h>
#include <stdlib.h>

#include "port/platform.h"

#define MAX_EVENTS 64

int Game_TryRequestEvent(int mode); /* src/game/core/game_main.c */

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
    for (int i = 0; i < event_count; i++) {
        if (events[i].vblank == vblank) {
            port_log("event %d at vblank %lld: %s", events[i].id, vblank,
                     Game_TryRequestEvent(events[i].id) ? "requested" : "refused (busy)");
        }
    }
}
