/* Cheats (the player menu's Cheats tab), as Holyland's (its port/include/port/cheats.h): switches that hold while they
   are on, and gifts, one-off changes to the player's things that last as any progress does and are kept by a save
   made after them. The switches are never saved: each start has them all off.

   The menu asks for a gift (port_cheat_ask); the game gives it in play, at the end of a frame (the patched game's
   src/game/player/cheats.c), so nothing changes under a menu being built or a frame being drawn.

   All of it is on the game's thread, which the menu runs on too. */
#ifndef PORT_CHEATS_H
#define PORT_CHEATS_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PORT_CHEAT_INVINCIBLE,      /* --invincible: no HP lost and no ailment caught; a fall out of the world still kills */
    PORT_CHEAT_ENEMIES_IGNORE,  /* --enemies-ignore: no creature notices the player */
    PORT_CHEAT_NO_WEIGHT_LIMIT, /* --no-weight-limit: what is carried never slows or hurts */
    PORT_CHEAT_SWITCH_COUNT
} PortCheatSwitch;

int port_cheat_on(PortCheatSwitch cheat);
void port_cheat_set(PortCheatSwitch cheat, int on);

#define PORT_CHEAT_GIVE_EQUIPMENT 1 /* one of every weapon, armour, bracelet, amulet and ring */
#define PORT_CHEAT_GIVE_ITEMS 2     /* the carried items and ammunition, as many as the game allows; no keys */
#define PORT_CHEAT_GIVE_STATS 4     /* every stat at 999 (the game's own cap), HP and MP full */
#define PORT_CHEAT_GIVE_ALL 7

/* Asks for gifts (PORT_CHEAT_GIVE_ bits), given once the player is in play */
void port_cheat_ask(int gifts);
/* --cheats equipment,items,stats or all: asks for those; 0, and nothing asked, for a list with a word it does not know */
int port_cheat_ask_names(const char *list);
/* What the last gifts did, or why they wait; "" before any */
const char *port_cheat_message(void);

/* ---- The game's side ----------------------------------------------------------------------------------------- */
/* The gifts asked for and not yet given (0: none) */
int port_cheat_asked(void);
/* They cannot be given now, and why (they stay asked for) */
void port_cheat_wait(const char *why);

typedef struct {
    int equipment;  /* pieces added */
    int items;      /* kinds filled */
    int hp_max, mp_max;
} PortCheatGiven;
/* Every gift asked for has been given */
void port_cheat_given(const PortCheatGiven *given);

#ifdef __cplusplus
}
#endif

#endif
