/* What a kill gives at each difficulty (port/platform/difficulty.c): all of it, or each stat's share with
   no point lost to rounding; and the names. */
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

/* A slime's, a galp's and a boss's kinds of reward: 0s and 1s, a 2, 20 and 100, and the most a u16 holds */
static const unsigned short rewards[][PORT_STAT_COUNT] = {
    {0, 0, 1, 1, 0, 0, 0, 0}, {2, 1, 1, 1, 0, 1, 1, 0}, {100, 20, 20, 20, 20, 20, 20, 20}, {65535, 3, 0, 5, 1, 0, 7, 9},
};
enum { REWARDS = sizeof(rewards) / sizeof(rewards[0]) };

static void original_gives_all(void) {
    PortRewardCarry carry = {{0, 1, 2, 3, 0, 1, 2, 3}};
    const PortRewardCarry before = carry;

    for (int r = 0; r < REWARDS; r++) {
        const PortReward given = port_difficulty_reward(PORT_DIFFICULTY_ORIGINAL, rewards[r], &carry);

        CHECK(memcmp(given.stats, rewards[r], sizeof(given.stats)) == 0);
    }
    CHECK(memcmp(&carry, &before, sizeof(carry)) == 0);
}

/* Over any run of kills the body stats have had three quarters of the points so far, to the nearest, and the magic
   stats all of them */
static void citadel_gives_shares(void) {
    static const unsigned long share[PORT_STAT_COUNT] = {3, 3, 3, 3, 4, 4, 4, 4};
    const PortRewardCarry start = PORT_REWARD_CARRY_START;
    PortRewardCarry carry = start;
    unsigned long whole[PORT_STAT_COUNT] = {0}, had[PORT_STAT_COUNT] = {0};

    for (int kill = 0; kill < 1000; kill++) {
        const unsigned short *reward = rewards[(kill * 7 + kill / 3) % REWARDS];
        const PortReward given = port_difficulty_reward(PORT_DIFFICULTY_CITADEL, reward, &carry);

        for (int i = 0; i < PORT_STAT_COUNT; i++) {
            whole[i] += reward[i];
            had[i] += given.stats[i];
            CHECK(had[i] == (whole[i] * share[i] + 2) / 4);
        }
    }
}

/* Many sessions of a few kills each, the carry fresh in each: the body stats grow alike, and nearly as in one session */
static void sessions_favour_no_stat(void) {
    static const unsigned short one_each[PORT_STAT_COUNT] = {1, 1, 1, 1, 1, 1, 1, 1};

    for (int kills = 1; kills <= 12; kills++) {
        PortRewardCarry carry = PORT_REWARD_CARRY_START;
        int had[PORT_STAT_COUNT] = {0};

        for (int kill = 0; kill < kills; kill++) {
            const PortReward given = port_difficulty_reward(PORT_DIFFICULTY_CITADEL, one_each, &carry);

            for (int i = 0; i < PORT_STAT_COUNT; i++) {
                had[i] += given.stats[i];
            }
        }
        for (int i = 0; i < 4; i++) {
            CHECK(had[i] == had[0] && had[i] * 4 >= kills * 3 - 2 && had[i] * 4 <= kills * 3 + 2);
            CHECK(had[4 + i] == kills);
        }
    }
}

static void names(void) {
    CHECK(port_difficulty_from_name("original") == PORT_DIFFICULTY_ORIGINAL);
    CHECK(port_difficulty_from_name("citadel") == PORT_DIFFICULTY_CITADEL);
    CHECK(port_difficulty_from_name("hard") == -1 && port_difficulty_from_name("") == -1 &&
          port_difficulty_from_name(NULL) == -1);
    CHECK(port_difficulty_choice(-1) == NULL && port_difficulty_choice(PORT_DIFFICULTY_COUNT) == NULL);
}

int main(void) {
    original_gives_all();
    citadel_gives_shares();
    sessions_favour_no_stat();
    names();
    if (failures == 0) {
        puts("difficulty: ok");
    }
    return failures != 0;
}
