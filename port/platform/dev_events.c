/* Developers' hooks, run once a vblank on the game's thread. --event VBLANK:ID: a way to a menu the game opens from
   its map scripts (a save point's is MENU_SAVE_CARD, 10: include/game/ui_types.h); at that vblank the port asks for
   it as a script would (Game_TryRequestEvent, which records the request; the menu opens on the game's next update).
   --trace-player N: the player's position every N vblanks, to tell how far a scripted route gets. --start-area N: a
   new game begins in map file N. The developer menu
   (port/ui/dev_menu_tabs.cpp) reads the player and asks for menus through the same calls. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "port/platform.h"

#define MAX_EVENTS 64

int Game_TryRequestEvent(int mode);           /* src/game/core/game_main.c */
int Player_GetPositionIfAny(float xyz[3]); /* src/game/player/player_pos.c (PC) */
short Player_GetHp(void);                  /* src/game/player (include/game/player.h) */
extern uint32_t player_area_id;            /* src/game/map (include/game/map.h) */
extern int start_area_id;                  /* src/game/core/game_main.c: the area a new game begins in */

static struct {
    long long vblank;
    int id;
} events[MAX_EVENTS];
static int event_count;

void port_dev_set_start_area(int area_id) {
    start_area_id = area_id;
    port_log("a new game begins in map file %d (--start-area)", area_id);
}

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

PortPlayerView port_dev_player_view(void) {
    PortPlayerView view = {0, {0.0f, 0.0f, 0.0f}, 0, 0};

    if (!Player_GetPositionIfAny(view.xyz)) {
        return view;
    }
    view.present = 1;
    view.hp = Player_GetHp();
    view.area_id = player_area_id;
    return view;
}

int port_dev_event_request(int id) {
    int taken = Game_TryRequestEvent(id);

    port_log("event %d from the developer menu: %s", id, taken ? "requested" : "refused (busy)");
    return taken;
}
