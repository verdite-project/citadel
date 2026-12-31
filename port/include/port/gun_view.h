/* Where a raised gun is held in the picture: the game's own way in the middle, or at the right as in modern first
   person games (Player_HoldGunAside, work/src/game/player/player.c). Only the picture changes: a shot leaves the eye
   along the aim either way.

   The setting: port_options.modern_gun_view (settings.json's "modern_gun_view", the player menu's Gameplay tab; off, the
   PS2's way, is the default). The game's thread. */
#ifndef PORT_GUN_VIEW_H
#define PORT_GUN_VIEW_H

#ifdef __cplusplus
extern "C" {
#endif

/* The setting now, 0 or 1 (main_host.c), for the game's side, which cannot include port/platform.h */
int port_modern_gun_view(void);

#ifdef __cplusplus
}
#endif

#endif
