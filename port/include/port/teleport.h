/* Teleport (port/platform/teleport.c), as Holyland's (its port/include/port/teleport.h): a debugging aid that puts
   the player in any map, keeping the game's progress. It is a quick load of a save image made from the game as it is
   now, with the map changed (port/include/port/quicksave.h): the game restarts the session on that map, as loading a
   save does, and puts the player at the map's own start (Player_LoadStartPos, where --start-area's new game and a
   New Game+ load put the player).

   Asked for by --teleport [VBLANK:]MAP, and from the Shift+F1 developer menu's Game tab. Taken in play with the
   player in control (the game's side: the patched game's src/game/core/quicksave.c). The game's thread. */
#ifndef PORT_TELEPORT_H
#define PORT_TELEPORT_H

#ifdef __cplusplus
extern "C" {
#endif

/* The maps on the disc a session can start in (found by trying 0 to 159: tools/sta_runs.py's AREAS), in order: how
   many, and the n'th one's number (-1 past the end) */
int port_teleport_map_count(void);
int port_teleport_map(int n);
/* 1 when `map` is one of them */
int port_teleport_is_map(int map);

/* Asks for the player to be put at the map's start: 1, or 0 when it is not a map (nothing asked) */
int port_teleport_request(int map);

/* Reads --teleport [VBLANK:]MAP (port/platform/main_host.c): 1, or 0 when it is not that form or not a map */
int port_teleport_init(const char *spec);
/* (the kernel, at each vblank) asks for the command line's teleport when its vblank comes */
void port_teleport_vblank(void);

/* ---- The game's side ----------------------------------------------------------------------------------------- */
/* The map asked for, taken (asked once), or -1 when none is */
int port_teleport_take(void);
/* The game has the player in `map` at (x, y, z) in its frame after a teleport (logged) */
void port_teleport_arrived(int map, const float position[3]);

#ifdef __cplusplus
}
#endif

#endif
