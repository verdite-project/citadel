/* Mouse look (Holyland's port_mouse_look, port/include/port/controls.h): in play the window holds the mouse and its
   motion turns and tilts the view; in the menus, out of the window, with the developer menu open or the game paused
   it is let go. Settings: "controls": {"mouse_look": true, "mouse_sensitivity": 1.0, "mouse_invert_y": false}
   (port/include/port/controls.h), 0.15 degrees a pixel at 1.0. The mouse moved up looks up, inverted down.

   The game calls port_mouse_look where the player's frame turns the view (Player_Update, after the pad's turn and
   tilt, before the game holds the tilt within its limits). A run that presses buttons by script (--press) gets no
   mouse look, so its runs stay the same. */
#ifndef PORT_MOUSE_LOOK_H
#define PORT_MOUSE_LOOK_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PORT_MOUSE_SENSITIVITY_MIN 0.05
#define PORT_MOUSE_SENSITIVITY_MAX 10.0
#define PORT_MOUSE_DEGREES_PER_PIXEL 0.15

/* (the game's thread, with the player in control) The mouse's turn (yaw: positive to the right) and tilt (pitch:
   STA's, positive up) since the last call, in radians: 1, or 0 (and both 0) with mouse look off or a script
   pressing */
int port_mouse_look(float *yaw, float *pitch);

/* (the game's thread) Whether instant mouse look is on now (port/include/port/mouse_lead.h): mouse look on, no
   script, and "controls": {"mouse_lead": true} */
int port_mouse_look_lead(void);

/* (the window's thread) Whether the window should hold the mouse now: mouse look on, no script, and the game in
   play within the last quarter second */
int port_mouse_look_wanted(void);
/* (the window's thread) Motion while the window holds the mouse, in pixels, made at at_s on the wall clock
   (port_wall_seconds; port_mouse_look_event_s from the event's own time): instant mouse look's hand moves then, not
   when the window happened to read its events (once a vblank: the hand moved in 60 steps a second, and the pictures
   between at 120 and up turned unevenly) */
void port_mouse_look_motion(float dx, float dy, double at_s);
/* An event's time on the wall clock: event_ns its time on the event clock (SDL's timestamp), now_ns that clock now
   and now_s the wall clock now; never after now, and no more than MOUSE_LOOK_EVENT_AGE_S before it (a stale stamp) */
#define MOUSE_LOOK_EVENT_AGE_S 0.25
double port_mouse_look_event_s(uint64_t event_ns, uint64_t now_ns, double now_s);
/* (the window's thread, as it reads its events) STA_MOUSE_SWEEP=PIXELS_PER_S[,CIRCLE_S] (developers): a steady sweep of
   the mouse to the right, PIXELS_PER_S pixels a second (or round a circle once every CIRCLE_S seconds, at least 0.1),
   given as a motion each millisecond up to now_s with mouse look on (in play, no script), the window holding the
   mouse or not: a check of instant mouse look's evenness (STA_MOUSE_LEAD_LOG) */
void port_mouse_look_sweep(double now_s);
/* (the window's thread) The mouse let go: motion not yet spent is dropped */
void port_mouse_look_released(void);

/* The turn for a motion in pixels at a sensitivity, in radians (yaw, pitch: up, dy < 0, is a
   positive pitch); invert_y turns the tilt around */
void port_mouse_look_turn(double dx, double dy, double sensitivity, int invert_y, float *yaw, float *pitch);

#ifdef __cplusplus
}
#endif

#endif
