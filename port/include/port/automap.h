/* The automap (docs/AUTOMAP.md), as Holyland's (its port/include/port/automap.h): a floor plan of the area the player
   is in, made from the area's own collision meshes, that fills in as the player explores (the fog of war), drawn over
   the game by the overlay as a full map (M) and as a corner minimap. Off by default.

   Three parts:
   - work/src/game/ui/automap.c, the game's side: reads the player's area's collision meshes (its floors and walls)
     once, as the player comes into it, and the player once a game frame (Automap_Poll, from Hud_DrawMain), and
     hands them to the plan;
   - port/platform/automap.c: the settings and the switch; the plan, built from the triangles (each area's kept
     while the game runs, with what of it was seen); whether the full map is open;
   - port/ui/automap_view.cpp: the drawing (an RmlUi element that makes its own rectangles).
   Everything runs on the game's thread (the overlay draws at the vblank), so nothing is locked. (A thread of its own
   only reads files off the disc: port/platform/automap_disc.c.)

   STA streams its areas into one world, shifted as the player goes (recenter_offset); the plan and the player here
   are in the area's own frame (the world less MapObjArea.offset), which does not move. */
#ifndef PORT_AUTOMAP_H
#define PORT_AUTOMAP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Settings (settings.json, the player menu's Interface tab) ------------------------------------------------- */
typedef struct {
    int enabled;        /* off by default */
    int minimap;        /* the corner minimap while playing */
    int minimap_corner; /* 0 top right, 1 bottom right, 2 top left, 3 bottom left */
    int minimap_size;   /* its side, percent of the picture's height (10 to 45) */
    int minimap_zoom;   /* world units from its centre to its edge, in hundreds (20 to 120) */
    int opacity;        /* the minimap's opacity, percent (20 to 100) */
    int minimap_name;   /* the area's name in the minimap */
    /* what the map gives away, each off by default */
    int cheat_items;      /* items lying in the area, remains to search, things that hold an item */
    int cheat_mechanisms; /* what is worked by hand, by coming near or by a blow: doors, levers, switches */
    int cheat_reveal;     /* every area of the game as if seen, been there or not (what was seen is kept as it is) */
    int cheat_enemies;    /* the living enemies, where they are now, and where more may come */
} PortAutomapSettings;
extern PortAutomapSettings port_automap;

/* the settings' defaults (enabled off) */
PortAutomapSettings port_automap_defaults(void);
/* turned on or off (the menu, the command line): off closes the full map */
void port_automap_set_on(int on);

/* ---- The full map ------------------------------------------------------------------------------------------------ */
int port_automap_full_open(void);
/* opens only with the automap on and a plan built */
void port_automap_set_full_open(int open);
void port_automap_toggle_full(void); /* M (ACTION_AUTOMAP) */
/* (--debug-at automap) shown or hidden as M does, but the game runs on under it, for scripted pictures */
void port_automap_toggle_full_for_tools(void);
/* the game is held while the full map is open (not when opened for tools) */
int port_automap_holds_game(void);

/* ---- The plan (port/platform/automap.c) -------------------------------------------------------------------------- */
#define PORT_AUTOMAP_CELL 100.0f  /* world units a cell of the floor plan */
#define PORT_AUTOMAP_LAYERS 4     /* floors one above the other in a cell, at most */
#define PORT_AUTOMAP_NO_Y 0x7FFF
#define PORT_AUTOMAP_MAX_CELLS 640 /* cells a side, at most: an area wider is cut to its middle */
#define PORT_AUTOMAP_SAME_FLOOR 150 /* floors in a cell closer than this in height are one */

/* what a layer is */
enum {
    PORT_AUTOMAP_NONE,
    PORT_AUTOMAP_FLOOR,
};
#define PORT_AUTOMAP_WALL 1   /* layer flag: a wall rises from this floor here */
#define PORT_AUTOMAP_WALKED 2 /* layer flag: the player has stood here */

typedef struct {
    int16_t y;    /* the floor's height (y grows downward); PORT_AUTOMAP_NO_Y: no layer */
    uint8_t kind; /* PORT_AUTOMAP_FLOOR ... */
    uint8_t flags;
} PortAutomapLayer;

