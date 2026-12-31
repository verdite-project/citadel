/* What a kill adds to the stats at each difficulty (port/include/port/difficulty.h). */
#include "port/difficulty.h"

/* The share of a kill's points each stat gets, in quarters. In the game's order: Stamina, Vitality, Strength, Dexterity
   (the body's), Magic, Concentration, Mentality, Mind (magic's). */
static const unsigned char reward_quarters[PORT_DIFFICULTY_COUNT][PORT_STAT_COUNT] = {
    {4, 4, 4, 4, 4, 4, 4, 4}, /* PORT_DIFFICULTY_ORIGINAL (in the enum's order) */
    {3, 3, 3, 3, 4, 4, 4, 4}, /* PORT_DIFFICULTY_CITADEL */
};

PortReward port_difficulty_reward(PortDifficulty difficulty, const unsigned short reward[PORT_STAT_COUNT],
                                  PortRewardCarry *carry) {
    PortReward given;

    for (int i = 0; i < PORT_STAT_COUNT; i++) {
        const unsigned quarters =
            (unsigned)reward[i] * reward_quarters[difficulty][i] + carry->quarters[i] % PORT_REWARD_QUARTERS;

        given.stats[i] = (unsigned short)(quarters / PORT_REWARD_QUARTERS);
        carry->quarters[i] = (unsigned char)(quarters % PORT_REWARD_QUARTERS);
    }
    return given;
}
