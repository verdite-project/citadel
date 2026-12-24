/* Developers' hooks, run once a vblank on the game's thread. --event VBLANK:ID: a way to a menu the game opens from
   its map scripts (a save point's is MENU_SAVE_CARD, 10: include/game/ui_types.h); at that vblank the port asks for
   it as a script would (Game_TryRequestEvent, which records the request; the menu opens on the game's next update).
   --trace-player N: the player's position every N vblanks, to tell how far a scripted route gets. --start-area N: a
   new game begins in map file N. --place V:X,Y,Z[,YAW]: the player put there at vblank V (or as soon after as there
   is one), to stand where an F8 recording's state.txt says. --kill V:ID: the creature with record id ID dies at vblank
   V, or as soon after as it is there and no scene holds the game, as from the player's last blow
   (Combat_ApplyDamage's own calls), so its script does what a player's win starts. The developer menu
   (port/ui/dev_menu_tabs.cpp) reads the player and asks for menus through the same calls. */
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/platform.h"

#define MAX_EVENTS 64

int Game_TryRequestEvent(int mode);           /* src/game/core/game_main.c */
int Player_GetPositionIfAny(float xyz[3]); /* src/game/player/player_pos.c (PC) */
short Player_GetHp(void);                  /* src/game/player (include/game/player.h) */
extern uint32_t player_area_id;            /* src/game/map (include/game/map.h) */
extern int start_area_id;                  /* src/game/core/game_main.c: the area a new game begins in */

typedef struct Actor Actor;                /* include/game/actor.h; the rest is src/game/enemy (include/game/enemy.h) */
Actor *ActorList_Next(int *it);
int Actor_IsPlayer(Actor *actor);
int Enemy_IsDead(Actor *actor);
unsigned char Ent_GetTypeByte(unsigned short *actor);
unsigned short Enemy_GetMaxHp(Actor *actor);
unsigned short Enemy_AddHp(Actor *actor, int amount);
unsigned char Enemy_TryStartTurnMotion(Actor *actor);
void Enemy_Kill(Actor *actor, int cause); /* cause 0: the player */
int Game_GetBusy(void);                   /* src/game/core/game_main.c: a scene holds the game */

/* The game's Vec (include/game/types.h): four floats, 16-byte aligned; w carries the yaw for Player_SetPosAndYaw */
typedef struct {
    float x, y, z, w;
} __attribute__((aligned(16))) DevVec;
void Player_SetPosAndYaw(DevVec *pos); /* src/game/player/player.c: position, yaw, the previous ones, no velocity */
void Player_CopyRotation(DevVec *rot); /* src/game/player/player_pos.c */

static struct {
    long long vblank;
    int id;
} events[MAX_EVENTS];
static int event_count;

static long long place_vblank = -1; /* --place's vblank, -1: none (or done) */
static DevVec place_at;

static long long kill_vblank = -1; /* --kill's vblank, -1: none (or done) */
static int kill_id;

/* A finite float at *at, then the separator `then` ('\0': the end): 1 and *at past both; 0 when it is not there */
static int read_float_then(const char **at, char then, float *out) {
    char *end = NULL;

    errno = 0;
    *out = strtof(*at, &end);
    if (end == *at || errno != 0 || !isfinite(*out) || *end != then) {
        return 0;
    }
    *at = then != '\0' ? end + 1 : end;
    return 1;
}

int port_dev_place_init(const char *spec) {
    const char *at = spec;
    char *end = NULL;
    long long vblank;
    DevVec to = {0.0f, 0.0f, 0.0f, 0.0f};

    place_vblank = -1;
    errno = 0;
    vblank = strtoll(at, &end, 10);
    if (end == at || errno != 0 || vblank < 0 || *end != ':') {
        return 0;
    }
    at = end + 1;
    if (!read_float_then(&at, ',', &to.x) || !read_float_then(&at, ',', &to.y)) {
        return 0;
    }
    if (strchr(at, ',') != NULL) {
        if (!read_float_then(&at, ',', &to.z) || !read_float_then(&at, '\0', &to.w)) {
            return 0;
        }
    } else if (!read_float_then(&at, '\0', &to.z)) {
        return 0;
    }
    place_at = to;
    place_vblank = vblank;
    return 1;
}

/* --place due: the player put there once there is one */
static void place_vblank_due(long long vblank) {
    float xyz[3];

    if (place_vblank < 0 || vblank < place_vblank || !Player_GetPositionIfAny(xyz)) {
        return;
    }
    place_vblank = -1;
    Player_SetPosAndYaw(&place_at);
    port_log("player placed at vblank %lld: %.1f %.1f %.1f, yaw %.3f (--place)", vblank, (double)place_at.x,
             (double)place_at.y, (double)place_at.z, (double)place_at.w);
}

int port_dev_kill_init(const char *spec) {
    int used = 0;

    return sscanf(spec, "%lld:%d%n", &kill_vblank, &kill_id, &used) == 2 && spec[used] == '\0' && kill_vblank >= 0 &&
           kill_id > 0 && kill_id <= 0xFF;
}

/* --kill due: the creature killed once it is there and the game is free */
static void kill_vblank_due(long long vblank) {
    float xyz[3];
    Actor *actor;
    int it = 0;

    if (kill_vblank < 0 || vblank < kill_vblank || !Player_GetPositionIfAny(xyz) || Game_GetBusy()) {
        return;
    }
    while ((actor = ActorList_Next(&it)) != NULL) {
        if (!Actor_IsPlayer(actor) && !Enemy_IsDead(actor) && Ent_GetTypeByte((unsigned short *)actor) == kill_id) {
            kill_vblank = -1;
            Enemy_AddHp(actor, -Enemy_GetMaxHp(actor) - 1);
            Enemy_TryStartTurnMotion(actor);
            Enemy_Kill(actor, 0);
            port_log("creature %d killed at vblank %lld (--kill)", kill_id, vblank);
            return;
        }
    }
}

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

    place_vblank_due(vblank);
    kill_vblank_due(vblank);
    if (port_options.trace_player_every > 0 && vblank % port_options.trace_player_every == 0 &&
        Player_GetPositionIfAny(xyz)) {
        port_log("player at vblank %lld: %.0f %.0f %.0f, area %u, HP %d", vblank, xyz[0], xyz[1], xyz[2],
                 player_area_id, (int)Player_GetHp());
    }
    for (int i = 0; i < event_count; i++) {
        if (events[i].vblank == vblank) {
            port_log("event %d at vblank %lld: %s", events[i].id, vblank,
                     Game_TryRequestEvent(events[i].id) ? "requested" : "refused (busy)");
        }
    }
}

PortPlayerView port_dev_player_view(void) {
    PortPlayerView view = {0, {0.0f, 0.0f, 0.0f}, 0.0f, 0, 0};

    if (!Player_GetPositionIfAny(view.xyz)) {
        return view;
    }
    DevVec rot;

    Player_CopyRotation(&rot);
    view.yaw = rot.y;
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
