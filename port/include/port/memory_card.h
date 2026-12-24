/* The memory card (port/sdk/libmc.c) and the loads that may come at any moment (docs/QUICK_SAVES.md, "Where a load
   is taken"): a save being written is never cut short; a file being read is let go. The game's thread. */
#ifndef PORT_MEMORY_CARD_H
#define PORT_MEMORY_CARD_H

#ifdef __cplusplus
extern "C" {
#endif

/* The game's save menu, at each frame of a save (its several files are one save: the slot is marked broken until
   the last) and of a format: a write is under way, until PORT_MC_WRITE_VBLANKS after the last call */
#define PORT_MC_WRITE_VBLANKS 8
void port_mc_writing(void);
/* 1 while a write is under way: called lately, or a file is open for writing */
int port_mc_write_under_way(void);
/* (a state is about to replace the game) Closes the files the game was reading */
void port_mc_let_go(void);

#ifdef __cplusplus
}
#endif

#endif
