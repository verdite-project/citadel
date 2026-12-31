/* What a kill gives at each difficulty (port/platform/difficulty.c): all of it, or half with no point lost to
   rounding; and the names. */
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
    PortRewardCarry carry = {{1, 0, 1, 0, 1, 0, 1, 0}};
    const PortRewardCarry before = carry;

    for (int r = 0; r < REWARDS; r++) {
        const PortReward given = port_difficulty_reward(PORT_DIFFICULTY_ORIGINAL, rewards[r], &carry);

        CHECK(memcmp(given.stats, rewards[r], sizeof(given.stats)) == 0);
    }
    CHECK(memcmp(&carry, &before, sizeof(carry)) == 0);
}

/* Over any run of kills each stat has had half of the points so far, with the half point it started with */
static void citadel_gives_half(void) {
    const PortRewardCarry start = PORT_REWARD_CARRY_START;
    PortRewardCarry carry = start;
    unsigned long whole[PORT_STAT_COUNT] = {0}, had[PORT_STAT_COUNT] = {0};

    for (int kill = 0; kill < 1000; kill++) {
        const unsigned short *reward = rewards[(kill * 7 + kill / 3) % REWARDS];
        const PortReward given = port_difficulty_reward(PORT_DIFFICULTY_CITADEL, reward, &carry);

        for (int i = 0; i < PORT_STAT_COUNT; i++) {
            whole[i] += reward[i];
            had[i] += given.stats[i];
            CHECK(had[i] == (whole[i] + start.half[i]) / 2);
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
    citadel_gives_half();
    names();
    if (failures == 0) {
        puts("difficulty: ok");
    }
    return failures != 0;
}
