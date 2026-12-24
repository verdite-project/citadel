/* Where a quick load is taken (docs/QUICK_SAVES.md): pure, so that it is tested without the game
   (tests/quick_load_rules_test.c). Asked once a vblank while a load waits (port/platform/quicksave.c). */
#ifndef PORT_QUICK_LOAD_RULES_H
#define PORT_QUICK_LOAD_RULES_H

/* A game that has not looked at the load for this long (its frames ask port_quick_wanted) is in a loop of its own: a
   loading screen, a movie, the staff roll */
#define PORT_QUICK_UNSEEN_VBLANKS 8

typedef enum {
    PORT_START_NONE,   /* there is none, and there will be none (this renderer takes no states...) */
    PORT_START_COMING, /* the program is still starting: its first menu frame takes it */
    PORT_START_READY,
} PortStartPoint;

typedef enum {
    PORT_QUICK_LOAD_HOLD_CARD,  /* a memory card save is being written: after it */
    PORT_QUICK_LOAD_HOLD_START, /* the program is still starting: after it */
    PORT_QUICK_LOAD_EXACT,      /* try its exact state, now */
    PORT_QUICK_LOAD_ASK_GAME,   /* the save image: the game takes it at its next frame, if it can */
    PORT_QUICK_LOAD_FROM_START, /* the save image, the game put back to its start point first, now */
} PortQuickLoadStep;

typedef struct {
    int card_writing;     /* port_mc_write_under_way */
    PortStartPoint start; /* port_state_start_point */
    int exact_tried;      /* its exact state was tried, and could not be used */
    int declined;         /* the game looked and could not take it where it is */
    int movie;            /* a movie is playing */
    unsigned long long unseen_vblanks; /* since the game last looked (or the load was asked for) */
} PortQuickLoadView;

PortQuickLoadStep port_quick_load_step(const PortQuickLoadView *view);

#endif
