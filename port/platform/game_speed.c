/* Game speed (port/include/port/game_speed.h) */
#include <math.h>

#include "port/game_speed.h"
#include "port/platform.h"

#define VBLANK_SECONDS (1.0 / 59.94) /* (as port/platform/gs.c) */

static uint64_t played_vblank; /* the last vblank the play was marked played at; 0: stopped since, or never */

int port_game_speed_quarters(double speed) {
    if (!(speed >= 1.0 && speed <= 2.0)) { /* (NaN too) */
        return 0;
    }
    return (int)lround(speed * 4.0);
}

void port_clock_played(void) { played_vblank = port_vblank_count(); }

void port_clock_stopped(void) { played_vblank = 0; }

int port_game_speed_simulating(uint64_t played, uint64_t vblank) {
    return played != 0 && vblank <= played + PORT_GAME_SPEED_SLACK_VBLANKS;
}

int port_game_speed_now_q(void) {
    int asked = port_options.game_speed_q;

    if (port_options.fast || asked <= PORT_GAME_SPEED_LEAST_Q || asked > PORT_GAME_SPEED_MOST_Q ||
        !port_game_speed_simulating(played_vblank, port_vblank_count())) {
        return PORT_GAME_SPEED_LEAST_Q;
    }
    return asked;
}

double port_game_speed_now(void) { return (double)port_game_speed_now_q() / (double)PORT_GAME_SPEED_LEAST_Q; }

double port_vblank_wall_seconds(void) { return VBLANK_SECONDS / port_game_speed_now(); }

uint32_t port_game_speed_audio_frames(uint32_t rate_hz, uint32_t vblank_hz_x100, int speed_q, uint32_t *remainder) {
    const uint64_t divisor = (uint64_t)vblank_hz_x100 * (uint64_t)speed_q;
    uint64_t total;

    if (divisor == 0) {
        return 0;
    }
    total = (uint64_t)rate_hz * 100u * PORT_GAME_SPEED_LEAST_Q + *remainder;
    *remainder = (uint32_t)(total % divisor);
    return (uint32_t)(total / divisor);
}
