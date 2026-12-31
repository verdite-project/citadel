/* Tooltips over the stats in the game's menus (port/platform/stat_tips.c). As a menu draws, its game code registers
   where each stat is, label, plate and number, in the coordinates it is drawn in and the part of a spread menu it
   belongs to (port/include/port/widescreen.h). The pointer resting on one shows what the stat does, in a small stone
   plate the game's side draws (work/src/game/ui/stat_tips.c). The areas are not the mouse's entries and buttons
   (port/include/port/menu_mouse.h): a click there does nothing, and those on them go first. Included by the game's own
   files: no other port header needed. Game's thread only. */
#ifndef PORT_STAT_TIPS_H
#define PORT_STAT_TIPS_H

#include <stdint.h>

/* STAT_TIP_STAMINA to _MIND and _SLASH to _SPIRIT are in the game's own order */
typedef enum {
    STAT_TIP_HP,
    STAT_TIP_MP,
    STAT_TIP_TOTAL_WEIGHT,
    STAT_TIP_STAMINA,
    STAT_TIP_VITALITY,
    STAT_TIP_STRENGTH,
    STAT_TIP_DEXTERITY,
    STAT_TIP_MAGIC,
    STAT_TIP_CONCENTRATION,
    STAT_TIP_MENTALITY,
    STAT_TIP_MIND,
    STAT_TIP_SLASH,
    STAT_TIP_BREAK,
    STAT_TIP_PIERCE,
    STAT_TIP_ELEMENT,
    STAT_TIP_SOLVENT,
    STAT_TIP_SPIRIT,
    STAT_TIP_DURABILITY,
    STAT_TIP_WEIGHT,
    STAT_TIP_COUNT
} PortStatTip;

/* ---- As the menu draws ---------------------------------------------------------------------------------------- */
/* A picture's menu begins, in a picture of that shape */
void port_stat_tips_draw_begin(int across, int down);
void port_stat_tips_area(PortStatTip stat, int section, const float rect[4]);

typedef struct {
    PortStatTip stat;
    float alpha;  /* 0 to 1 */
    int section;  /* the stat's: where its tooltip is drawn too */
} PortStatTipShown;

/* A game frame's picture has all its areas: 1 and the tooltip to draw, or 0. Once a picture. */
int port_stat_tips_show(PortStatTipShown *shown);
/* Where that tooltip goes, `width` by `height` in its part's coordinates: its top left corner */
void port_stat_tips_place(float width, float height, float *left, float *top);

/* ---- As the menu reads its input ------------------------------------------------------------------------------ */
/* `settled` and `keys` as port_menu_mouse_frame's, `dialog` 1 with a message box up */
void port_stat_tips_read(int screen, int settled, int dialog, int keys);

/* ---- Text ----------------------------------------------------------------------------------------------------- */
/* A stat's name and what it does, in the game's language: UTF-8 */
const char *port_stat_tips_name(PortStatTip stat);
const char *port_stat_tips_text(PortStatTip stat);
/* UTF-8 as the game's wide characters, at most `size` with the 0: how many */
int port_stat_tips_wide(uint16_t *out, int size, const char *text);

/* The width of a line, which ends at a newline or a 0 */
typedef float PortTipMeasure(const uint16_t *line);

/* `text` in lines no wider than `room`, into `out` (`size` characters with the 0): broken at the spaces, and between
   Japanese characters except before one that cannot begin a line. Its own newlines stay. The number of lines, and
   *widest the widest one's width. */
int port_stat_tips_wrap(uint16_t *out, int size, const uint16_t *text, float room, PortTipMeasure *measure,
                        float *widest);

/* ---- The host's side ------------------------------------------------------------------------------------------ */
/* "Stat Tooltips" with "Mouse in Menus", and no pad script (--press) */
void port_stat_tips_enable(int on);

#endif
