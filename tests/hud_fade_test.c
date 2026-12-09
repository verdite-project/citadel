/* The HUD's fade when idle (port/platform/hud_fade.c), on a stand-in vblank count: always shown with the setting
   off; shown for 4 s after a wake, then down to a quarter (dim) or nothing (hide) over 0.8 s; a wake brings it back
   up within an eighth of a second; the names read back. */
#include <math.h>
#include <stdio.h>

#include "port/hud_fade.h"
#include "port/platform.h"

PortOptions port_options;
static uint64_t vblank;

uint64_t port_vblank_count(void) {
    return vblank;
}

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static int near(float a, float b) {
    return fabsf(a - b) < 0.001f;
}

int main(void) {
    /* off: always shown, waking or not */
    vblank = 100;
    port_options.hud_fade = PORT_HUD_FADE_OFF;
    port_hud_fade_wake();
    vblank = 100000;
    CHECK(near(port_hud_fade_alpha(), 1.0f));

    /* dim: shown until 240 vblanks after the wake, then down to a quarter over 48 */
    vblank = 1000;
    port_hud_fade_set(PORT_HUD_FADE_DIM);
    CHECK(near(port_hud_fade_alpha(), 1.0f));
    vblank = 1240;
    CHECK(near(port_hud_fade_alpha(), 1.0f));
    vblank = 1264;
    CHECK(near(port_hud_fade_alpha(), 0.625f));
    vblank = 1288;
    CHECK(near(port_hud_fade_alpha(), 0.25f));
    vblank = 5000;
    CHECK(near(port_hud_fade_alpha(), 0.25f));

    /* a wake: back up from a quarter over 8 vblanks */
    port_hud_fade_wake();
    CHECK(near(port_hud_fade_alpha(), 0.25f));
    vblank = 5004;
    CHECK(near(port_hud_fade_alpha(), 0.625f));
    vblank = 5008;
    CHECK(near(port_hud_fade_alpha(), 1.0f));
    port_hud_fade_wake(); /* (while shown: no climb, still shown) */
    vblank = 5100;
    CHECK(near(port_hud_fade_alpha(), 1.0f));

    /* hide: down to nothing */
    port_options.hud_fade = PORT_HUD_FADE_HIDE;
    vblank = 5008 + 240 + 48 + 100;
    CHECK(near(port_hud_fade_alpha(), 0.0f));

    /* a setting out of range: shown */
    port_options.hud_fade = 7;
    CHECK(near(port_hud_fade_alpha(), 1.0f));
    port_hud_fade_set(9); /* (refused) */
    CHECK(port_options.hud_fade == 7);

    /* the names */
    CHECK(port_hud_fade_from_name("off") == PORT_HUD_FADE_OFF);
    CHECK(port_hud_fade_from_name("dim") == PORT_HUD_FADE_DIM);
    CHECK(port_hud_fade_from_name("hide") == PORT_HUD_FADE_HIDE);
    CHECK(port_hud_fade_from_name("Hide") == -1);
    CHECK(port_hud_fade_from_name(NULL) == -1);
    CHECK(port_hud_fade_choice(PORT_HUD_FADE_COUNT) == NULL);

    if (failures != 0) {
        printf("hud_fade: %d failed\n", failures);
        return 1;
    }
    printf("hud_fade: all passed\n");
    return 0;
}
