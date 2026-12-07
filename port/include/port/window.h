/* The window (port/platform/window_sdl.c; window_none.c when built without SDL3): shows the pictures the GS scans
   out, 4:3, and reads the keyboard and the first gamepad for port_input_host_state() (port/include/port/input.h).
   Game's thread only (it is the program's main thread: the EE threads are fibers on it). */
#ifndef PORT_WINDOW_H
#define PORT_WINDOW_H

#include "port/gs_backend.h"

/* Opens the window; 0 when there is none (built without SDL3, or SDL could not make one: it says why). */
int port_window_open(void);
/* 1 while the window is open. */
int port_window_is_open(void);
/* Shows a picture and handles the window's events (closing it ends the program). */
void port_window_present(const PortGsFrame *frame);

#endif