typedef struct {
    int map;                        /* the area's number (MapObjArea.id), -1: none */
    float x0, z0;                   /* the corner of cell (0, 0): cell (i, j) covers x0 + i * CELL ... */
    int width, height;              /* cells */
    const PortAutomapLayer *layers; /* width * height * PORT_AUTOMAP_LAYERS, the layers of each cell from the highest
                                       (the least y) */
    const uint8_t *seen;            /* width * height: a bit per layer seen */
    unsigned version;               /* changes whenever any of it does */
} PortAutomapPlan;

/* NULL until a plan is built (off, or not in play yet) */
const PortAutomapPlan *port_automap_plan(void);

/* The build, by the game's side, as the player comes into an area not built yet: begin with the area and its floors'
   extent (x, z in its frame), each floor and wall triangle (x, y, z corners), then end, which makes it the shown plan.
   An area built before is shown again by port_automap_show, with what of it was seen. */
void port_automap_build_begin(int map, float x_min, float z_min, float x_max, float z_max);
void port_automap_build_floor(const float corners[3][3], int type);
void port_automap_build_wall(const float corners[3][3], int type);
/* a wall that breaks and stands whole: drawn and seen as any other, and nothing past it given away (the floor goes on
   behind it, which no other wall's does) */
void port_automap_build_breakable(const float corners[3][3]);
void port_automap_build_link(int to, const float at[3]);
void port_automap_build_end(void);
/* ... ended without being shown: an area read back from its shape file (port_automap_shape_read) or off the disc */
void port_automap_build_end_aside(void);
/* Which of the area's parts it was built with, the game's side's number for them, never 0 (before the end). An area's
   as last built: 0 when it is not, or from its file; with `live`, also when it was not built from the area loaded */
void port_automap_build_parts(uint32_t parts);
uint32_t port_automap_parts_of(int map, int live);
/* 1: `map` was built and is now the shown plan; 0: not built yet */
int port_automap_show(int map);
/* An area's shape: the triangles its plan was built from, as they are (the view draws its floors and outlines from
   them, port/ui/automap_chart.cpp; the plan's cells hold the fog), and where the areas it leads to lie. */
typedef struct {
    float p[3][3]; /* corners: x, y, z in the area's frame */
    uint8_t floor; /* 1 a floor, 0 a wall */
    uint8_t type;  /* its surface (CollMeshVertex.type: the sounds of steps on it) */
    uint8_t breakable; /* 1 a wall that breaks (port_automap_build_breakable) */
} PortAutomapTriangle;
typedef struct {
    int to;        /* an area this one leads to */
    float x, y, z; /* its frame's origin in this one's (the game's own table, MapSys.links) */
} PortAutomapLink;
#define PORT_AUTOMAP_LINKS 16
typedef struct {
    int map;
    const PortAutomapTriangle *triangles;
    int triangle_count;
    const PortAutomapLink *links;
    int link_count;
    unsigned version; /* another each time it is built */
} PortAutomapShape;
/* the shape of area `map`, or NULL when it was never built (nor read back) */
const PortAutomapShape *port_automap_shape(int map);
/* its plan (its fog), NULL likewise */
const PortAutomapPlan *port_automap_plan_of(int map);
/* the shape as bytes for its file (the caller's to free; 0 when there is none), and read back: 1, the area then built
   but not shown; 0 when they are not a shape's or are damaged */
size_t port_automap_shape_write(int map, uint8_t **out);
int port_automap_shape_read(const uint8_t *data, size_t size);
/* every plan forgotten (a new game, the title) */
void port_automap_forget(void);

/* ---- Markers (from the game's side, a few times a second) -----------------------------------------------------------
   What an area holds, as Holyland's markers, in STA's kinds: the player's as it is now, the others as they would be
   found (read off the disc and from the save: below). Shown on the map where their cell was seen.
   The ways out are apart (below): STA's area links (MapPart.area_link) are wide stretches of floor that stream the
   next area in, not doorways (docs/AUTOMAP.md). */
