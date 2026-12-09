/* port/platform/mouse_look.c's turn: pixels to radians */
#include <math.h>
#include <stdio.h>

#include "port/controls.h"
#include "port/input.h"
#include "port/mouse_look.h"
#include "port/platform.h"

/* (what mouse_look.c reads beside the turn, not used by it) */
static PortControls table;
const PortControls *port_controls(void) {
    return &table;
}
int port_input_scripted(void) {
    return 0;
}
double port_wall_seconds(void) {
    return 0.0;
}
void port_log(const char *fmt, ...) { (void)fmt; }

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static int near(float a, double b) {
    return fabs((double)a - b) < 1e-6;
}

int main(void) {
    const double degree = 3.14159265358979323846 / 180.0;
    float yaw, pitch;

    /* 100 pixels right and 10 up at 1.0: 15 degrees right, 1.5 up (negative: STA's) */
    port_mouse_look_turn(100.0, -10.0, 1.0, 0, &yaw, &pitch);
    CHECK(near(yaw, 15.0 * degree) && near(pitch, -1.5 * degree));
    /* inverted: the tilt the other way, the turn the same */
    port_mouse_look_turn(100.0, -10.0, 1.0, 1, &yaw, &pitch);
    CHECK(near(yaw, 15.0 * degree) && near(pitch, 1.5 * degree));
    /* sensitivity scales both */
    port_mouse_look_turn(-20.0, 20.0, 2.5, 0, &yaw, &pitch);
    CHECK(near(yaw, -7.5 * degree) && near(pitch, 7.5 * degree));
    /* a jump of the cursor held to 4096 pixels */
    port_mouse_look_turn(1e9, -1e9, 1.0, 0, &yaw, &pitch);
    CHECK(near(yaw, 4096.0 * 0.15 * degree) && near(pitch, -4096.0 * 0.15 * degree));
    port_mouse_look_turn(0.0, 0.0, 1.0, 0, &yaw, &pitch);
    CHECK(yaw == 0.0f && pitch == 0.0f);

    /* an event's time on the wall clock: its age on the event clock taken from the wall's now */
    CHECK(fabs(port_mouse_look_event_s(9000000000ull, 9004000000ull, 50.0) - 49.996) < 1e-9);
    /* never after now (a stamp ahead of the clock read after it) */
    CHECK(port_mouse_look_event_s(9005000000ull, 9004000000ull, 50.0) == 50.0);
    /* a stale stamp held to MOUSE_LOOK_EVENT_AGE_S */
    CHECK(fabs(port_mouse_look_event_s(1000000000ull, 9004000000ull, 50.0) - (50.0 - MOUSE_LOOK_EVENT_AGE_S)) < 1e-9);
    if (failures != 0) {
        fprintf(stderr, "mouse_look_test: %d failed\n", failures);
        return 1;
    }
    printf("mouse_look_test: all passed\n");
    return 0;
}
