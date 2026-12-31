/* Mouse look (port/include/port/mouse_look.h). The window's thread adds motion, the game's thread takes it: both
   through atomics, the motion in 1/256 pixels. */
#include "port/mouse_look.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>

#include "port/controls.h"
#include "port/input.h"
#include "port/mouse_lead.h"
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
    /* (STA's tilt, ActorBody.rot.x, is positive up: the mouse moved up, dy < 0, looks up) */
    *pitch = (float)(clamp_pixels(dy) * radians_per_pixel * (invert_y ? 1.0 : -1.0));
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
    {
        MouseTurn spent = {*yaw, *pitch};

        port_mouse_lead_spent(spent);
    }
    return 1;
}

/* STA_MOUSE_LEAD_PROBE=DEGREES[,TILT] (developers): instant mouse look on in any run, scripted too, its hand that far
   to the right (and TILT degrees down, STA's negative pitch) from the start and never spent: every picture of the
   player's view drawn turned by it (a check of the turn on the game's own batches) */
/* "DEGREES[,TILT]" read into its two angles: 1, or 0 when it is not that (the turn within 180 degrees, the tilt 90) */
static int read_probe(const char *text, double *degrees, double *tilt) {
    char *end = NULL;

    *degrees = strtod(text, &end);
    *tilt = 0.0;
    if (end == text) {
        return 0;
    }
    if (*end == ',') {
        const char *at = end + 1;

        *tilt = strtod(at, &end);
        if (end == at) {
            return 0;
        }
    }
    return *end == '\0' && fabs(*degrees) <= 180.0 && fabs(*tilt) <= 90.0;
}

static int probe_on(void) {
    static int read;
    static double degrees, tilt;

    if (!read) {
        const char *text = getenv("STA_MOUSE_LEAD_PROBE");

        read = 1;
        if (text == NULL || !read_probe(text, &degrees, &tilt)) {
            degrees = tilt = 0.0;
        }
        if (degrees != 0.0 || tilt != 0.0) {
            MouseTurn probe = {degrees * PI / 180.0, -tilt * PI / 180.0};

            port_mouse_lead_moved(probe, port_wall_seconds());
            port_log("mouse lead probe: the hand %.1f degrees to the right, %.1f down\n", degrees, tilt);
        }
    }
    return degrees != 0.0 || tilt != 0.0;
}

int port_mouse_look_lead(void) { return (on() && port_controls()->mouse_lead) || probe_on(); }

int port_mouse_look_wanted(void) {
    return on() && now_ms() - __atomic_load_n(&in_play_ms, __ATOMIC_RELAXED) < RELEASE_AFTER_MS;
}

/* The turn of a motion in 1/256 pixels at the settings now, for instant mouse look's hand */
static MouseTurn lead_turn(int64_t x, int64_t y) {
    const PortControls *controls = port_controls();
    float yaw, pitch;
    MouseTurn turn;

    port_mouse_look_turn((double)x / FIXED, (double)y / FIXED, controls->mouse_sensitivity, controls->invert_y, &yaw,
                         &pitch);
    turn.yaw_rad = yaw;
    turn.pitch_rad = pitch;
    return turn;
}

double port_mouse_look_event_s(uint64_t event_ns, uint64_t now_ns, double now_s) {
    double age_s;

    if (event_ns >= now_ns) {
        return now_s;
    }
    age_s = (double)(now_ns - event_ns) / 1e9;
    return now_s - (age_s < MOUSE_LOOK_EVENT_AGE_S ? age_s : MOUSE_LOOK_EVENT_AGE_S);
}

void port_mouse_look_motion(float dx, float dy, double at_s) {
    int64_t x, y;

    if (!isfinite(dx) || !isfinite(dy)) {
        return;
    }
    x = (int64_t)lround(clamp_pixels(dx) * FIXED);
    y = (int64_t)lround(clamp_pixels(dy) * FIXED);
    __atomic_fetch_add(&motion_x, x, __ATOMIC_RELAXED);
    __atomic_fetch_add(&motion_y, y, __ATOMIC_RELAXED);
    port_mouse_lead_moved(lead_turn(x, y), at_s);
}

#define SWEEP_STEP_S 0.001 /* a sweep's motion each millisecond, as a mouse read 1000 times a second */

void port_mouse_look_sweep(double now_s) {
    static int read;
    static double pixels_per_s, circle_s, swept_s;

    if (!read) {
        const char *text = getenv("STA_MOUSE_SWEEP");
        char *end = NULL;

        read = 1;
        pixels_per_s = text != NULL ? strtod(text, &end) : 0.0;
        circle_s = end != NULL && *end == ',' ? strtod(end + 1, NULL) : 0.0;
        if (!isfinite(pixels_per_s) || fabs(pixels_per_s) > 100000.0) {
            pixels_per_s = 0.0;
        }
        if (!isfinite(circle_s) || circle_s < 0.1) {
            circle_s = 0.0;
        }
    }
    if (pixels_per_s == 0.0) {
        return;
    }
    if (!port_mouse_look_wanted() || swept_s <= 0.0 || now_s - swept_s > 1.0) {
        swept_s = now_s; /* (out of play, or the first: the sweep starts from now) */
        return;
    }
    while (swept_s + SWEEP_STEP_S <= now_s) {
        double angle = circle_s > 0.0 ? 2.0 * PI * fmod(swept_s, circle_s) / circle_s : 0.0;

        swept_s += SWEEP_STEP_S;
        port_mouse_look_motion((float)(pixels_per_s * SWEEP_STEP_S * cos(angle)),
                               (float)(pixels_per_s * SWEEP_STEP_S * sin(angle)), swept_s);
    }
}

void port_mouse_look_released(void) {
    int64_t x = __atomic_exchange_n(&motion_x, 0, __ATOMIC_RELAXED);
    int64_t y = __atomic_exchange_n(&motion_y, 0, __ATOMIC_RELAXED);

    if (x != 0 || y != 0) {
        port_mouse_lead_dropped(lead_turn(x, y), port_wall_seconds());
    }
}
