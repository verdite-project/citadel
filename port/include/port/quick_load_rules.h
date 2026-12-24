/* Where a quick load is taken (docs/QUICK_SAVES.md): pure, so that it is tested without the game
   (tests/quick_load_rules_test.c). Asked once a vblank while a load waits (port/platform/quicksave.c). */
#ifndef PORT_QUICK_LOAD_RULES_H
#define PORT_QUICK_LOAD_RULES_H

typedef enum {
    PORT_START_NONE,   /* there is none, and there will be none (this renderer takes no states...) */
    PORT_START_COMING, /* the program is still starting: its first menu frame takes it */
    PORT_START_READY,
} PortStartPoint;

typedef enum {
    PORT_QUICK_LOAD_HOLD_CARD,  /* a memory card save is being written: after it */
    PORT_QUICK_LOAD_HOLD_START, /* the program is still starting: after it */
    PORT_QUICK_LOAD_EXACT,      /* try its exact state, now */
    PORT_QUICK_LOAD_FROM_START, /* the save image, the game put back to its start point first, now */
    PORT_QUICK_LOAD_ASK_GAME,   /* the save image with no start point: the game takes it once it can where it is */
} PortQuickLoadStep;

typedef struct {
    int card_writing;     /* port_mc_write_under_way */
    PortStartPoint start; /* port_state_start_point */
    int exact_tried;      /* its exact state was tried, and could not be used */
} PortQuickLoadView;

PortQuickLoadStep port_quick_load_step(const PortQuickLoadView *view);

#endif
