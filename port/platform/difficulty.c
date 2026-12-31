/* What the kills' points do to the stats at each difficulty (port/include/port/difficulty.h). */
#include "port/difficulty.h"

#include <limits.h>

/* The share of the kills' points each stat gets, in quarters. In the game's order: Stamina, Vitality, Strength,
   Dexterity (the body's), Magic, Concentration, Mentality, Mind (magic's). */
static const unsigned char share_quarters[PORT_DIFFICULTY_COUNT][PORT_STAT_COUNT] = {
    {4, 4, 4, 4, 4, 4, 4, 4}, /* PORT_DIFFICULTY_ORIGINAL (in the enum's order) */
    {3, 3, 3, 3, 4, 4, 4, 4}, /* PORT_DIFFICULTY_CITADEL */
};

static int least(int a, int b) { return a < b ? a : b; }
static int most(int a, int b) { return a > b ? a : b; }

/* How many of `earned` points a stat is without: its share is to the nearest point, a half up */
static int points_held(PortDifficulty difficulty, int stat, int earned) {
    return earned - (earned * share_quarters[difficulty][stat] + 2) / 4;
}

PortStatChange port_difficulty_change(PortDifficulty difficulty, const unsigned short reward[PORT_STAT_COUNT],
                                      PortKillPoints *points, const unsigned short stats[PORT_STAT_COUNT]) {
    PortStatChange change;

    for (int i = 0; i < PORT_STAT_COUNT; i++) {
        const int gained = reward != NULL ? reward[i] : 0;
        const int earned = least(points->earned[i] + gained, USHRT_MAX);
        const int held = points_held(difficulty, i, earned);
        const int given_back = most(points->held[i] - held, 0);
        const int wanted = stats[i] + gained + points->held[i] - held;
        const int stat = most(0, least(wanted, PORT_STAT_MOST));
        int still_held = held;

        /* What the limits leave undone stays in the record, so that changing back ends where it began */
        if (wanted > stat) {
            still_held += least(wanted - stat, given_back);
        } else {
            still_held -= stat - wanted;
        }
        points->earned[i] = (unsigned short)earned;
        points->held[i] = (unsigned short)still_held;
        change.stats[i] = (short)(stat - stats[i]);
    }
    return change;
}

int port_kill_points_valid(const PortKillPoints *points) {
    for (int i = 0; i < PORT_STAT_COUNT; i++) {
        if (points->held[i] > points->earned[i]) {
            return 0;
        }
    }
    return 1;
}
