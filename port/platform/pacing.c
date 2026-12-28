/* Pacing: the rate and the moments of the pictures between
 * (port/include/port/pacing.h) */
#include <math.h>
#include <stddef.h>
#include <stdlib.h>

#include "port/adaptive_sync.h"
#include "port/pacing.h"

int port_pacing_valid(long rate) {
    return rate == PORT_PACING_PS2 || rate == PORT_PACING_SCREEN ||
           (rate >= PORT_PACING_LEAST && rate <= PORT_PACING_MOST);
}

int port_pacing_rate(int rate, int screen_hz, int adaptive_sync) {
    if (rate == PORT_PACING_PS2) {
        return PORT_PACING_PS2;
    }
    if (rate == PORT_PACING_SCREEN) {
        rate = screen_hz > 0 ? screen_hz : PORT_PACING_VBLANKS;
    }
    if (adaptive_sync) {
        int cap = adaptive_sync_cap_hz(screen_hz);

        cap = cap > 0 && cap < PORT_PACING_VBLANKS ? PORT_PACING_VBLANKS : cap;
        rate = cap > 0 && rate > cap ? cap : rate;
    }
    return rate < PORT_PACING_LEAST ? PORT_PACING_LEAST : rate > PORT_PACING_MOST ? PORT_PACING_MOST : rate;
}

int port_pacing_makes_between(int rate) {
    return rate >= PORT_PACING_LEAST;
}

int port_pacing_refreshes_each(int rate, int screen_hz) {
    if (screen_hz <= 0 || rate < PORT_PACING_LEAST) {
        return 0;
    }
    if (rate >= screen_hz - 1) {
        return 1;
    }
    if (rate >= PORT_PACING_VBLANKS) {
        return 0;
    }
    const int refreshes = (screen_hz + rate / 2) / rate;

    return abs(screen_hz - refreshes * rate) * 100 <= screen_hz ? refreshes : 0;
}

/* The first tick (origin_s + k * period_s) at or after at_s */
static double tick_from(double at_s, double origin_s, double period_s) {
    return origin_s + ceil((at_s - origin_s) / period_s - 1e-9) * period_s;
}

int port_pacing_clock_moments(double own_s, double vblank_s, double origin_s, double period_s, double *own_at_s,
                              float *phases, double *at_s, int most) {
    int count = 0;

    if (own_at_s != NULL) {
        *own_at_s = 0.0;
    }
    if (vblank_s <= 0.0 || period_s <= 0.0 || own_at_s == NULL || phases == NULL || at_s == NULL || most <= 0) {
        return 0;
    }
    const double own_at = tick_from(own_s, origin_s, period_s);
    const double next_own_at = tick_from(own_s + vblank_s, origin_s, period_s);

    if (own_at >= own_s + vblank_s) {
        return 0; /* (no tick in the vblank: its own picture left out, and none between) */
    }
    *own_at_s = own_at;
    for (int k = 1; count < most; k++) {
        const double at = own_at + k * period_s;

        if (at >= next_own_at - 0.5e-9) {
            break;
        }
        phases[count] = (float)((at - own_s) / vblank_s);
        at_s[count] = at;
        count++;
    }
    return count;
}
