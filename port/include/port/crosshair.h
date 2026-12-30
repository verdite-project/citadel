/* A crosshair in the picture's middle, where the view points and shots go. The game has one of its own (the player's
   "TEN" texture, Hud_DrawOverlay) that its settings leave off (game_settings.draw_crosshair); this turns it on. A cheat:
   the PS2's player has to judge where the middle is. Off by default.

   The setting: port_options.crosshair (--crosshair, settings.json's "crosshair", the player menu's Interface tab). */
#ifndef PORT_CROSSHAIR_H
#define PORT_CROSSHAIR_H

#include <stddef.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PORT_CROSSHAIR_OFF,    /* none (the default, the PS2's) */
    PORT_CROSSHAIR_GUNS,   /* with a ranged weapon raised, as the game's own switch has it */
    PORT_CROSSHAIR_ALWAYS, /* with any weapon or none, but not over the sniper rifle's scope or in events */
    PORT_CROSSHAIR_COUNT
} PortCrosshair;

/* The setting now, a PORT_CROSSHAIR_* (main_host.c). For the game's player.c, which has the game's own <stdlib.h>:
   port/platform.h can bring in the host's (<xmmintrin.h>), and the two clash. */
int port_crosshair(void);

typedef struct {
    const char *name;  /* settings.json's and the command line's */
    const char *label; /* the player menu's */
} PortCrosshairChoice;

static inline const PortCrosshairChoice *port_crosshair_choice(int crosshair) {
    static const PortCrosshairChoice choices[PORT_CROSSHAIR_COUNT] = {
        {"off", "Off"},              /* PORT_CROSSHAIR_OFF (in the enum's order) */
        {"guns", "With Guns Raised"}, /* PORT_CROSSHAIR_GUNS */
        {"always", "Always"},        /* PORT_CROSSHAIR_ALWAYS */
    };
    return crosshair >= 0 && crosshair < PORT_CROSSHAIR_COUNT ? &choices[crosshair] : NULL;
}

/* The choice of that name, or -1 */
static inline int port_crosshair_from_name(const char *name) {
    for (int i = 0; name != NULL && i < PORT_CROSSHAIR_COUNT; i++) {
        if (strcmp(name, port_crosshair_choice(i)->name) == 0) {
            return i;
        }
    }
    return -1;
}

#ifdef __cplusplus
}
#endif

#endif
