/* What a kill adds to the stats at each difficulty (port/include/port/difficulty.h). */
#include "port/difficulty.h"

PortReward port_difficulty_reward(PortDifficulty difficulty, const unsigned short reward[PORT_STAT_COUNT],
                                  PortRewardCarry *carry) {
    PortReward given;

    for (int i = 0; i < PORT_STAT_COUNT; i++) {
        if (difficulty == PORT_DIFFICULTY_CITADEL) {
            const unsigned halves = reward[i] + (carry->half[i] & 1u);

            given.stats[i] = (unsigned short)(halves / 2);
            carry->half[i] = (unsigned char)(halves % 2);
        } else {
            given.stats[i] = reward[i];
        }
    }
    return given;
}
