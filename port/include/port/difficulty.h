/* The game's difficulty. Shadow Tower Abyss has no levels: each kill adds its creature's points to the eight stats
   (Enemy_Kill), and no creature grows with the player, so what the player survives rises all game. "Citadel" is meant
   to be harder than the PS2's game, and still fair with a mouse or a controller: three quarters of each kill's points
   count for the four body stats (HP, weapons, the weight limit), and all of them for the four magic stats: MP and
   spell damage multiply, so a caster would lose twice (docs/DIFFICULTY.md has the numbers). Soul Pots, drops and
   creatures are the same in both.

   Every kill's points are recorded at both difficulties, and the save keeps the record, so a change of difficulty puts
   the stats where they belong at once, either way.

   The setting: port_options.difficulty (--difficulty, settings.json's "difficulty", the player menu's Gameplay tab).
   The game's thread. */
#ifndef PORT_DIFFICULTY_H
#define PORT_DIFFICULTY_H

#include <stddef.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PORT_DIFFICULTY_ORIGINAL, /* the PS2's (the default) */
    PORT_DIFFICULTY_CITADEL,  /* a share of the kills' points held back from the body stats */
    PORT_DIFFICULTY_COUNT
} PortDifficulty;

typedef struct {
    const char *name;  /* settings.json's and the command line's */
    const char *label; /* the player menu's */
} PortDifficultyChoice;

static inline const PortDifficultyChoice *port_difficulty_choice(int difficulty) {
    static const PortDifficultyChoice choices[PORT_DIFFICULTY_COUNT] = {
        {"original", "Original"}, /* PORT_DIFFICULTY_ORIGINAL (in the enum's order) */
        {"citadel", "Citadel"},   /* PORT_DIFFICULTY_CITADEL */
    };
    return difficulty >= 0 && difficulty < PORT_DIFFICULTY_COUNT ? &choices[difficulty] : NULL;
}

/* The difficulty of that name, or -1 */
static inline int port_difficulty_from_name(const char *name) {
    for (int i = 0; name != NULL && i < PORT_DIFFICULTY_COUNT; i++) {
        if (strcmp(name, port_difficulty_choice(i)->name) == 0) {
            return i;
        }
    }
    return -1;
}

/* The setting now, a PORT_DIFFICULTY_* (main_host.c), for the game's side, which cannot include port/platform.h */
int port_difficulty(void);

#define PORT_STAT_COUNT 8

/* The player's kills in points, by stat: what a save keeps beside the stats (all 0 in a new game, and in a save made
   before there was a record: its kills so far stay as they are) */
typedef struct {
    unsigned short earned[PORT_STAT_COUNT]; /* what the creatures killed gave, at any difficulty */
    unsigned short held[PORT_STAT_COUNT];   /* how much of it the stats are without now */
} PortKillPoints;

#define PORT_STAT_MOST 999 /* the game's own limit for a stat */

/* What to add to each stat; below 0 to take away */
typedef struct {
    short stats[PORT_STAT_COUNT];
} PortStatChange;

/* What a kill that gives `reward` changes in `stats` at `difficulty`, recording it in `points`. With no reward (NULL)
   what a change of difficulty does: 0s when the stats already stand where it puts them. The change keeps each stat
   from 0 to PORT_STAT_MOST. */
PortStatChange port_difficulty_change(PortDifficulty difficulty, const unsigned short reward[PORT_STAT_COUNT],
                                      PortKillPoints *points, const unsigned short stats[PORT_STAT_COUNT]);

/* Whether a record read from a save can be one of ours */
int port_kill_points_valid(const PortKillPoints *points);

#ifdef __cplusplus
}
#endif

#endif
