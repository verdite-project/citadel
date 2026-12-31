/* The play actions for the game's player code (port/include/port/play_controls.h, port/platform/play_input.c), which
   cannot include port/controls.h (its PAD_ names are port/input.h's, and the game has its own). Game's thread. */
#ifndef PORT_PLAY_INPUT_H
#define PORT_PLAY_INPUT_H

/* The frame the game last read (Player_MapControls): the twelve amounts in PlayerAxis's order, and the pad's bits
   held and pressed for the button actions (as the game's PAD_*). Returns 0, writing nothing, when a pad script plays
   (--press), and while an item just picked up waits to be taken or put back (`asking`), which is a prompt and has the
   menus' keys: then the game maps the pad itself, as Type 4. */
int port_play_input(float axis[12], unsigned *pressed, unsigned *held, int asking);

/* What the player code multiplies a turn or a look by, given its PlayerAxis (PLAYER_AXIS_TURN_RIGHT, _TURN_LEFT,
   _LOOK_UP, _LOOK_DOWN): Stick Turn Speed when a stick gave that amount, else 1 (keys, buttons, a pad script). It is
   the speed that changes, not the amount, so the game's dead zones stay where they are. */
float port_play_view_speed(int player_axis);

#endif
