/* What kills and changes of difficulty do to the stats (port/platform/difficulty.c): each stat's share with no point
   lost to rounding, exact both ways; and the names. */
#include <stdio.h>
#include <string.h>

#include "port/difficulty.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static const unsigned short new_game[PORT_STAT_COUNT] = {15, 12, 12, 10, 12, 8, 8, 8};

typedef struct {
    unsigned short stats[PORT_STAT_COUNT];
    PortKillPoints points;
} Player;

static Player new_player(void) {
    Player player = {{0}, {{0}, {0}}};

    memcpy(player.stats, new_game, sizeof(new_game));
    return player;
}

/* As the game does it; a kill that takes points away is wrong at any time */
static void change(Player *player, PortDifficulty difficulty, const unsigned short *reward) {
    const PortStatChange by = port_difficulty_change(difficulty, reward, &player->points, player->stats);

    for (int i = 0; i < PORT_STAT_COUNT; i++) {
        player->stats[i] = (unsigned short)(player->stats[i] + by.stats[i]);
        CHECK(player->stats[i] <= PORT_STAT_MOST);
    }
    CHECK(port_kill_points_valid(&player->points));
}

/* A slime's, a galp's and a boss's kinds of reward: 0s and 1s, a 2 and 20s */
static const unsigned short rewards[][PORT_STAT_COUNT] = {
    {0, 0, 1, 1, 0, 0, 0, 0}, {2, 1, 1, 1, 0, 1, 1, 0}, {20, 5, 5, 5, 5, 5, 5, 5}, {1, 3, 0, 5, 1, 0, 7, 9},
};
enum { REWARDS = sizeof(rewards) / sizeof(rewards[0]), KILLS = 120 };

static const unsigned short *nth_reward(int kill) { return rewards[(kill * 7 + kill / 3) % REWARDS]; }

/* After every kill Original has all the points, Citadel three quarters for the body to the nearest and all for magic */
static void shares(void) {
    static const int share[PORT_DIFFICULTY_COUNT][PORT_STAT_COUNT] = {{4, 4, 4, 4, 4, 4, 4, 4},
                                                                      {3, 3, 3, 3, 4, 4, 4, 4}};

    for (int d = 0; d < PORT_DIFFICULTY_COUNT; d++) {
        Player player = new_player();
        int earned[PORT_STAT_COUNT] = {0};

        for (int kill = 0; kill < KILLS; kill++) {
            change(&player, (PortDifficulty)d, nth_reward(kill));
            for (int i = 0; i < PORT_STAT_COUNT; i++) {
                earned[i] += nth_reward(kill)[i];
                CHECK(player.stats[i] == new_game[i] + (earned[i] * share[d][i] + 2) / 4);
            }
        }
    }
}

/* Changed after any kill, the stats are those of a game played at that difficulty throughout */
static void changing_is_exact(void) {
    Player original = new_player(), citadel = new_player(), changing = new_player();

    for (int kill = 0; kill < KILLS; kill++) {
        const PortDifficulty now = kill % 5 < 2 ? PORT_DIFFICULTY_CITADEL : PORT_DIFFICULTY_ORIGINAL;

        change(&original, PORT_DIFFICULTY_ORIGINAL, nth_reward(kill));
        change(&citadel, PORT_DIFFICULTY_CITADEL, nth_reward(kill));
        change(&changing, now, nth_reward(kill));
        change(&changing, PORT_DIFFICULTY_CITADEL, NULL);
        CHECK(memcmp(&changing, &citadel, sizeof(citadel)) == 0);
        change(&changing, PORT_DIFFICULTY_CITADEL, NULL); /* again: nothing */
        CHECK(memcmp(&changing, &citadel, sizeof(citadel)) == 0);
        change(&changing, PORT_DIFFICULTY_ORIGINAL, NULL);
        CHECK(memcmp(&changing, &original, sizeof(original)) == 0);
        change(&changing, now, NULL);
    }
}

/* A save from before the record: its stats stay, and only later kills count */
static void old_save(void) {
    Player player = new_player();

    player.stats[0] = 300;
    change(&player, PORT_DIFFICULTY_CITADEL, NULL);
    CHECK(player.stats[0] == 300);
    change(&player, PORT_DIFFICULTY_CITADEL, rewards[2]);
    CHECK(player.stats[0] == 315);
    change(&player, PORT_DIFFICULTY_ORIGINAL, NULL);
    CHECK(player.stats[0] == 320);
}

/* At the stats' limits (Soul Pots, the stats cheat, a second game) no kill lowers a stat, and changing there and back
   ends where it began */
static void limits(void) {
    static const unsigned short starts[] = {0, 1, 990, 998, PORT_STAT_MOST};

    for (int s = 0; s < (int)(sizeof(starts) / sizeof(starts[0])); s++) {
        for (int d = 0; d < PORT_DIFFICULTY_COUNT; d++) {
            const PortDifficulty here = (PortDifficulty)d;
            const PortDifficulty there = (PortDifficulty)(PORT_DIFFICULTY_COUNT - 1 - d);
            Player player = new_player();

            for (int kill = 0; kill < KILLS; kill++) {
                Player before;

                if (kill == KILLS / 2) {
                    for (int i = 0; i < PORT_STAT_COUNT; i++) {
                        player.stats[i] = starts[s];
                    }
                }
                before = player;
                change(&player, here, nth_reward(kill));
                for (int i = 0; i < PORT_STAT_COUNT; i++) {
                    CHECK(player.stats[i] >= before.stats[i]);
                }
                before = player;
                change(&player, there, NULL);
                change(&player, here, NULL);
                CHECK(memcmp(player.stats, before.stats, sizeof(player.stats)) == 0);
            }
        }
    }
}

/* The largest numbers a file can hold */
static void largest(void) {
    static const unsigned short most[PORT_STAT_COUNT] = {65535, 65535, 65535, 65535, 65535, 65535, 65535, 65535};
    Player player = new_player();

    memcpy(player.points.earned, most, sizeof(most));
    memcpy(player.points.held, most, sizeof(most));
    change(&player, PORT_DIFFICULTY_CITADEL, most);
    change(&player, PORT_DIFFICULTY_ORIGINAL, most);
    player.points.earned[3] = 4;
    player.points.held[3] = 5;
    CHECK(!port_kill_points_valid(&player.points));
}

static void names(void) {
    CHECK(port_difficulty_from_name("original") == PORT_DIFFICULTY_ORIGINAL);
    CHECK(port_difficulty_from_name("citadel") == PORT_DIFFICULTY_CITADEL);
    CHECK(port_difficulty_from_name("hard") == -1 && port_difficulty_from_name("") == -1 &&
          port_difficulty_from_name(NULL) == -1);
    CHECK(port_difficulty_choice(-1) == NULL && port_difficulty_choice(PORT_DIFFICULTY_COUNT) == NULL);
}

int main(void) {
    shares();
    changing_is_exact();
    old_save();
    limits();
    largest();
    names();
    if (failures == 0) {
        puts("difficulty: ok");
    }
    return failures != 0;
}
