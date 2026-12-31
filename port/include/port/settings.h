/* The player's picture settings (Holyland's port/include/port/settings.h, cut to what Citadel's developer menu
   changes): kept in settings.json in the data folder (port_data_dir), beside saves/ and captures/. At the start they take the
   place of the defaults, and the command line wins over them for its run. A run that is headless or presses buttons
   by script (--press, --dump-frames, --compare-renderers, --record-gs: a test) reads and writes none, so tests are
   the same whatever the player chose. Written when one changes (port_settings_poll, once a vblank) and at exit. */
#ifndef PORT_SETTINGS_H
#define PORT_SETTINGS_H

#include <stddef.h>

#include "port/automap.h"
#include "port/controls.h"
#include "port/screen_shader.h"
#include "port/volume.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int renderer;    /* PORT_RENDERER_*: from the next start */
    int scale;       /* the scene renderer's, 1 to 6 (PORT_GS_SCALE_MOST) or PORT_SCALE_AUTO: live (Graphics > Resolution) */
    int frame_rate;  /* 30, 60 to 360, or "screen" (PORT_PACING_SCREEN): port/include/port/pacing.h */
    int native_draw; /* 0 or 1 */
    int ps2_scanout; /* 0 or 1 */
    int flicker_filter; /* the game's flicker filter (port_flicker_filter()): 0 or 1 */
    int fullscreen;  /* 0 or 1 */
    int sharp;       /* the picture scaled with each pixel a block: 0 or 1 */
    int widescreen;  /* PORT_SHAPE_* (port/include/port/widescreen.h): "off", "16:9", ... */
    int widescreen_hud; /* PORT_HUD_* (port/include/port/widescreen.h): "corner", "centred", "16:9", "21:9" */
    int widescreen_menus; /* PORT_MENUS_* (port/include/port/widescreen.h): "spread", "centred" */
    int fov;            /* the 3D view's field across at 4:3, degrees (port/include/port/fov.h): 30 to 120 */
    int antialias;      /* PORT_AA_* (port/include/port/antialias.h): "off", "fxaa", "smaa" */
    int anisotropy;     /* 1 (off), 2, 4, 8 or 16 (port/include/port/anisotropy.h) */
    int screen_shader;  /* PORT_SCREEN_* (port/include/port/screen_shader.h): "off", "scanlines", "crt", ... */
    PortScreenLook screen_look; /* its settings, each its own key (port_look_setting's table) */
    int vsync;          /* the window waits for the screen's refresh */
    int adaptive_sync;  /* VSync for a VRR screen, the rate under its top */
    int extended_stats; /* "extended_stats": the panel (F6), the hit log, the creature's bar (port/include/port/stats.h) */
    int pickup_card;    /* "pickup_card": an item's card while it is held up (port/include/port/pickup_card.h): 1 */
    int hud_fade;       /* PORT_HUD_FADE_* (port/include/port/hud_fade.h): "hud_fade" "off", "dim", "hide" */
    int crosshair;      /* PORT_CROSSHAIR_* (port/include/port/crosshair.h): "crosshair" "off", "guns", "always" */
    int game_speed_q;   /* the game's clock in play, in quarters: "game_speed" 1 to 2 (port/include/port/game_speed.h) */
    PortAutomapSettings automap; /* "automap": {"enabled", "minimap", "corner", "size", "zoom", "opacity", "name",
                                    "cheat_items", "cheat_mechanisms", "cheat_reveal", "cheat_enemies"}
                                    (port/include/port/automap.h) */
    PortControls controls; /* "controls" (port/include/port/controls.h): from the start */
    int pause_when_open;   /* "pause_when_open": the player menu holds the game while open (Holyland's name) */
    int save_slot;         /* "save_slot": the save slot in use, 1 on (port/include/port/save_slots.h) */
    int setup_version;     /* "setup_version": the first-start setup's version the player last went through
                              (port/ui/setup_model.hpp's SETUP_VERSION; 0: never, and it shows) */
    PortVolumes volumes;   /* "audio": {"volume", "mute", "music", "effects", "area_music", "menu_sounds",
                              "footsteps", "heartbeat"}
                              (port/include/port/volume.h; Holyland's "volume" and "mute"): live */
    int draw_native; /* "draw_path": "native" from the game's own draws, "ps2" from VU1's and the GS's packets. (Until
                        2026-12-28 "draw", which every settings.json holds as "ps2", the default it was written with:
                        that key is left unread, so that the default now reaches them) */
    int english; /* "language": "ja" (original) or "en" */
    int difficulty; /* PORT_DIFFICULTY_* (port/include/port/difficulty.h): "difficulty" "original", "citadel" */
    int even_diagonals; /* "even_diagonals" (port/include/port/even_diagonals.h): live */
    int modern_gun_view; /* "modern_gun_view" (port/include/port/gun_view.h): live */
} PortSettings;

/* settings.json's text as settings: each value that is there and of its kind and range taken, the rest from
   `fallback`. Text that is no JSON object gives fallback whole. */
PortSettings port_settings_parse(const char *json, PortSettings fallback);
/* The settings as settings.json's text: the caller's to free. NULL when out of memory. */
char *port_settings_text(const PortSettings *settings);

/* The data folder (port/include/port/data_dir.h: STA_DATA_DIR, or ~/.local/share/citadel, or %APPDATA%\citadel),
   and settings.json, saves/ (the memory card's folder unless --saves) and captures/ (unless --captures) in it.
   Made when first written to. */
const char *port_data_dir(void);
const char *port_settings_path(void);
const char *port_saves_dir(void);
const char *port_data_captures_dir(void);

/* (main, before the command line is read) Whether this run keeps settings: not headless, no test options in argv. */
int port_settings_kept(int argc, char **argv);
/* (main) settings.json into port_options (the defaults already there), when the run keeps settings */
void port_settings_load(void);
/* (main, once the window is open) the window's settings put into it */
void port_settings_apply_window(void);
/* (the game's thread, once a vblank) settings.json written if a setting has changed since it was last */
void port_settings_poll(void);
/* 1 when this run keeps settings (port_settings_load ran): the developer menu's next-start choices count */
int port_settings_active(void);
/* 1 when this run read a settings.json that was there (the first-start setup offers Current Settings) */
int port_settings_found(void);
/* (the developer menu) The renderer (PORT_RENDERER_*) and scale (1 to 6, or PORT_SCALE_AUTO) the next start takes: kept in settings.json
   now, this run's unchanged. Nothing when the run keeps no settings. */
void port_settings_set_next_start(int renderer, int scale);
/* What the next start takes (this run's when nothing was chosen) */
int port_settings_next_renderer(void);
int port_settings_next_scale(void);

#ifdef __cplusplus
}
#endif

#endif
