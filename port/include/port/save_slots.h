/* The save slots (port/platform/save_slots.c; docs/QUICK_SAVES.md), as Zeptar's: a slot is a playthrough, a folder
   <saves>/slotNN with

     slot.ini               its name, when it was made and last played
     quick/q0 q1 q2         the last three quick saves: q0.staquick, its exact state q0.stastate, its explored maps
                            q0.staquick.automap and its picture q0.stathumb
     saves/s0001 ...        the save points' saves, as many as the player makes: s0001.stasave, no exact state

   One slot is the current one (settings.json's "save_slot"): what is saved goes there. A slot's folder is made by
   its first save. On the game's thread. */
#ifndef PORT_SAVE_SLOTS_H
#define PORT_SAVE_SLOTS_H

#include <stddef.h>
#include <stdint.h>

#include "port/quicksave.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PORT_SAVE_SLOT_MOST 9999
#define PORT_SAVE_RING 3        /* a slot's quick saves */
#define PORT_SAVE_NAME_MOST 24  /* a slot's name, in characters */

enum { PORT_SAVE_ANY = -1, PORT_SAVE_QUICK, PORT_SAVE_POINT };

typedef struct {
    int slot;
    int kind;    /* PORT_SAVE_ */
    int number;  /* 0 to 2 of the ring, 1 and up of the save points' */
    int damaged; /* it cannot be loaded, and info says nothing */
    PortQuickInfo info;
} PortSave;

/* <saves>, the memory card's folder too (saves/mc0): the data folder's, or --saves DIR */
const char *port_saves_root(void);

/* The current slot, and another made current (kept in settings.json) */
int port_save_slot(void);
void port_save_slot_make_current(int slot);

/* The slots that have a folder, in order: how many, at most `most` */
int port_save_slot_list(int *slots, int most);
int port_save_slot_used(int slot);
int port_save_slot_has_saves(int slot);
/* The first number with no folder, and the first with no saves (a new playthrough's) */
int port_save_slot_unused(void);
int port_save_slot_fresh(void);
/* "Slot 3", or the name the player wrote in its slot.ini */
void port_save_slot_name(int slot, char *out, size_t size);
/* The slot was played: slot.ini's last_played (made with the slot's first save) */
void port_save_slot_played(int slot);
/* The folder and all in it: 1 when it is gone */
int port_save_slot_delete(int slot);

/* A save's file, its folders made (`make`): 1, or 0 */
int port_save_path(char *out, size_t size, int slot, int kind, int number, int make);
/* The slot and place a file is in, by its path: 1, or 0 for a file elsewhere */
int port_save_of_path(const char *path, PortSave *save);

/* A slot's saves read and checked: the quick saves, newest first, then the save points', newest first. *list is to be
   freed. How many. */
int port_save_list(int slot, int kind, PortSave **list);
/* The newest whole one of a list, or -1 */
int port_save_newest(const PortSave *list, int count, int kind);
/* Where the next quick save goes: a place that is empty or damaged, else the oldest's */
int port_save_ring_next(int slot);
/* The next save point's save's number */
int port_save_next_number(int slot);
/* PortQuickInfo.order for the slot's next save */
uint32_t port_save_next_order(int slot);
/* A save and what is beside it: 1 when it is gone */
int port_save_delete(int slot, int kind, int number);

/* The names in a folder: `take` for each but "." and "..". 0 when there is no such folder */
int port_folder_names(const char *folder, void (*take)(const char *name, void *arg), void *arg);

/* A folder with its files and its folders' files: 1 when it is gone (or never was) */
int port_folder_remove(const char *folder);

#ifdef __cplusplus
}
#endif

#endif
