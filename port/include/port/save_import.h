/* The saves of before the save slots, brought into one (port/platform/save_import.c; docs/QUICK_SAVES.md, "Saves of
   earlier versions"): the memory card's as save points' saves, the newest three quick saves with their exact states.
   Copies: the card and quicksaves/ stay as they are. */
#ifndef PORT_SAVE_IMPORT_H
#define PORT_SAVE_IMPORT_H

/* Once, at a start: the slot they went to, 0 when there was nothing to bring or it was done before, -1 when it could
   not be done (tried again at the next start) */
int port_save_import(void);

#endif
