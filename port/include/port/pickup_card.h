/* The pick-up card (port/platform/pickup_card.c): while the player holds an item up to take it or put it back, its
   name, the game's own description and its figures, on the stat tooltips' plate. The game's side is
   work/src/game/ui/pickup_card.c, which reads the item and draws. Only what the game's menus show of an item once it
   is carried. Included by the game's own files: no other port header needed but the stats' names. Game's thread only. */
#ifndef PORT_PICKUP_CARD_H
#define PORT_PICKUP_CARD_H

#include "port/stat_tips.h"

#define PICKUP_CARD_ROWS 18
#define PICKUP_CARD_VALUE 24
#define PICKUP_CARD_CARRIED STAT_TIP_COUNT /* a row's name that is no stat's: how many are carried */

/* An item's figures as the menus show them */
typedef struct {
    int stats[8];       /* what armour adds to the attributes */
    int values[6];      /* a weapon's attack, armour's own six */
    int max_durability; /* 0: it has none */
    char weight[16];    /* of one, as the menus print it; "0.0" or "": left out */
    int carried;        /* how many are, 0 for equipment */
    int rounds;         /* an ammunition's loose rounds, -1: it is none */
} PortCardItem;

typedef struct {
    int name; /* a PortStatTip, or PICKUP_CARD_CARRIED */
    char value[PICKUP_CARD_VALUE];
} PortCardRow;

/* The item's rows, those of 0 left out: how many */
int port_pickup_card_rows(const PortCardItem *item, PortCardRow rows[PICKUP_CARD_ROWS]);
/* A row's name in the game's language, UTF-8 */
const char *port_pickup_card_name(int name);

/* The card's alpha (0 to 1), once a game frame of play with the player's hand: `reach` (1 to 15 on its way to the item
   and while it holds it) and `back` (1 to 15 after the answer); 0 and 0 with nothing held */
float port_pickup_card_alpha(int reach, int back);

/* "Pick-Up Card" (port_options.pickup_card); under a pad script (--press) only when --pickup-card asks for it */
int port_pickup_card_on(void);

/* (developers) --hold-item V:ITEM: the player holds that item up from vblank V. The item once, else 0 */
int port_pickup_card_add_test(const char *arg);
int port_pickup_card_test(void);

#endif
