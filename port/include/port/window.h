/* The window (port/platform/window_sdl.c; window_none.c when built without SDL3): shows the pictures the GS scans
   out, 4:3, and reads the keyboard and the first gamepad for port_input_host_state() (port/include/port/input.h).
   Game's thread only (it is the program's main thread: the EE threads are fibers on it). */
#ifndef PORT_WINDOW_H
#define PORT_WINDOW_H

#include "port/gs_backend.h"

/* Opens the window; 0 when there is none (built without SDL3, or SDL could not make one: it says why). With gpu (the
   renderer's device, port/include/port/gs_backend.h) the window draws with SDL's Vulkan renderer on it, so it can
   show pictures left on the GPU (port_window_takes_images); without, or when that does not work (it says why), with
   SDL's own choice of renderer. */
int port_window_open(const PortGsDevice *gpu);
/* Closes it, if open: before the device it draws on goes. */
void port_window_close(void);
/* 1 while the window is open. */
int port_window_is_open(void);
/* 1 when the window draws on the renderer's device: give it pictures as PORT_GS_IMAGE */
int port_window_takes_images(void);
/* Shows a picture (its image when frame gave PORT_GS_IMAGE, else its pixels when it has a size) and handles the
   window's events (closing it ends the program). While the developer menu holds the game
   (port/include/port/dev_menu.h) it does not return: it keeps showing the picture, with the menu, until let go. */
void port_window_present(const PortGsFrame *frame);
/* Shows a picture between (port/include/port/gs_backend.h's PortGsRenderer::take_picture) with the overlays and the
   developer menu as last drawn. No events are handled and nothing the menu does is done: it may be called while the
   game is between vblanks. */
void port_window_present_later(const PortGsImage *image);
/* (the game's thread) The renderer's picture images let go of: their textures destroyed (its GPU work done first),
   nothing shown until the next picture. Before the renderer makes its images again (PortGsRenderer::set_scale). */
void port_window_forget_pictures(void);
/* The window's events handled (closing it ends the program) and, while the developer menu holds the game, the
   picture kept shown with the menu: port_window_present's without a picture to show (its picture comes at its time). */
void port_window_poll(void);
/* (the game's thread, as it waits for a time, port_gs_wait_until, and as it works, the kernel's advance_to)
   Instant mouse look's readings of the mouse
   (port/include/port/mouse_lead.h), as Holyland's port_controls_sample_mouse: while the window holds the mouse with
   instant mouse look on, at most every PORT_WINDOW_MOTION_EVERY_S the system's events are taken in, the mouse's motion
   among them handled and the hand read as it is then; the other events wait for the vblank's (port_window_present).
   1 while it reads (the caller then waits no longer than PORT_WINDOW_MOTION_EVERY_S at a time), 0 when it does not. */
#define PORT_WINDOW_MOTION_EVERY_S 0.0005
int port_window_read_motion(void);
/* The last picture shown, at its own size (read back from the GPU when it was shown from there): the developer
   menu's screenshot. NULL when there is none. Valid until the next present. */
const PortGsFrame *port_window_picture(void);
/* The window as the next present shows it (the picture, the overlays and the developer menu) written to the captures
   folder (port/include/port/captures.h) as shot_<vblank>_<time>.png: --debug-at shot@V. Without a window: said so. */
void port_window_request_shot(void);
/* The pictures the window showed in the last second (the profiler's "shown a second"); 0 without a window */
double port_window_pictures_per_second(void);
/* How the picture is scaled to the window: 1 sharp (each pixel a block), 0 smooth (bilinear, the default). */
int port_window_sharp(void);
void port_window_set_sharp(int sharp);
/* The window over the whole screen (1; F11 changes it) or a window (0, the default). */
int port_window_fullscreen(void);
void port_window_set_fullscreen(int fullscreen);
/* VSync (1) or not (0) from now on: port_options.vsync set, and each present waits for a refresh while it or
   port_options.adaptive_sync is on (the player menu's rows) */
void port_window_set_vsync(int vsync);
/* What a problem report says of the window (port/include/port/problem_report.h), a fact a line into out (size
   bytes, always ended): SDL's version, the video driver, each display, the window, the sound driver, the
   controllers. Without SDL: that there is none. */
void port_window_facts(char *out, size_t size);
/* Opens a link (https:// or file://) in the system's browser or file manager; 0 when it could not (it says why) */
int port_window_open_url(const char *url);
/* How large the window shows the picture, in its pixels; 0, with nothing written, without a window. The game's thread. */
int port_window_picture_size(int *width, int *height);
/* (tests: --debug-at window-720, window-1440) The window made this large, as if its edge was dragged */
void port_window_set_size(int width, int height);
/* The way out closing the window takes, at its next events (the player menu's Quit to Desktop) */
void port_window_ask_quit(void);
/* The screen's refreshes a second as the system names it, rounded; 0 when not known (no window) */
int port_window_refresh_hz(void);
/* With --vsync or --adaptive-sync: when the screen refreshes, from the times its presents returned at
   (port/include/port/refresh_clock.h). Of every `every`-th refresh (1: each): 1, with one's time into at_s and the
   time from one to the next into period_s, once the clock is sure of them; else 0. */
int port_window_refresh(int every, double *at_s, double *period_s);

#endif
