/* The HUD's fade when idle, as Holyland's (its port/include/port/hud_fade.h): the game's HUD (the lamps of the attack
   and magic gauges, the HP and MP bars and numbers, the body figure with its equipment) fades after a few seconds in
   which nothing it shows happened, and comes back when something does. Walking and looking about do not bring it
   back; attacking, casting, a gauge filling again, HP or MP changing (a hit, healing, an item, a spell's cost) or
   the equipment changing do. Not faded: the game's messages, menus and the pause.

   The setting (port_options.hud_fade: --hud-fade, settings.json's "hud_fade", the player menu's Interface tab) and the
   fade's timing are here (port/platform/hud_fade.c); what wakes the HUD is read from the game each frame it draws the
   HUD (game/ui/hud_draw.c). The game's thread. */
#ifndef PORT_HUD_FADE_H
#define PORT_HUD_FADE_H

#include <stddef.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PORT_HUD_FADE_OFF,  /* always shown (the default, the PS2's) */
    PORT_HUD_FADE_DIM,  /* down to a quarter */
    PORT_HUD_FADE_HIDE, /* down to nothing */
    PORT_HUD_FADE_COUNT
} PortHudFade;

typedef struct {
    const char *name;  /* settings.json's and the command line's */
    const char *label; /* the player menu's */
} PortHudFadeChoice;

static inline const PortHudFadeChoice *port_hud_fade_choice(int fade) {
    static const PortHudFadeChoice choices[PORT_HUD_FADE_COUNT] = {
        {"off", "Off"},   /* PORT_HUD_FADE_OFF (in the enum's order) */
        {"dim", "Dim"},   /* PORT_HUD_FADE_DIM */
        {"hide", "Hide"}, /* PORT_HUD_FADE_HIDE */
    };
    return fade >= 0 && fade < PORT_HUD_FADE_COUNT ? &choices[fade] : NULL;
}

/* The fade of that name, or -1 */
static inline int port_hud_fade_from_name(const char *name) {
    for (int i = 0; name != NULL && i < PORT_HUD_FADE_COUNT; i++) {
        if (strcmp(name, port_hud_fade_choice(i)->name) == 0) {
            return i;
        }
    }
    return -1;
}

/* The setting, from now on (the player menu's row): the HUD shows again for a while, so the change is seen */
void port_hud_fade_set(int fade);

/* Something the HUD shows just happened: it comes back, and fades again after a while */
void port_hud_fade_wake(void);
/* The HUD's alpha now: 1 shown, down to 0.25 (dim) or 0 (hide); always 1 with the setting off */
float port_hud_fade_alpha(void);

#ifdef __cplusplus
}
#endif

#endif
