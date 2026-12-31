/* --key (developers): a script of keys, mouse buttons and controller inputs held through the bindings, for runs with
   no window. --press holds the pad's buttons as the game reads them; --key goes the way a player's hand does: through
   the table, the fixed keys and the play actions (port/include/port/controls.h). Game's thread only. */
#ifndef PORT_KEY_SCRIPT_H
#define PORT_KEY_SCRIPT_H

/* One --key: "VBLANK:INPUT[:HOLD]", held from that vblank for HOLD vblanks (6). INPUT is a key by SDL's name ("E",
   "Return", "Left Shift"), or settings.json's name of an input with a full stop for its colon ("mouse.left", "pad.a",
   "trigger.lefttrigger", "stick.left_up"; not the wheel). 1 when it was understood (at most 1024). */
int port_key_script_add(const char *spec);
/* 1 when the run has any */
int port_key_script_any(void);
/* (port/sdk/libpad.c, each vblank, before the devices are read) */
void port_key_script_at(long long vblank);
/* Whether the script holds the binding (BINDING_*) now */
int port_key_script_down(int binding);
/* The device whose input the script began to hold at this vblank: 0 none, 1 the keyboard or the mouse, 2 a controller */
int port_key_script_device(void);
/* An input by a key's name or settings.json's (as --key has it): 1 when understood (--bind) */
int port_key_script_input(const char *name, int *binding);

#endif
