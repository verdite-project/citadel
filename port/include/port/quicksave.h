/* Quick saves (port/platform/quicksave.c, the game's side in the patched game's src/game/core/quicksave.c), as
   Holyland's: the game's progress in the game's own save format, taken anywhere in play and loaded through the
   game's own load path, so any build of the program reads them (save states, port/include/port/savestate.h, load only
   in the build that made them).

   A quick save is the image Save_StoreGame makes for a save point's save (the "PCSa" to "END_" chunks: the player's
   area, place and heading, HP and MP, stats, items; the maps' flags and the items lying in them; the bestiary; the
   merchant's stock), with a small PC header. Loading puts that image where the title menu's card load puts it and
   restarts the session from it (Game_RequestLoadedGame), as a card load does. The game's own saves on the memory
   card are not touched either way, and neither are the options. As with a card save, the enemies of the area come
   back as the game sets it up afresh.

   Each quick save to a slot is also kept in the quick save history (port/include/port/quick_history.h).

   A quick save also takes an exact save state beside it (port/include/port/savestate.h), and a load uses that when
   the build that made it loads it: everything comes back as it was, the enemies where they
   stood, an event half played. After an update the state no longer loads, and the image is loaded instead.

   A load is taken wherever the game is (movies, menus, events, loading and death screens): docs/QUICK_SAVES.md,
   "Where a load is taken". */
#ifndef PORT_QUICKSAVE_H
#define PORT_QUICKSAVE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PORT_QUICK_SLOTS 10

/* What a quick save says about itself (the file's PC block: port/include/port/quick_info.h packs it), for the
   messages and the check after a load */
typedef struct {
    int64_t time;          /* when it was written, seconds since 1970 */
    int32_t area;          /* the area id the player was in (PlayerSummary.location) */
    float position[3];     /* the player's place in that area, from its origin (PlayerData.pos) */
    float rotation[2];     /* x the look up and down, y the heading, in radians (PlayerData.rot / 4096) */
    int32_t hp, hp_max, mp, mp_max;
    int32_t cunes;         /* the money held */
    uint32_t play_seconds; /* the game's play time */
} PortQuickInfo;

/* Asks for a quick save to `slot`, or a load from it. Safe from the window's events. A save is taken in play; one the
   game has not taken within a second is dropped, with a message saying why. A load is taken anywhere, and never
   dropped: only a slot that is empty or damaged is refused, at once. */
void port_quick_request_save(int slot);
void port_quick_request_load(int slot);
/* A quick load from a file (the history's: port/include/port/quick_history.h); path is copied. The game's thread. */
void port_quick_request_load_file(const char *path);

/* 1 and what `slot` holds, or 0 when it is empty or not a quick save */
int port_quick_info(int slot, PortQuickInfo *info);
/* The same for a quick save file */
int port_quick_file_info(const char *path, PortQuickInfo *info);
/* The last thing a request did, for the log and the overlay */
const char *port_quick_message(void);

/* ---- The port's side ------------------------------------------------------------------------- */

/* Reads --quick-save-at (VBLANK[:SLOT],...) and --quick-load ([VBLANK:]SLOT|FILE,...) (port/platform/main_host.c),
   once the host is set up */
void port_quick_init(const char *save_at, const char *load);
/* (the kernel, at each vblank) moves the command line's requests on, and drops stale ones */
void port_quick_vblank(void);

/* ---- The game's side (its quicksave.c calls these, on the game's thread) --------------------- */
#define PORT_QUICK_NONE 0
#define PORT_QUICK_SAVE 1
#define PORT_QUICK_LOAD 2

/* What is asked for now (PORT_QUICK_) */
int port_quick_wanted(void);
/* The game's save images' size and the headers of their chunks (`count`, each of chunk_bytes, in `image`): a file is
   checked against them before the game is left for it. The game gives them at its first menu frame. */
void port_quick_image_form(const void *image, size_t size, const void *const *chunks, int count, size_t chunk_bytes);
/* 1 when the game is at its start point for the load asked for: it takes it wherever it stands there */
int port_quick_from_start(void);
/* (the movie player) 1 when a load waits for the game with no start point to go back to: the movie is to end */
int port_quick_load_waits(void);
/* The game cannot do it now: why. A key's save is dropped, the command line's waits. A load is never dropped: the game
   goes back to its start point for it, or (without one) it waits until the game can. */
void port_quick_refuse(const char *why);
/* Writes the save image and its info as the requested slot: 1 when written */
int port_quick_write(const uint8_t *image, size_t size, const PortQuickInfo *info);
/* Reads and checks the requested slot into `image`, which must be its size exactly, and its info: 1, or 0 with the
   message set (and the request done) */
int port_quick_read(uint8_t *image, size_t size, PortQuickInfo *info);
/* The game took the loaded image (ok) or refused it (its chunks are not the game's) */
void port_quick_loaded(int ok);
/* (the first frame of play after a load that knows the player's area again) where the game put the player, checked
   against the info */
void port_quick_placed(const PortQuickInfo *now);

#ifdef __cplusplus
}
#endif

#endif
