/* The HUD's fade when idle: its setting's names and its timing (port/include/port/hud_fade.h), Holyland's
   port/platform/hud_fade.c with the setting in port_options (its names: the header's). The alpha is worked out from the vblank count, so it
   moves smoothly at any picture rate. The game's thread. */
#include "port/hud_fade.h"
#include "port/platform.h"

#define IDLE_VBLANKS 240 /* 4 s with nothing woken, then */
#define FADE_VBLANKS 48  /* 0.8 s down to the setting's low */
#define RISE_VBLANKS 8   /* back up in about an eighth of a second */

static uint64_t woken_vblank;  /* the last wake (0: none yet) */
static uint64_t rising_vblank; /* the wake that started the climb back from a fade */
static float rising_from;      /* the alpha it climbed from */

static float low_alpha(int fade) {
    return fade == PORT_HUD_FADE_HIDE ? 0.0f : 0.25f;
}

/* how far through `length` vblanks from `at` now is, 0 to 1 */
static float progress(uint64_t now, uint64_t at, uint64_t length) {
    if (now <= at) {
        return 0.0f;
    }
    return now - at >= length ? 1.0f : (float)(now - at) / (float)length;
}

static float alpha_at(uint64_t now) {
    const int fade = port_options.hud_fade;
    float out, in;

    if (fade <= PORT_HUD_FADE_OFF || fade >= PORT_HUD_FADE_COUNT || woken_vblank == 0) {
        return 1.0f;
    }
    out = 1.0f - (1.0f - low_alpha(fade)) * progress(now, woken_vblank + IDLE_VBLANKS, FADE_VBLANKS);
    in = rising_from + (1.0f - rising_from) * progress(now, rising_vblank, RISE_VBLANKS);
    return out < in ? out : in;
}

float port_hud_fade_alpha(void) {
    return alpha_at(port_vblank_count());
}

void port_hud_fade_wake(void) {
    const uint64_t now = port_vblank_count();
    const float alpha = alpha_at(now);

    /* a climb already under way goes on from where it started */
    if (alpha < 1.0f && progress(now, rising_vblank, RISE_VBLANKS) >= 1.0f) {
        rising_from = alpha;
        rising_vblank = now;
    }
    woken_vblank = now != 0 ? now : 1;
}

void port_hud_fade_set(int fade) {
    if (fade < 0 || fade >= PORT_HUD_FADE_COUNT) {
        return;
    }
    port_options.hud_fade = fade;
    woken_vblank = 0;     /* (the last wake under the old setting: none, so the HUD shows at once, no climb) */
    port_hud_fade_wake(); /* shown for a while, so the change is seen */
}
