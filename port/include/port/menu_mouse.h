/* The mouse in the game's menus (port/platform/menu_mouse.c). As a menu draws, its game code registers what can be
   picked: the entries, arrows, sliders and prompts, each a rectangle in the coordinates it is drawn in and the part of
   a spread menu it belongs to (port/include/port/widescreen.h). Each game frame the pointer, the left button and the
   wheel are read against the last picture's, and the menu's own input code asks what they did: the row to put its
   cursor on, a confirmation, a step. So the entries are where they are drawn, and every move and confirmation goes
   through the game's own code (work/src/game/ui/menu_mouse.c). Included by the game's own files: no other port header
   needed. Game's thread only. */
#ifndef PORT_MENU_MOUSE_H
#define PORT_MENU_MOUSE_H

#include <stdint.h>

/* What an entry is of: a rolling list (ui_anims' index), or one of these */
enum {
    MENU_MOUSE_SAVES = 24, /* the save files' list */
    MENU_MOUSE_CARDS,      /* the two memory cards */
    MENU_MOUSE_SLOTS,      /* the equipment's and the shop's body slots */
    MENU_MOUSE_POINTS,     /* the attributes points are given to */
    MENU_MOUSE_ANSWERS,    /* the game over screen's two */
    MENU_MOUSE_GROUPS
};

/* ---- As the menu draws ---------------------------------------------------------------------------------------- */
/* A picture's menu begins, in a picture of that shape, and is done: what was registered between them replaces the last
   picture's */
void port_menu_mouse_draw_begin(int across, int down);
void port_menu_mouse_draw_end(void);
/* An entry; `live` 0 while it moves or shows only: it is no click's yet */
void port_menu_mouse_entry(int group, int index, int section, const float rect[4], int live);
/* A button: the pad's `bits` on a click, or at once and again while held (`repeats`: an arrow) */
void port_menu_mouse_button(unsigned bits, int repeats, int section, const float rect[4]);
/* A slider, set to where the pointer is on it from the press to the release */
void port_menu_mouse_slider(int index, int section, const float rect[4]);

/* ---- As the menu reads its input ------------------------------------------------------------------------------ */
/* A game frame of the menus: `screen` tells one from the next, `settled` is 1 when it takes input, `picks` when it has
   something to pick (else a left click anywhere confirms, as Return), `keys` when a key or the controller gives a
   press. The pad bits of the buttons clicked. */
unsigned port_menu_mouse_frame(int screen, int settled, int picks, int keys);
/* The entry the cursor is to go to, or -1. *confirm is 1 once the cursor is on an entry clicked. */
int port_menu_mouse_pick(int group, int cursor, int *confirm);
/* The entry clicked, or -1: for those a pointer passing over does not choose */
int port_menu_mouse_click(int group);
/* The slider being dragged and how far along it (0 to 1), or -1 */
int port_menu_mouse_drag(float *along);
/* A notch of the wheel taken from those waiting: -1 up, 1 down, 0 none */
int port_menu_mouse_wheel(void);

/* A list stands still under the pointer: with its cursor put on `row` by the mouse, it stays rolled to `centre` until
   something else moves the cursor (which was on `from`) */
void port_menu_mouse_hold(int group, int from, int row, int centre);
/* Where the list is rolled to with its cursor there: `cursor`, unless it is held */
int port_menu_mouse_centre(int group, int cursor);
/* The row a list is held for, or -1 */
int port_menu_mouse_held(int group);
void port_menu_mouse_let_go(int group);

/* ---- The host's side ------------------------------------------------------------------------------------------ */
/* The picture's coordinates here are the PS2's frame spread over the whole picture: 640 across, 448 down */
#define MENU_MOUSE_WIDTH 640.0f
#define MENU_MOUSE_HEIGHT 448.0f

/* "Mouse in Menus", and no pad script (--press) */
void port_menu_mouse_enable(int on);
/* The pointer moved to x, y; the left button went down or up there */
void port_menu_mouse_moved(float x, float y);
void port_menu_mouse_left(int down, float x, float y);
/* The pointer is something else's (the F1 menu's, another window's): a press under way is dropped */
void port_menu_mouse_away(void);
/* `notches` of the wheel (down: positive) at now_ms: 1 when they are the menus' or nobody's, 0 when play's. A spin
   goes on being whose it was at its first notch: one that goes on as a menu opens or closes does nothing there. */
int port_menu_mouse_turned(int notches, uint64_t now_ms, int in_menus);
/* 1 when the left button is the pointer's on this screen, and so not a confirmation wherever it is clicked */
int port_menu_mouse_takes_left(void);

/* A menu part's x in the picture, `section` a PORT_WIDESCREEN_* (widescreen.h's port_menu_place) */
float port_menu_mouse_picture_x(int across, int down, int section, float x);

/* ---- The tooltips' (port/include/port/stat_tips.h) -------------------------------------------------------------- */
/* Where the pointer is in the picture: 0 when it is away */
int port_menu_mouse_at(float *x, float *y);
/* 1 when something else than the attributes' rows can be picked there, in the last picture done */
int port_menu_mouse_covers(float x, float y);

#endif
