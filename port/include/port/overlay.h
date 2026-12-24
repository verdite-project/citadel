/* The overlays over the game's picture, in RmlUi (port/ui/overlay.cpp; third_party/rmlui), as Holyland draws its
   player menu and profiler: the player menu (F1 or L3 + R3, port/ui/player_menu.hpp, docs/PLAYER_MENU.md), the
   profiler (Shift+P, port/ui/profiler_overlay.hpp, docs/PROFILING.md) and notices (a line or two near the foot for a
   few seconds: the flash recorder's, F8). Drawn with the window's SDL_Renderer over the picture and under the
   Shift+F1 developer menu (which stays Dear ImGui).

   The game's thread (the window's: port_window_present, under port_gs_vblank). Without a window there are no
   overlays: window_none.c's stand-ins log the notices and do nothing else. */
#ifndef PORT_OVERLAY_H
#define PORT_OVERLAY_H

#ifdef __cplusplus
extern "C" {
#endif

/* After the window and its renderer are made (SDL_Window *, SDL_Renderer *): 0 when the overlays are ready */
int port_overlay_init(void *sdl_window, void *sdl_renderer);
/* Before the renderer and the window go */
void port_overlay_shutdown(void);

/* The window's event loop gives each event here after the developer menu: 1 when an overlay took it (Shift+P, and
   the profiler's other Shift keys while it shows), which the game then does not see. */
int port_overlay_event(const void *sdl_event);

/* After the picture was drawn into the window's renderer, before the developer menu and the present */
void port_overlay_draw(void);
/* For a later picture: the overlays drawn again as port_overlay_draw last drew them, but the automap where the player
   is by now */
void port_overlay_draw_again(void);

/* A notice: text (a line, or two split by '\n') near the foot of the picture for that many seconds, in place of the one
   showing. Logged as well, with or without a window. */
void port_overlay_notice(const char *text, double seconds);

/* While the player menu or the full map is open the game sees no input (port_input_host_state) and, opened by the player, stands
   still (the window's hold_game; opened by port_overlay_menu_show it goes on, for --debug-at's pictures) */
int port_overlay_holds_input(void);
int port_overlay_holds_game(void);
/* The player menu opened on the section of that id (display, graphics, gameplay, report; NULL: where it was), or
   closed if open; and one of its inputs by name while it is open (up, down, left, right, confirm, back, next_tab,
   previous_tab). --debug-at's. */
void port_overlay_menu_show(const char *tab_id);
void port_overlay_menu_press(const char *input);
/* The first-start setup opened on its first page, as at a first start (--debug-at's; the game goes on) */
void port_overlay_menu_setup(void);

/* The full map's inputs by name while it is open (close, zoom-in, zoom-out, floor-up, floor-down, fit, next, previous):
   --debug-at's */
void port_overlay_automap_press(const char *input);

/* The profiler: shown or not */
int port_overlay_profiler_shown(void);
void port_overlay_profiler_show(int shown);
/* Its keys as if pressed with Shift (--debug-at): 'H' starts or stops a profile run, 'U' the timeline's picture... */
void port_overlay_profiler_key(char key);

#ifdef __cplusplus
}
#endif

#endif
