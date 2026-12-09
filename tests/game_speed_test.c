/* port/platform/game_speed.c's pure parts: the speeds taken (to the nearest quarter, 1 to 2), the play's mark and its
   slack, and the sound's samples a vblank: 1x's exactly as before, the host's share above it, none lost.

     game_speed_test */
#include <stdio.h>

#include "port/game_speed.h"

static int failures = 0;

static void check(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "game_speed_test: %s\n", what);
        failures++;
    }
}

/* the samples a run of vblanks mixes at speed_q, summed */
static uint64_t frames_over(int vblanks, int speed_q) {
    uint32_t remainder = 0;
    uint64_t sum = 0;

    for (int i = 0; i < vblanks; i++) {
        sum += port_game_speed_audio_frames(48000, 5994, speed_q, &remainder);
    }
    return sum;
}

int main(void) {
    check(port_game_speed_quarters(1.0) == 4 && port_game_speed_quarters(2.0) == 8, "the ends");
    check(port_game_speed_quarters(1.5) == 6 && port_game_speed_quarters(1.3) == 5, "to the nearest quarter");
    check(port_game_speed_quarters(0.5) == 0 && port_game_speed_quarters(2.5) == 0 &&
              port_game_speed_quarters(0.0 / 0.0) == 0,
          "out of range taken");

    check(!port_game_speed_simulating(0, 100), "no mark simulating");
    check(port_game_speed_simulating(100, 100) && port_game_speed_simulating(100, 106), "a recent mark not");
    check(!port_game_speed_simulating(100, 107), "an old mark simulating");

    /* 1x: the old sum, AUDIO_OUT_RATE_HZ * 100 / 5994 a vblank with its remainder carried */
    {
        uint32_t old_remainder = 0, remainder = 0;
        int same = 1;

        for (int i = 0; i < 6000; i++) {
            uint32_t total = 48000u * 100u + old_remainder;
            uint32_t old = total / 5994u;

            old_remainder = total % 5994u;
            same &= port_game_speed_audio_frames(48000, 5994, 4, &remainder) == old;
        }
        check(same, "1x's samples not as before");
    }
    /* 5994 vblanks are 100 s of the PS2's: 4,800,000 samples at 1x, 2,400,000 at 2x, 3,200,000 at 1.5x */
    check(frames_over(5994, 4) == 4800000u, "1x: not 100 s of sound");
    check(frames_over(5994, 8) == 2400000u, "2x: not 50 s");
    check(frames_over(5994, 6) == 3200000u, "1.5x: not 66.7 s");
    {
        uint32_t remainder = 0;
        check(port_game_speed_audio_frames(48000, 0, 4, &remainder) == 0, "no vblank rate: samples");
    }

    if (failures == 0) {
        printf("game_speed_test: ok\n");
    }
    return failures != 0;
}
