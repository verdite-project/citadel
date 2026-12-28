/* port/platform/pacing.c: the rates the option takes, the rate for a screen
   (its own, kept in range, under adaptive sync's cap), and a vblank's pictures
   on one clock: the whole fractions at 120 and 240, 116 on the host's clock,
   a game speed's vblanks without a tick, none past the room given.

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
    check(port_pacing_valid(30) && port_pacing_valid(40) && port_pacing_valid(45) && port_pacing_valid(60) && port_pacing_valid(144) && port_pacing_valid(360) &&
              port_pacing_valid(PORT_PACING_SCREEN),
          "a rate taken");
    check(!port_pacing_valid(39) && !port_pacing_valid(31) && !port_pacing_valid(361) && !port_pacing_valid(0) && !port_pacing_valid(-2),
          "a wrong rate taken");

    check(port_pacing_rate(30, 144, 0) == 30, "the PS2's rate changed");
    check(port_pacing_rate(PORT_PACING_SCREEN, 144, 0) == 144, "the screen's rate");
    check(port_pacing_rate(PORT_PACING_SCREEN, 0, 0) == 60, "an unknown screen not 60");
    check(port_pacing_rate(PORT_PACING_SCREEN, 500, 0) == PORT_PACING_MOST, "past the most");
    check(port_pacing_rate(PORT_PACING_SCREEN, 144, 1) == 138, "adaptive sync's cap at 144");
    check(port_pacing_rate(120, 144, 1) == 120, "a rate under the cap capped");
    check(port_pacing_rate(240, 0, 1) == 240, "no cap where the screen is not known");
    check(port_pacing_rate(60, 60, 1) == 60, "the cap under 60 taken");
    check(port_pacing_rate(45, 90, 0) == 45 && port_pacing_rate(40, 60, 1) == 40, "a rate under 60 changed");
    check(!port_pacing_makes_between(30) && port_pacing_makes_between(40) && port_pacing_makes_between(240),
          "the rates with pictures between");

    /* the refreshes a picture is shown for */
    check(port_pacing_refreshes_each(144, 144) == 1 && port_pacing_refreshes_each(240, 144) == 1, "not each refresh");
    check(port_pacing_refreshes_each(45, 90) == 2 && port_pacing_refreshes_each(40, 120) == 3, "45 at 90, 40 at 120");
    check(port_pacing_refreshes_each(40, 119) == 3, "a screen named a little under its rate");
    check(port_pacing_refreshes_each(45, 120) == 0 && port_pacing_refreshes_each(45, 60) == 0, "a rate that does not fit");
    check(port_pacing_refreshes_each(60, 120) == 0 && port_pacing_refreshes_each(45, 0) == 0 &&
              port_pacing_refreshes_each(30, 60) == 0,
          "timed by the refreshes where the host's clock should");

    {
        /* one clock at 120 on the vblank's own clock (a whole number a vblank): the own picture at its moment, one
           between at the half */
        const double v = 1001.0 / 60000.0;
        double own_at, at[PORT_PACING_MOMENTS_MOST];
        float phases[PORT_PACING_MOMENTS_MOST];
        int n = port_pacing_clock_moments(10.0 * v, v, 0.0, v / 2.0, &own_at, phases, at, PORT_PACING_MOMENTS_MOST);

        check(n == 1 && fabs(own_at - 10.0 * v) < 1e-9 && near(phases[0], 0.5), "one clock at 120: not the half");
        n = port_pacing_clock_moments(10.0 * v, v, 0.0, v / 4.0, &own_at, phases, at, PORT_PACING_MOMENTS_MOST);
        check(n == 3 && near(phases[0], 0.25) && near(phases[1], 0.5) && near(phases[2], 0.75),
              "one clock at 240: not the quarters");
        n = port_pacing_clock_moments(10.0 * v, v, 0.0, v, &own_at, phases, at, PORT_PACING_MOMENTS_MOST);
        check(n == 0 && own_at > 0.0, "one clock at 60: a picture between, or the own left out");
        n = port_pacing_clock_moments(10.0 * v, v, 0.0, v / 8.0, &own_at, phases, at, 2);
        check(n == 2, "one clock: more than the room given");
    }
    {
        /* one clock: at 116 on the host's clock every picture a tick apart, the own pictures included; 0 or 1
           between a vblank (1.93 ticks a vblank), after its own picture's tick, before the next's, phases within it */
        const double vb = 1001.0 / 60000.0, period = 1.0 / 116.0;
        double own_at, at[PORT_PACING_MOMENTS_MOST], last = 0.0;
        float phases[PORT_PACING_MOMENTS_MOST];
        int pictures = 0;

        for (int i = 0; i < 2000; i++) {
            double own = 50.0 + i * vb;
            int n = port_pacing_clock_moments(own, vb, 0.0, period, &own_at, phases, at, PORT_PACING_MOMENTS_MOST);

            check(own_at >= own && own_at < own + period + 1e-9, "one clock: the own picture not at its first tick");
            check(n >= 0 && n <= 1, "one clock at 116: not 0 or 1 between");
            check(last == 0.0 || fabs(own_at - last - period) < 1e-9, "one clock: the own picture off the clock");
            last = own_at;
            pictures++;
            for (int j = 0; j < n; j++) {
                check(fabs(at[j] - last - period) < 1e-9, "one clock: a picture between off the clock");
                check(phases[j] > 0.0f && phases[j] < 1.0f, "one clock: a phase out of the vblank");
                check(near(phases[j], (at[j] - own) / vb), "one clock: a phase not its time's");
                last = at[j];
                pictures++;
            }
        }
        check(fabs(pictures / (2000 * vb) - 116.0) < 0.1, "one clock: not 116 a second");
        /* 45 on the host's clock: every picture a tick after the last, a quarter of the vblanks without one */
        int shown = 0;
        last = 0.0;
        for (int i = 0; i < 4000; i++) {
            const int n = port_pacing_clock_moments(50.0 + i * vb, vb, 0.0, 1.0 / 45.0, &own_at, phases, at, 8);

            check(n == 0, "45: a picture between besides the vblank's own");
            if (own_at > 0.0) {
                check(last == 0.0 || fabs(own_at - last - 1.0 / 45.0) < 1e-9, "45: pictures not a tick apart");
                last = own_at;
                shown++;
            }
        }
        check(fabs(shown / (4000 * vb) - 45.0) < 0.1, "not 45 a second");
        /* a vblank shorter than a tick (a game speed): some vblanks without one, their own picture left out */
        int left_out = 0;
        for (int i = 0; i < 100; i++) {
            int n = port_pacing_clock_moments(i * 0.005, 0.005, 0.0, 1.0 / 120.0, &own_at, phases, at, 8);

            check(n == 0, "one clock: a picture between in a vblank shorter than a tick");
            left_out += own_at == 0.0;
        }
        check(left_out > 30 && left_out < 50, "one clock: own pictures left out not 2 in 5");
        check(port_pacing_clock_moments(1.0, 0.0, 0.0, period, &own_at, phases, at, 8) == 0 && own_at == 0.0,
              "one clock: no vblank, moments");
    }

    if (failures == 0) {
        printf("pacing_test: ok\n");
    }
    return failures != 0;
}
