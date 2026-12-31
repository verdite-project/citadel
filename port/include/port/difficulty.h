/* The game's difficulty. Shadow Tower Abyss has no levels: each kill adds its creature's points to the eight stats
   (Enemy_Kill), and no creature grows with the player, so what the player survives rises all game. That made room for
   the PS2's slow turning and aiming, which a mouse or a modern stick setup does not need. "Citadel" is meant to be fair
   with those, not hard: three quarters of each kill's points to the four body stats (HP, weapons, the weight limit), and
   all of them to the four magic stats: MP and spell damage multiply, so a caster would lose twice, and a mouse helps
   spells least (docs/DIFFICULTY.md has the numbers). Soul Pots, drops and creatures are the same in both.

   The setting: port_options.difficulty (--difficulty, settings.json's "difficulty", the player menu's Gameplay tab). It
   counts for the kills made while it is on: stats already earned stay as they are. The game's thread. */
#ifndef PORT_DIFFICULTY_H
#define PORT_DIFFICULTY_H

#include <stddef.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PORT_DIFFICULTY_ORIGINAL, /* the PS2's (the default) */
    PORT_DIFFICULTY_CITADEL,  /* fewer of each kill's points to the body stats */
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

#define PORT_REWARD_QUARTERS 4 /* a whole point */

/* The quarter points kills have left over, by stat. Most kills give a stat 1 point or none: without these, a share of
   a point would round to nothing. The game's side owns it, so save states hold it; a card save or quick save does
   not. */
typedef struct {
    unsigned char quarters[PORT_STAT_COUNT]; /* 0 to PORT_REWARD_QUARTERS - 1 */
} PortRewardCarry;
/* What each start of the program begins with: every stat half a point up, so that points round to the nearest, and
   many short sessions favour no stat over another */
#define PORT_REWARD_CARRY_START {{2, 2, 2, 2, 2, 2, 2, 2}}

/* What a kill whose creature gives `reward` adds to the stats: the difficulty's share of it, with `carry`'s quarter
   points, which it updates */
typedef struct {
    unsigned short stats[PORT_STAT_COUNT];
} PortReward;
PortReward port_difficulty_reward(PortDifficulty difficulty, const unsigned short reward[PORT_STAT_COUNT],
                                  PortRewardCarry *carry);

#ifdef __cplusplus
}
#endif

#endif
