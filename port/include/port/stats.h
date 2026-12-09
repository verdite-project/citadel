/* Extended stats, as Holyland's (its port/include/port/stats.h, docs/port/EXTENDED_STATS.md): what Shadow Tower Abyss
   keeps about the player and never shows, read from the game's own state, and the real numbers of the hits dealt and
   taken. It only reads: it changes nothing in the game, on or off.

   Off by default: --extended-stats, settings.json's "extended_stats" or the player menu's Interface tab turn it on.
   Then F6 (ACTION_STATS_PANEL) shows or hides the panel, and the hit log and the health bar of the creature last hit
   show over play (docs/EXTENDED_STATS.md).

   - work/src/game/ui/stats.c (built with the game code) reads the game's state into a PortStatsSnapshot and watches
     the creatures' and the player's HP once a game frame (port_stats_track, from Hud_DrawMain);
   - port/platform/stats.c keeps the hits (a ring, for the log and the bar) and the switch;
   - port/ui/stats_overlay.cpp draws the panel, the log and the bar in RmlUi, in the overlays' context.
   All on the game's thread. */
#ifndef PORT_STATS_H
#define PORT_STATS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- The game's side (work/src/game/ui/stats.c) ------------------------------------------------------------------ */
#define PORT_STATS_NAME 48
#define PORT_STATS_SLOTS 9    /* weapon R, weapon L, head, body, arms, legs, ring, bracelet, amulet (EquipSlot's order) */
#define PORT_STATS_STATS 8    /* Stamina, Vitality, Strength, Dexterity, Magic, Concentration, Mentality, Mind */
#define PORT_STATS_ATTACKS 6  /* Slash, Break, Pierce, Element, Solvent, Spirit */
#define PORT_STATS_AILMENTS 6 /* Poison, Paralyze, Dark, Gravity, Curse, Seal (StatusId's order) */
#define PORT_STATS_GAME_FPS 30 /* game frames a second: the frame counts below count them */

typedef struct {
    int item;                  /* item number, 0: nothing there */
    char name[PORT_STATS_NAME]; /* the game's name for it (as the disc writes it), or "" */
    int durability, durability_max; /* 0 and 0: it does not wear */
    int wear;                  /* wear toward the next point lost */
} PortStatsItem;

typedef struct {
    int level;                 /* 0: not suffering it */
    int frames;                /* game frames it has left */
    int immune_frames;         /* game frames of immunity left (after a cure or its end) */
    int resist;                /* percent the armour takes off its chance */
} PortStatsAilment;

typedef struct {
    int valid;                 /* a game is being played */
    int hp, hp_max, mp, mp_max;
    int base[PORT_STATS_STATS];  /* the base stats (what killing creatures raises) */
    int stats[PORT_STATS_STATS]; /* with the equipment's added */
    int attack[PORT_STATS_ATTACKS]; /* the hands' attack values (Stats_CalcHandsAttack) */
    int weight, weight_limit;  /* tenths of a pound */
    int attack_gauge, attack_gauge_max, magic_gauge, magic_gauge_max; /* the HUD's lamps */
    PortStatsAilment ailments[PORT_STATS_AILMENTS];
    PortStatsItem items[PORT_STATS_SLOTS];
} PortStatsSnapshot;

/* Reads the game's state into out: 0 (out->valid 0) when no game is being played */
int port_stats_sample(PortStatsSnapshot *out);

/* ---- The hits (port/platform/stats.c) ------------------------------------------------------------------------------ */
#define PORT_STATS_HIT_DEALT 0 /* a creature lost HP (the player's side hit it, or something did) */
#define PORT_STATS_HIT_TAKEN 1 /* the player lost HP: a hit, poison, a fall */
#define PORT_STATS_HITS_KEPT 64

typedef struct {
    int kind;                  /* PORT_STATS_HIT_* */
    int amount;                /* the HP lost */
    int left, max;             /* the HP left and the most */
    int killed;                /* the creature died of it */
    uint64_t vblank;           /* when (port_vblank_count) */
    unsigned target;           /* a number for the creature, the same while it lives (0: the player) */
} PortStatsHit;

/* A hit seen (port_stats_track's): kept, the oldest let go past PORT_STATS_HITS_KEPT */
void port_stats_hit_add(const PortStatsHit *hit);
/* The hits since `since` (port_vblank_count), oldest first: how many were copied into out (at most `most`, the
   newest) */
int port_stats_hits(PortStatsHit *out, int most, uint64_t since);
/* The creature last hit (DEALT) within `vblanks` of now: 1 and *out its newest hit, else 0 */
int port_stats_target(PortStatsHit *out, uint64_t now, uint64_t vblanks);
/* All forgotten (a load, a new game) */
void port_stats_hits_clear(void);

/* Once a game frame, while the HUD is drawn (the game side): the creatures' and the player's HP compared with the
   last frame's, each loss a hit. Nothing while extended stats are off. */
void port_stats_track(void);

/* ---- The switch -------------------------------------------------------------------------------------------------- */
/* port_options.extended_stats from now on (the player menu's row); off also hides the panel */
void port_stats_set_on(int on);
/* F6: the panel shown or hidden (only while extended stats are on) */
void port_stats_toggle_panel(void);
int port_stats_panel_open(void);

#ifdef __cplusplus
}
#endif

#endif
