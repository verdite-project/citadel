/* Pacing: the rate and the moments of the pictures between
 * (port/include/port/pacing.h) */
#include <math.h>
#include <stddef.h>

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
        rate = screen_hz > 0 ? screen_hz : PORT_PACING_LEAST;
    }
    if (adaptive_sync) {
        const int cap = adaptive_sync_cap_hz(screen_hz);

        rate = cap > 0 && rate > cap ? cap : rate;
    }
    return rate < PORT_PACING_LEAST ? PORT_PACING_LEAST : rate > PORT_PACING_MOST ? PORT_PACING_MOST : rate;
}

int port_pacing_own_shown(double own_s, double vblank_s, double origin_s, double period_s) {
    if (vblank_s >= period_s || period_s <= 0.0) {
        return 1;
    }
    /* the first tick at or after the vblank's half before own_s: inside when before its half after */
    const double from = own_s - 0.5 * vblank_s;
    const double tick = origin_s + ceil((from - origin_s) / period_s) * period_s;
    return tick < from + vblank_s;
}

int port_pacing_moments(double own_s, double vblank_s, double origin_s, double period_s, float *phases, int most) {
    int count = 0;

    if (vblank_s <= 0.0 || period_s <= 0.0 || phases == NULL || most <= 0) {
        return 0;
    }
    /* the first tick more than half a tick after own_s, then each after it while more than half a tick before the
       vblank's end */
    const double first = ceil((own_s + 0.5 * period_s - origin_s) / period_s);
    for (int k = 0; count < most; k++) {
        const double at = origin_s + (first + k) * period_s;

        if (at >= own_s + vblank_s - 0.5 * period_s) {
            break;
        }
        if (at > own_s + 0.5 * period_s) {
            phases[count++] = (float)((at - own_s) / vblank_s);
        }
    }
    return count;
}
