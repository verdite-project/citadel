/* A gun or bow on the mouse: the button on L1 fires and the one on R1 puts it away, the PS2's two turned around
   (Control Types 3 and 4), so that the left button fires. A controller's and the keyboard's are as the PS2. For the
   game's code, which cannot include port/controls.h (its PAD_ names are port/input.h's, and the game has its own). */
#ifndef PORT_MOUSE_FIRE_H
#define PORT_MOUSE_FIRE_H

/* 1 when L1 or R1 was last pressed by a mouse button */
int port_mouse_fire(void);

#endif
