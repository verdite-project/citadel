/* The Shift+F1 developer menu (port/ui/dev_menu.cpp, docs/DEV_MENU.md): Dear ImGui over the game's picture, in the window's
   SDL_Renderer, for working on the port: pausing and stepping the game, the player and the game's menus, the pad as the
   game reads it, the sound lines, the EE threads, the picture, and the log. Modelled on Zeptar's F1 menu.

   Everything runs on the game's thread, at the vblank (port_window_present, under port_gs_vblank), in the host's
   float mode. Without a window there is no menu: every call below then does nothing and holds nothing. */
#ifndef PORT_DEV_MENU_H
#define PORT_DEV_MENU_H

#include <stdint.h>

#include "port/gs_backend.h"

#ifdef __cplusplus
extern "C" {
#endif

/* --dev-menu-shot TAB@VBLANK[,...] (port/platform/main_host.c): at that vblank the menu opens on TAB (a tab's name,
   any case) and a few pictures later the window, the menu over the game, is written to dev_TAB_VBLANK.png in the
   working folder; then the menu closes. Needs the window. 1 when understood (at most 16 shots). */
int dev_menu_add_shots(const char *spec);

/* After the window and its renderer are made (SDL_Window *, SDL_Renderer *): 0 when the menu is ready. */
int dev_menu_init(void *sdl_window, void *sdl_renderer);
/* Before the renderer and the window go. */
void dev_menu_shutdown(void);

/* The window's event loop gives every event here first: 1 when the menu took it. Shift+F1 opens
   and closes it (F1 while it is open too: F1 alone and L3 + R3 are the player menu's), Pause pauses and resumes the game; while it is open it takes every key, mouse and controller
   event. */
int dev_menu_event(const void *sdl_event);

/* The pad's buttons (PAD_*) as the game may see them: none while the menu is open, and after it closes none of those
   still held from the menu until they are let go. */
uint16_t dev_menu_pad_filter(uint16_t held);
/* 1 while the menu is open (the game's sticks stay centred). */
int dev_menu_holds_input(void);

/* 1 while the game is to stand still at this vblank: paused (the Pause key, Run > Pause), or the menu open with
   Run > Pause While Open on. A step asked for in the menu lets that many vblanks through: each such call gives 0
   once. The window keeps presenting the last picture, with the menu, while it gives 1. */
int dev_menu_holds_game(void);

/* After the picture was drawn into the window's renderer, before it is presented: the menu and the overlays.
   picture is the last picture scanned out (its pixels stay the caller's), for the menu's screenshot; it may be
   0 x 0. */
void dev_menu_draw(const PortGsFrame *picture);
/* For a later picture: the menu drawn again as dev_menu_draw last drew it, nothing in it done */
void dev_menu_draw_again(void);

#ifdef __cplusplus
}
#endif

#endif
