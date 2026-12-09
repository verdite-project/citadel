/* port/platform/pacing.c: the rates the option takes, the rate for a screen
   (its own, kept in range, under adaptive sync's cap), and the moments between
   a vblank's pictures: the old whole fractions at 120 and 240 on the vblank's
   own clock, a refresh clock's ticks, none near either end, none past the room
   given.

     pacing_test */
#include <math.h>
#include <stdio.h>

#include "port/pacing.h"

static int failures = 0;

static void check(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "pacing_test: %s\n", what);
        failures++;
    }
}

static int near(float a, double b) { return fabs((double)a - b) < 1e-4; }

int main(void) {
    check(port_pacing_valid(30) && port_pacing_valid(60) && port_pacing_valid(144) && port_pacing_valid(360) &&
              port_pacing_valid(PORT_PACING_SCREEN),
          "a rate taken");
    check(!port_pacing_valid(45) && !port_pacing_valid(361) && !port_pacing_valid(0) && !port_pacing_valid(-2),
          "a wrong rate taken");

    check(port_pacing_rate(30, 144, 0) == 30, "the PS2's rate changed");
    check(port_pacing_rate(PORT_PACING_SCREEN, 144, 0) == 144, "the screen's rate");
    check(port_pacing_rate(PORT_PACING_SCREEN, 0, 0) == 60, "an unknown screen not 60");
    check(port_pacing_rate(PORT_PACING_SCREEN, 500, 0) == PORT_PACING_MOST, "past the most");
    check(port_pacing_rate(PORT_PACING_SCREEN, 144, 1) == 138, "adaptive sync's cap at 144");
    check(port_pacing_rate(120, 144, 1) == 120, "a rate under the cap capped");
    check(port_pacing_rate(240, 0, 1) == 240, "no cap where the screen is not known");
    check(port_pacing_rate(60, 60, 1) == 60, "the cap under 60 taken (60 is the least)");

    const double v = 1.0 / 60.0;
    float phases[PORT_PACING_MOMENTS_MOST];
    /* 120 on the vblank's own clock: the half */
    int n = port_pacing_moments(10.0, v, 10.0, v / 2.0, phases, PORT_PACING_MOMENTS_MOST);
    check(n == 1 && near(phases[0], 0.5), "120: not the half");
    /* 240: the quarters */
    n = port_pacing_moments(10.0, v, 10.0, v / 4.0, phases, PORT_PACING_MOMENTS_MOST);
    check(n == 3 && near(phases[0], 0.25) && near(phases[1], 0.5) && near(phases[2], 0.75), "240: not the quarters");
    /* 60: none between */
    n = port_pacing_moments(10.0, v, 10.0, v, phases, PORT_PACING_MOMENTS_MOST);
    check(n == 0, "60: a picture between");
    /* 144 on its own clock: 2 or 1 a vblank (144 / 60 is 2.4), each well inside
     */
    int total = 0;
    for (int i = 0; i < 600; i++) {
        n = port_pacing_moments(100.0 + i * v, v, 0.0, 1.0 / 144.0, phases, PORT_PACING_MOMENTS_MOST);
        check(n >= 1 && n <= 2, "144: not 1 or 2 a vblank");
        for (int j = 0; j < n; j++) {
            check(phases[j] > 0.5 * 60.0 / 144.0 - 1e-6 && phases[j] < 1.0 - 0.5 * 60.0 / 144.0 + 1e-6,
                  "144: a moment near an end");
            check(j == 0 || phases[j] > phases[j - 1], "144: out of order");
        }
        total += n;
    }
    check(total > 600 * 1.0 && total < 600 * 1.6, "144: not about 1.4 a vblank (the rest are the vblanks')");
    /* the room given */
    n = port_pacing_moments(10.0, v, 10.0, v / 8.0, phases, 2);
    check(n == 2, "past the room given");
    check(port_pacing_moments(10.0, 0.0, 0.0, 0.01, phases, 4) == 0 &&
              port_pacing_moments(10.0, v, 0.0, 0.0, phases, 4) == 0 &&
              port_pacing_moments(10.0, v, 0.0, 0.01, NULL, 4) == 0,
          "no vblank, no tick or no room: moments");

    /* the own pictures above 1x: as many as the clock's ticks, each tick one vblank's */
    check(port_pacing_own_shown(10.0, v, 0.0, v) && port_pacing_own_shown(10.0, v, 0.0, v / 2.0),
          "a vblank as long as a tick left out");
    {
        int shown = 0;
        const double fast = v / 1.5; /* 1.5x */
        for (int i = 0; i < 900; i++) {
            shown += port_pacing_own_shown(100.0 + i * fast, fast, 0.0, v);
        }
        check(shown >= 599 && shown <= 601, "1.5x: not 2 of 3 vblanks shown");
        shown = 0;
        for (int i = 0; i < 1200; i++) {
            shown += port_pacing_own_shown(100.0 + i * (v / 2.0), v / 2.0, 0.0, v);
        }
        check(shown >= 599 && shown <= 601, "2x: not every other vblank shown");
    }

    /* On the refreshes: at a refresh twice a vblank, one picture between, always the half, wherever the vblank falls
       against the refreshes, due half a refresh before the refresh after the own picture's */
    {
        const double vb = 1.0 / 59.94, period = vb / 2.0;
        double due[PORT_PACING_MOMENTS_MOST];

        for (int i = 0; i < 100; i++) {
            double own = 50.0 + i * 0.000173; /* (the vblank at many places between two refreshes) */
            double own_on = 50.0 + ceil((own - 50.0) / period) * period;

            n = port_pacing_refresh_moments(own, vb, 50.0, period, phases, due, PORT_PACING_MOMENTS_MOST);
            check(n == 1 && near(phases[0], 0.5), "refreshes at 120: not one at the half");
            check(n == 1 && fabs(due[0] - (own_on + 0.5 * period)) < 1e-9, "refreshes at 120: not due half before");
        }
        /* 240: the quarters */
        n = port_pacing_refresh_moments(50.001, vb, 50.0, vb / 4.0, phases, due, PORT_PACING_MOMENTS_MOST);
        check(n == 3 && near(phases[0], 0.25) && near(phases[1], 0.5) && near(phases[2], 0.75),
              "refreshes at 240: not the quarters");
        /* 60: none */
        n = port_pacing_refresh_moments(50.001, vb, 50.0, vb, phases, due, PORT_PACING_MOMENTS_MOST);
        check(n == 0, "refreshes at 60: a picture between");
        /* 144: 1 or 2, in order, below 1, each due before the next vblank's picture is on the screen */
        for (int i = 0; i < 600; i++) {
            double own = 100.0 + i * vb;

            n = port_pacing_refresh_moments(own, vb, 0.0, 1.0 / 144.0, phases, due, PORT_PACING_MOMENTS_MOST);
            check(n >= 1 && n <= 2, "refreshes at 144: not 1 or 2 a vblank");
            for (int j = 0; j < n; j++) {
                check(phases[j] > 0.0f && phases[j] < 1.0f, "refreshes at 144: a phase out of the vblank");
                check(j == 0 || phases[j] > phases[j - 1], "refreshes at 144: out of order");
                check(due[j] < own + vb + 1.0 / 144.0, "refreshes at 144: due after the next own picture's refresh");
            }
        }
        check(port_pacing_refresh_moments(1.0, 0.0, 0.0, period, phases, due, 8) == 0, "no vblank: moments");
    }

    if (failures == 0) {
        printf("pacing_test: ok\n");
    }
    return failures != 0;
}