enum {
    PORT_AUTOMAP_MARK_ITEM,      /* an item placed in the area, still lying there */
    PORT_AUTOMAP_MARK_REMAINS,   /* a corpse that can be searched (MAP_OBJ_CORPSE) */
    PORT_AUTOMAP_MARK_CONTAINER, /* something that breaks open with an item in it (MAP_OBJ_BREAKABLE, MAP_OBJ_CONTAINER) */
    PORT_AUTOMAP_MARK_MECHANISM, /* something worked by hand or with an item that moves something: a lever, a lift */
    PORT_AUTOMAP_MARK_DOOR,      /* a door the player opens: only one that is sure to be */
    PORT_AUTOMAP_MARK_MESSAGE,   /* something there to be read, and that does nothing else */
    PORT_AUTOMAP_MARK_KINDS
};
#define PORT_AUTOMAP_MARK_DONE 1   /* searched, broken open */
#define PORT_AUTOMAP_MARK_OPEN 2   /* a door that stands open now */
#define PORT_AUTOMAP_MARK_LOCKED 4 /* a door that wants an item and has not had it */
#define PORT_AUTOMAP_MARKERS 512 /* kept at most, an area */

typedef struct {
    int kind;
    int flags;
    int item;      /* the item lying there or inside (ItemDefinition's id), 0 none or not known */
    float x, y, z; /* where, in the area's frame */
} PortAutomapMarker;

/* Whether what the player opens by hand is a door by its size as it stands closed: flat, and big enough to go through
   where it stood. (Its script must be a door's too: src/game/ui/automap.c) */
int port_automap_fills_passage(float wide, float deep, float high);

/* What a map script's command (its place in map_cmd_table) with that first argument is to something that is there to be
   read: 1 when it shows it, 0 when it only goes with that, -1 when it does something else, and so the thing is more */
int port_automap_to_read(int command, int argument);

/* the markers of area `map` now, once built (count at most PORT_AUTOMAP_MARKERS: the rest left out) */
void port_automap_set_markers(int map, const PortAutomapMarker *list, int count);
/* its markers: their count */
int port_automap_markers_of(int map, const PortAutomapMarker **list);

/* ---- Where enemies may still come -----------------------------------------------------------------------------------
   The spots an area's enemies come from, kept with its shape (and in its shape file); how many each has left, and
   whether its enemy is out now, from the game's side a few times a second, for every area known */
#define PORT_AUTOMAP_SPAWNS 64 /* kept at most, an area */
typedef struct {
    int id;        /* its counter's number in the save (MapSpawn.id % 100) */
    int most;      /* how many it ever brings */
    int left;      /* how many of those are not killed yet (0 until told) */
    int out;       /* 1: one is there now */
    float x, y, z; /* in the area's frame */
    int creature;  /* always the same one: its number in the game's book of creatures, -1 not known */
} PortAutomapSpawn;
/* the spots of area `map`, once built (their left and out are not taken) */
void port_automap_set_spawns(int map, const PortAutomapSpawn *list, int count);
int port_automap_spawns_of(int map, const PortAutomapSpawn **list);
void port_automap_spawn_now(int map, int i, int left, int out);

/* What of the objects about the player stands in the way of its eye in area `map` now, besides the area's own walls: the
   solid ones' walls (a closed door's leaves), as triangles in the area's frame */
typedef struct {
    float p[3][3];
} PortAutomapBlock;
#define PORT_AUTOMAP_BLOCKS 1024
void port_automap_set_blocks(int map, const PortAutomapBlock *list, int count);

/* ---- Places used ---------------------------------------------------------------------------------------------------
   Where the player saved, traded, healed or repaired: the map script's request for that menu (MapCmd_RequestEvent) puts
   it where the player stands. Only ever a place the player has used. Kept with the fog. */
enum {
    PORT_AUTOMAP_PLACE_SAVE,
    PORT_AUTOMAP_PLACE_MERCHANT,
    PORT_AUTOMAP_PLACE_HEAL,
    PORT_AUTOMAP_PLACE_REPAIR,
    PORT_AUTOMAP_PLACE_KINDS
};
#define PORT_AUTOMAP_PLACES 16         /* kept at most, an area */
#define PORT_AUTOMAP_PLACE_NEAR 700.0f /* one of the same kind this near is the same */
typedef struct {
    int kind;
    float x, y, z;
} PortAutomapPlace;
void port_automap_place_used(int kind);
/* area `map`'s: their count */
int port_automap_places_of(int map, const PortAutomapPlace **list);
/* The places there are, used or not: the objects whose script asks for one of those menus, from the game's side as it
   has the area read. For the cheats only, and never kept in a file. */
