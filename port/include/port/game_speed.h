/* Game speed (Holyland's --game-speed): the whole game's clock runs faster than the PS2's while the play simulates,
   1x to 2x in quarters. At 1.5x a second of the game passes in two thirds of a second of the host: every vblank,
   timer, animation and control that much faster. Pauses, messages, menus, fades and movies keep the PS2's 1x: the
   game's side marks each frame of play with the player in control (port_clock_played, in the patched game loop; the
   same test quick saves use) and each other frame stopped, and the speed holds only while the mark is recent. The
   music and the sounds keep their own, normal speed (each vblank mixes the host's share of samples:
   port_game_speed_audio_frames). --fast holds the game to no clock, and the speed then does nothing.

   --game-speed N (this run's, whatever settings.json says), settings.json's "game_speed" and the developer menu
   set it. The pictures stay at the host's rate: the vblanks over it show no picture of their own
   (port/platform/gs.c), so that VSync does not slow the game.

   port/platform/game_speed.c; the game's thread only, as the kernel's vblanks. */
#ifndef PORT_GAME_SPEED_H
#define PORT_GAME_SPEED_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    PORT_GAME_SPEED_LEAST_Q = 4,      /* the speeds in quarters: 4 the PS2's 1x */
    PORT_GAME_SPEED_MOST_Q = 8,       /* 2x */
    PORT_GAME_SPEED_SLACK_VBLANKS = 6 /* the play's frames come a vblank or two apart: a tenth of a second of slack */
};

/* The speed asked for, in quarters (port_options.game_speed_q), from a number: 1 to 2, to the nearest quarter. 0 when
   speed is out of that range. */
int port_game_speed_quarters(double speed);

/* The game's side, once a frame: the play simulates now (the player in control) or it does not */
void port_clock_played(void);
void port_clock_stopped(void);

/* The speed now, in quarters: port_options.game_speed_q while the play simulates (played within
   PORT_GAME_SPEED_SLACK_VBLANKS of this vblank) and not --fast, else 4 (1x) */
int port_game_speed_now_q(void);
/* The same as a factor (1.0 to 2.0), and the host's seconds a vblank takes at it */
double port_game_speed_now(void);
double port_vblank_wall_seconds(void);

/* (pure) 1 when the play simulates at vblank: played_vblank, the last vblank marked played (0: none, or stopped
   since), within PORT_GAME_SPEED_SLACK_VBLANKS of it */
int port_game_speed_simulating(uint64_t played_vblank, uint64_t vblank);

/* (pure) The sound's samples to mix this vblank at speed_q quarters, rate_hz a second and vblank_hz_x100 vblanks a
   hundred seconds (5994): the host's share of a vblank, so the sound keeps real time. *remainder carries the
   fraction over (start it at 0). */
uint32_t port_game_speed_audio_frames(uint32_t rate_hz, uint32_t vblank_hz_x100, int speed_q, uint32_t *remainder);

#ifdef __cplusplus
}
#endif

#endif
