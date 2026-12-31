/* The save slots for the game's own screens (port/platform/saves.c): the Load and Save screens and New Game's choice
   of a slot (the patched game's src/game/ui/save_screen.c; docs/QUICK_SAVES.md). Everything is asked by slot and
   place, never kept by the game: a save state taken with a screen open may come back after the files have changed.
   Included by the game's own files: no other port header needed than save_slots.h. Game's thread only. */
#ifndef PORT_SAVES_H
#define PORT_SAVES_H

#include <stddef.h>
#include <stdint.h>

#include "port/save_slots.h"

#ifdef __cplusplus
extern "C" {
#endif

/* At a start: the saves of before the slots are brought in (port/include/port/save_import.h); their slot becomes the
   current one if there was none and `choose` */
void port_saves_start(int choose);

/* 0 with --card: the game's own memory card menus */
int port_saves_on(void);

/* The folders are read again: as a screen opens, and after a change */
void port_saves_reread(void);
/* 1 when any slot has a save */
int port_saves_any(void);

typedef struct {
    int slot;
    int current;
    int count;     /* its saves */
    int whole;     /* 1: `newest` is its newest save; 0: it has none that can be loaded */
    PortSave newest;
    char name[32];
} PortSaveSlot;

/* The slots with saves, in order */
int port_saves_slots(void);
int port_saves_slot(int index, PortSaveSlot *out);
/* A slot by its number, with saves or without */
void port_saves_slot_of(int slot, PortSaveSlot *out);
/* The slot after `slot` (step 1) or before it (-1) for a new save: those with saves, the current one, and a new one
   after them, round and round */
int port_saves_slot_next(int slot, int step);

/* A slot's saves: the quick saves, newest first, then the save points', newest first; or one kind's */
int port_saves_count(int slot, int kind);
int port_saves_at(int slot, int kind, int index, PortSave *out);

/* 1 when a quick save's exact state is one this program loads */
int port_saves_exact(const PortSave *save);
/* A save's picture: its RGB, `*width` by `*height` pixels, or NULL */
const uint8_t *port_saves_picture(const PortSave *save, int *width, int *height);
/* "2026-12-30 23:30", the computer's time */
void port_saves_date(int64_t time, char *out, size_t size);

/* The save point's picture, before its screen covers it */
void port_saves_take_picture(void);
/* None for the next save (after the ending: the last one taken is an earlier save's) */
void port_saves_no_picture(void);
/* The game's save image as the slot's save `number` (0: a new one): 1 when written. The slot becomes the current one. */
int port_saves_write(int slot, int number, const void *image, size_t size, const PortQuickInfo *info);
int port_saves_delete(const PortSave *save);
int port_saves_delete_slot(int slot);

/* Asks for a load, as F4's (port/include/port/quicksave.h): the game is replaced at a later vblank, or
   port_quick_load_failed says that it was not */
void port_saves_load(const PortSave *save);

/* New Game's slot, kept until the new game begins; `clear`: its saves go then. A load forgets it. */
void port_saves_choose_new(int slot, int clear);
void port_saves_forget_new(void);
/* The new game begins */
void port_saves_new_game(void);

/* A line of text of these screens, in the game's language: UTF-8 (port/platform/saves_text.c) */
typedef enum {
    SAVES_TEXT_LOAD,
    SAVES_TEXT_SAVE,
    SAVES_TEXT_NEW_GAME,
    SAVES_TEXT_NEW_SAVE,
    SAVES_TEXT_NEW_SLOT,
    SAVES_TEXT_QUICK_SAVE,
    SAVES_TEXT_SAVE_POINT,
    SAVES_TEXT_CURRENT,
    SAVES_TEXT_NO_SAVES,
    SAVES_TEXT_ONE_SAVE,
    SAVES_TEXT_COUNT_SAVES, /* %d */
    SAVES_TEXT_DAMAGED,
    SAVES_TEXT_NO_PICTURE,
    SAVES_TEXT_TIME,
    SAVES_TEXT_CUNES,
    SAVES_TEXT_AGAIN,       /* a New Game+ */
    SAVES_TEXT_EXACT,
    SAVES_TEXT_NEW_SAVE_INFO,
    SAVES_TEXT_NEW_SLOT_INFO,
    SAVES_TEXT_ASK_OVERWRITE,
    SAVES_TEXT_ASK_DELETE,
    SAVES_TEXT_ASK_DELETE_SLOT, /* %s, %d */
    SAVES_TEXT_ASK_CLEAR,       /* %s, %d */
    SAVES_TEXT_HELP_SLOTS,
    SAVES_TEXT_HELP_LOAD,
    SAVES_TEXT_HELP_SAVE,
    SAVES_TEXT_HELP_NEW,
    SAVES_TEXT_COUNT
} PortSavesText;

const char *port_saves_text(PortSavesText id);

#ifdef __cplusplus
}
#endif

#endif
