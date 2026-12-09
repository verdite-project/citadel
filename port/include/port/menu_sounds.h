/* The game's own menu sounds for the port's player menu (work/src/game/ui/menu_sounds.c), as Holyland's
   (port/include/port/menu_sounds.h there): Shadow Tower Abyss's menu sounds, as its own menus play them
   (Snd_PlaySe(SE_MENU_*)), at the game's sound effects volume.

   A sound asked for before the game has loaded the bank that holds it, or with the sound output off, is not played.
   It plays on the effects mixer's menu slots (se_player_start_menu), so it is heard while the menu holds the game.

   On the game's thread, outside the game's own sound calls (from the SDL events the port polls). */
#ifndef PORT_MENU_SOUNDS_H
#define PORT_MENU_SOUNDS_H

#ifdef __cplusplus
extern "C" {
#endif

/* by what the game's menus play them for (Holyland's kinds, STA's sounds) */
typedef enum {
    PORT_MENU_SOUND_CONFIRM, /* a choice made, a toggle turned, an action: SE_MENU_SELECT */
    PORT_MENU_SOUND_MOVE,    /* the cursor moved, a value stepped: SE_MENU_CURSOR */
    PORT_MENU_SOUND_BACK,    /* backed out of a list, a slot emptied: SE_MENU_SWITCH */
    PORT_MENU_SOUND_REFUSED, /* something that cannot be done now: SE_MENU_ERROR */
    PORT_MENU_SOUND_OPEN,    /* the menu opened: SE_MENU_SELECT, as a choice */
    PORT_MENU_SOUND_CLOSE,   /* the menu closed: SE_MENU_CLOSE, as the pause menu's */
} PortMenuSound;

/* 1 when it plays */
int port_menu_sound(PortMenuSound sound);

#ifdef __cplusplus
}
#endif

#endif