void port_automap_set_found(int map, const PortAutomapPlace *list, int count);
/* those of them that no place used is (PORT_AUTOMAP_PLACE_NEAR): their count, into list (PORT_AUTOMAP_PLACES of them) */
int port_automap_found_of(int map, PortAutomapPlace *list);

/* Everything known of each area, a line each, to stderr (--debug-at map-dump): an area's lines are the same whether it
   was read off the disc or from the game (docs/AUTOMAP.md) */
void port_automap_dump(void);

/* ---- Areas read from the disc --------------------------------------------------------------------------------------
   The cheats show areas the game has not loaded: src/game/ui/automap_disc.c has their files read off the player's own
   disc and unpacked here, one at a time on a thread (port/platform/automap_disc.c), and takes the same from them as
   from an area loaded. In memory only: nothing of it goes to a file. */
/* area `map`'s file asked for: 0 while another is under way */
int port_automap_disc_ask(int map);
int port_automap_disc_busy(void);
/* 1 once it is read: the file's bytes (aligned as the game's; freed with port_automap_disc_free), NULL when there is none */
int port_automap_disc_take(int *map, uint8_t **file, size_t *size);
void port_automap_disc_free(uint8_t *file);
/* Whether an area of another named place (another tenth) that was seen leads to `map`: its shape is wanted, never shown,
   to tell where the floor goes on into it (the full map's "???") */
int port_automap_area_beside(int map);
/* The game's side's own memory for it, outside what a save state keeps: block `which`, zeroed at first, always the same */
#define PORT_AUTOMAP_DISC_KEPT 2
void *port_automap_disc_kept(int which, size_t size);
/* how often a save was loaded or a game begun: another number, and nothing known of the areas' state holds */
unsigned port_automap_loads(void);
void port_automap_loaded(void); /* (port/platform/automap_files.c) */
/* The game's side's function that goes on with it, called while a menu or the full map holds the game in play (where
   Automap_Poll does not run) */
void port_automap_set_filler(void (*fill)(void));
void port_automap_held_poll(void);

/* ---- Ways between areas ---------------------------------------------------------------------------------------------
   Holyland marks its doorways from the map's data; STA has none to mark (its links are wide stretches of floor), so a
   way is where the player walked from one area into the next: the game's side tells the crossing as the player's
   area changes while the one it left is still loaded, with where the player is in each area's frame. Taken only
   when the player walked there (the point in the area left within PORT_AUTOMAP_WAY_STEP of where the player was last
   seen in it): a load, a warp or a death is not a way. A way is put on its own area's nearest floor (the crossing is
   where the player already stands on the next one's). Each area keeps its ways (one to the same area within
   PORT_AUTOMAP_WAY_NEAR of another is the same way), with the fog (port_automap_serialize). */
#define PORT_AUTOMAP_WAYS 16         /* kept at most, an area */
#define PORT_AUTOMAP_WAY_STEP 400.0f /* world units a walked crossing moves the player, at most */
#define PORT_AUTOMAP_WAY_NEAR 600.0f /* a way to the same area this near another is the same way */
typedef struct {
    int to;        /* the area it leads to (MapObjArea.id) */
    float x, y, z; /* where, in the area's frame */
} PortAutomapWay;
/* the player went from area `from_map` (now at `from`, in its frame) into `to_map` (at `to`, in its frame) */
void port_automap_crossed(int from_map, const float from[3], int to_map, const float to[3]);
/* the shown plan's ways: their count */
int port_automap_ways(const PortAutomapWay **list);
int port_automap_ways_of(int map, const PortAutomapWay **list);

