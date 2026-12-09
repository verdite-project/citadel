/* Mouse look (port/include/port/mouse_look.h). The window's thread adds motion, the game's thread takes it: both
   through atomics, the motion in 1/256 pixels. */
#include "port/mouse_look.h"

#include <math.h>
#include <stdint.h>

#include "port/controls.h"
#include "port/input.h"
#include "port/platform.h"

#define PI 3.14159265358979323846
#define FIXED 256.0
#define RELEASE_AFTER_MS 250 /* out of play this long before the mouse is let go (a slow frame does not let it go) */
#define MOST_PIXELS 4096.0   /* motion between two of the game's frames held to this (a jump of the cursor) */

static int64_t motion_x, motion_y;  /* not yet spent, 1/256 pixels */
static int64_t in_play_ms = -100000; /* when the game last asked in play (port_wall_seconds' ms) */

static int64_t now_ms(void) {
    return (int64_t)(port_wall_seconds() * 1000.0);
}

static double clamp_pixels(double pixels) {
    return pixels < -MOST_PIXELS ? -MOST_PIXELS : pixels > MOST_PIXELS ? MOST_PIXELS : pixels;
}

void port_mouse_look_turn(double dx, double dy, double sensitivity, int invert_y, float *yaw, float *pitch) {
    double radians_per_pixel = sensitivity * PORT_MOUSE_DEGREES_PER_PIXEL * PI / 180.0;

    *yaw = (float)(clamp_pixels(dx) * radians_per_pixel);
    /* (STA's tilt is negative up: the mouse moved up, dy < 0, looks up) */
    *pitch = (float)(clamp_pixels(dy) * radians_per_pixel * (invert_y ? -1.0 : 1.0));
}

static int on(void) {
    return port_controls()->mouse_look && !port_input_scripted();
}

int port_mouse_look(float *yaw, float *pitch) {
    const PortControls *controls = port_controls();
    int64_t x, y;

    *yaw = 0.0f;
    *pitch = 0.0f;
    if (!on()) {
        return 0;
    }
    __atomic_store_n(&in_play_ms, now_ms(), __ATOMIC_RELAXED);
    x = __atomic_exchange_n(&motion_x, 0, __ATOMIC_RELAXED);
    y = __atomic_exchange_n(&motion_y, 0, __ATOMIC_RELAXED);
    port_mouse_look_turn((double)x / FIXED, (double)y / FIXED, controls->mouse_sensitivity, controls->invert_y, yaw,
                         pitch);
    return 1;
}

int port_mouse_look_wanted(void) {
    return on() && now_ms() - __atomic_load_n(&in_play_ms, __ATOMIC_RELAXED) < RELEASE_AFTER_MS;
}

void port_mouse_look_motion(float dx, float dy) {
    if (!isfinite(dx) || !isfinite(dy)) {
        return;
    }
    __atomic_fetch_add(&motion_x, (int64_t)lround(clamp_pixels(dx) * FIXED), __ATOMIC_RELAXED);
    __atomic_fetch_add(&motion_y, (int64_t)lround(clamp_pixels(dy) * FIXED), __ATOMIC_RELAXED);
}

void port_mouse_look_released(void) {
    __atomic_store_n(&motion_x, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&motion_y, 0, __ATOMIC_RELAXED);
}
