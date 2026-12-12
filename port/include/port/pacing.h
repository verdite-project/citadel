/* Pacing (Holyland's: its refresh clock, adaptive sync, any rate, drawn when
   ready): how many pictures a second the window is given, and when the pictures
   between the game's vblanks are due (port/platform/gs.c's offer_betweens).

   The game shows its own picture each vblank (59.94 a second); above 60 a
   second the scene renderer draws pictures between them
   (PortGsRenderer::between). At 120, 180 and 240 those were at whole fractions
   of the vblank. Now the rate is any one from 60 to PORT_PACING_MOST, or the
   screen's own (--frame-rate screen), and the moments are a clock's ticks: the
   rate's own, from the wall clock's 0; or, with --vsync on and the screen's
   refresh clock sure of itself (port/include/port/refresh_clock.h), half a
   refresh before each refresh, so each picture is drawn in time for the refresh
   it is shown at (Holyland's "drawn when ready", 80a067a8). A tick within half
   a tick of the vblank's own picture, or of the next's, is left out: those
   pictures stand for it.

   port/platform/pacing.c; no state but port_options. */
#ifndef PORT_PACING_H
#define PORT_PACING_H

#ifdef __cplusplus
extern "C" {
#endif

enum {
    PORT_PACING_PS2 = 30,        /* the PS2's: the game's own pictures, no pictures between */
    PORT_PACING_LEAST = 60,      /* the least rate with pictures between */
    PORT_PACING_MOST = 360,      /* the most */
    PORT_PACING_SCREEN = -1,     /* port_options.frame_rate: the screen's own rate
                                    (port_pacing_rate) */
    PORT_PACING_MOMENTS_MOST = 8 /* the most pictures between in a vblank (360
                                    / 59.94 is 6, a few more for room) */
};

/* 1 when rate is one --frame-rate and settings.json take: 30, 60 to
 * PORT_PACING_MOST, or PORT_PACING_SCREEN */
int port_pacing_valid(long rate);

/* The pictures a second for the option rate (port_options.frame_rate) on a
   screen of screen_hz (0 not known): PORT_PACING_SCREEN is screen_hz (60 when
   not known), kept to 60 to PORT_PACING_MOST; with adaptive sync, kept under
   adaptive_sync_cap_hz of the screen's */
int port_pacing_rate(int rate, int screen_hz, int adaptive_sync);

/* Every picture of a vblank on one clock (origin_s + k * period_s, k any whole number), as Holyland's every picture is
   on its: the vblank's own picture, its moment own_s, vblank_s long, shown at the first tick at or after own_s
   (*own_at_s; 0 when that is past the vblank: no tick in it, the own picture left out); each tick after that one and
   before the next vblank's own picture's tick a picture between, its time in at_s and its phase from own_s in phases
   (0 to 1). Their count, at most `most`. Rates that are not a whole number of pictures a vblank (adaptive sync's
   116 on a 120 Hz screen) fell unevenly otherwise: the own pictures on the PS2's 59.94 a second and the pictures
   between on the clock, 5 and 12 ms apart in turn, the motion juddering. The own picture shows its tick's moment too
   (PortGsFrame::phase): a picture between at that phase. */
int port_pacing_clock_moments(double own_s, double vblank_s, double origin_s, double period_s, double *own_at_s,
                              float *phases, double *at_s, int most);

#ifdef __cplusplus
}
#endif

#endif