/* ---- The player -------------------------------------------------------------------------------------------------- */
/* the player, in the area's frame; heading: the yaw (ActorCtl.rot.y, radians) */
typedef struct {
    float x, y, z, heading;
    int map;
    int in_play; /* handed over a moment ago (port_automap_player: 0 after 10 vblanks without) */
} PortAutomapPlayer;
/* from the game's side each game frame: the cells about the player are seen, where it stands walked */
void port_automap_set_player(const PortAutomapPlayer *player);
void port_automap_player(PortAutomapPlayer *out);
/* The player as the picture shown at now_s (port_wall_seconds) has it. The game moves it 30 times a second and the
   pictures between move the 3D from one game frame's place to the next's (docs/PACING.md); this moves the same way,
   PORT_AUTOMAP_SHOWN_LATE vblanks behind the newest, and with instant mouse look (port/include/port/mouse_lead.h) is
   turned to the hand, as the view is. Within one area; into another one, the newest. */
void port_automap_player_shown(double now_s, PortAutomapPlayer *out);
#define PORT_AUTOMAP_SHOWN_LATE 4.0

/* The living creatures of the areas loaded, each game frame before port_automap_set_player: enemies, which the view
   shows with a cheat only, and people, shown where the player has been. One gone from the list is gone from the map. */
enum {
    PORT_AUTOMAP_ACTOR_ENEMY,
    PORT_AUTOMAP_ACTOR_TALKER, /* someone who has something to say now */
    PORT_AUTOMAP_ACTOR_PERSON, /* someone who has not */
};
#define PORT_AUTOMAP_ACTORS 128
typedef struct {
    int id;       /* the same from frame to frame */
    int kind;
    int creature; /* its number in the game's book of creatures */
    int map;      /* the area its frame is of */
    float x, y, z;
} PortAutomapActor;
void port_automap_set_actors(const PortAutomapActor *list, int count);
/* as the picture shown at now_s has them, moved as port_automap_player_shown moves the player: their count */
int port_automap_actors_shown(double now_s, const PortAutomapActor **list);
#define PORT_AUTOMAP_SIGHT 3000.0f /* how far the player sees along the floor, to the first wall or closed door */
#define PORT_AUTOMAP_SIGHT_UP 600  /* a floor this far below a ledge is seen from it; the player's own level's reach */

/* ---- The fog kept (port/platform/automap.c) ----------------------------------------------------------------------
   What was seen of each area, and where the player walked, as bytes: the areas' sizes and their seen and walked
   bits, in runs. A plan built again later (the same triangles: the same cells) takes its area's back. */
/* the bytes, the caller's to free; 0 (and *out NULL) when out of memory */
size_t port_automap_serialize(uint8_t **out);
/* every area's fog from the bytes, replacing what there was: 1; 0 when they are not this format or are damaged
   (nothing changed) */
int port_automap_deserialize(const uint8_t *data, size_t size);
/* the areas with a fog or a plan: their count, and the i-th's number (the full map's other areas) */
int port_automap_area_count(void);
int port_automap_area_at(int i);
/* 1 when any of area `map` was seen */
int port_automap_area_seen(int map);
/* changes whenever any area's fog does (to know when to write it) */
unsigned port_automap_fog_version(void);

/* ---- The files (port/platform/automap_files.c), as Holyland's ------------------------------------------------------
   The fog is kept in the data folder's automap/live.bin (written 5 s after a change, and at the end), read as the
   automap first runs; a copy beside each quick save (its file's name and ".automap") and with each memory card save
   (automap/card<port>_<slot>.bin). Loading a save brings its copy back (a save made with the automap off has none:
   the fog stays as it is); a new game forgets every area's. All quietly nothing while the automap is off. */
/* An area's shape kept in automap/shapes/area_NN.bin as the game's side builds it (its collision triangles, from the
   player's own disc), so that a later run draws the areas explored before without going there again: read back one
   a poll, for each area with something seen (port_automap_files_poll). */
void port_automap_shape_keep(int map);
void port_automap_files_poll(void);                     /* each game frame, from the game's side */
void port_automap_new_game(void);                       /* Save_StartNewGame */
void port_automap_card_saved(int port, int slot);       /* the save menu writes GAMEDATA<slot> */
void port_automap_card_loaded(int port, int slot);      /* the load menu read it well */
void port_automap_beside_saved(const char *quick_path); /* port/platform/quicksave.c wrote a quick save */
void port_automap_beside_loaded(const char *quick_path); /* ... is loading one */
void port_automap_beside_removed(const char *quick_path); /* port/platform/quick_history.c removed one */

#ifdef __cplusplus
}
#endif

#endif
