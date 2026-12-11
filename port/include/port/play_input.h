/* The play actions for the game's player code (port/include/port/play_controls.h, port/platform/play_input.c), which
   cannot include port/controls.h (its PAD_ names are port/input.h's, and the game has its own). Game's thread. */
#ifndef PORT_PLAY_INPUT_H
#define PORT_PLAY_INPUT_H

/* The frame the game last read (Player_MapControls): the twelve amounts in PlayerAxis's order, and the pad's bits
   held and pressed for the button actions (as the game's PAD_*). Returns 0, writing nothing, when a pad script plays
   (--press): then the game maps the pad itself, as Type 4. */
int port_play_input(float axis[12], unsigned *pressed, unsigned *held);

#endif
