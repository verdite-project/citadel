/* The player's picture settings in settings.json (port/include/port/settings.h). The game's thread only.

   What is kept is what the player chose: the file's values (or the defaults) at the start, then each setting the run
   changes (the developer menu, F11) as it changes. A value the command line gives is this run's alone and is never
   written. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/auto_scale.h"
#include "port/data_dir.h"
#include "port/gs_backend.h"
#include "port/host.h"
#include "port/platform.h"
#include "port/play_controls.h"
#include "port/settings.h"
#include "port/settings_file.h"
#include "port/window.h"

#define WRITE_AGAIN_S 60.0

static struct {
    int active;         /* the run keeps settings (port_settings_load ran) */
    int found;          /* and settings.json was there */
    int locked;         /* settings.json is there but was not read: never written over */
    int unsaved;        /* the last write failed */
    double write_again_s; /* when to try again (port_wall_seconds) */
    int seen;           /* `last` taken (the first poll) */
    PortSettings kept;  /* what settings.json holds or will */
    PortSettings last;  /* the run's settings at the last poll */
} settings;

/* The run's settings now (the renderer: this run's, the menu does not change it; the scale: the menu's Resolution
   changes it live) */
static PortSettings now(void) {
    PortSettings s;

    s.renderer = port_options.renderer;
    s.scale = port_gs_scale_chosen();
    s.frame_rate = port_options.frame_rate;
    s.native_draw = port_options.native_draw;
    s.draw_native = port_options.draw_native;
    s.english = port_options.english;
    s.difficulty = port_options.difficulty;
    s.even_diagonals = port_options.even_diagonals;
    s.modern_gun_view = port_options.modern_gun_view;
    s.ps2_scanout = port_options.ps2_scanout;
    s.flicker_filter = port_options.flicker_filter;
    s.fullscreen = port_window_is_open() ? port_window_fullscreen() : settings.kept.fullscreen;
    s.sharp = port_window_is_open() ? port_window_sharp() : settings.kept.sharp;
    s.widescreen = port_options.widescreen;
    s.widescreen_hud = port_options.widescreen_hud;
    s.widescreen_menus = port_options.widescreen_menus;
    s.fov = port_options.fov;
    s.antialias = port_options.antialias;
    s.anisotropy = port_options.anisotropy;
    s.screen_shader = port_options.screen_shader;
    s.screen_look = port_options.screen_look;
    s.vsync = port_options.vsync;
    s.adaptive_sync = port_options.adaptive_sync;
    s.game_speed_q = port_options.game_speed_q;
    s.hud_fade = port_options.hud_fade;
    s.crosshair = port_options.crosshair;
    s.extended_stats = port_options.extended_stats;
    s.pickup_card = port_options.pickup_card;
    s.pause_when_open = port_options.pause_when_open;
    s.save_slot = port_options.save_slot;
    s.setup_version = port_options.setup_version;
    s.automap = port_automap;
    s.controls = *port_controls(); /* (the menu's Key Bindings change them) */
    s.volumes = port_volumes;      /* (the menus' Sound and Audio) */
    return s;
}

static const char *read_env(const char *name) {
    return getenv(name);
}

const char *port_data_dir(void) {
    static char path[1024];

    if (path[0] == 0 && !data_dir_resolve(data_dir_this_system(), read_env, path, sizeof(path))) {
        PORT_FATAL("the data folder's path is too long (STA_DATA_DIR, APPDATA or HOME)");
    }
    return path;
}

/* "<data folder>/<name>" (made once, kept) */
static const char *in_data_dir(char *path, size_t size, const char *name) {
    if (path[0] == 0 && snprintf(path, size, "%s/%s", port_data_dir(), name) >= (int)size) {
        PORT_FATAL("the data folder's path is too long for %s", name);
    }
    return path;
}

const char *port_settings_path(void) {
    static char path[1100];

    return in_data_dir(path, sizeof(path), "settings.json");
}

const char *port_saves_dir(void) {
    static char path[1100];

    return in_data_dir(path, sizeof(path), "saves");
}

const char *port_data_captures_dir(void) {
    static char path[1100];

    return in_data_dir(path, sizeof(path), "captures");
}

/* What is kept, written to settings.json. A write that fails is tried again a minute later, and at the end */
static void write_file(void) {
    char *text;

    if (settings.locked) {
        return;
    }
    text = port_settings_text(&settings.kept);
    settings.unsaved = text == NULL || !data_dir_make_folders(port_data_dir()) ||
                       !port_settings_file_write(port_settings_path(), text);
    free(text);
    if (settings.unsaved) {
        settings.write_again_s = port_wall_seconds() + WRITE_AGAIN_S;
        port_log("settings: %s not written", port_settings_path());
    }
}

static void write_at_exit(void) {
    if (settings.unsaved) {
        write_file();
    }
}

/* the actions the player rebound, by name */
static void log_controls(const PortControls *controls) {
    const PortControls defaults = port_controls_unchanged(controls);
    char names[512] = "";
    size_t used = 0;
    int count = 0;

    for (int action = 0; action < ACTION_COUNT; action++) {
        if (memcmp(controls->bindings[action], defaults.bindings[action], sizeof(defaults.bindings[action])) != 0) {
            int n = snprintf(names + used, sizeof(names) - used, "%s%s", count > 0 ? ", " : "",
                             port_controls_action_id(action));
            used = n > 0 && used + (size_t)n < sizeof(names) ? used + (size_t)n : used;
            count++;
        }
    }
    port_log("settings: controls: play actions from %s", play_preset_label(controls->play_preset));
    if (count > 0) {
        port_log("settings: controls: %d actions rebound (%s)", count, names);
    }
}

void port_settings_load(void) {
    PortSettings defaults = {port_options.renderer,
                             PORT_SCALE_AUTO, /* (a new player's; a file from before has its number) */
                             port_options.frame_rate,
                             port_options.native_draw,
                             port_options.ps2_scanout,
                             port_options.flicker_filter,
                             0,
                             0,
                             port_options.widescreen,
                             port_options.widescreen_hud,
                             port_options.widescreen_menus,
                             port_options.fov,
                             port_options.antialias,
                             port_options.anisotropy,
                             port_options.screen_shader,
                             port_options.screen_look,
                             port_options.vsync,
                             port_options.adaptive_sync,
                             port_options.extended_stats,
                             port_options.pickup_card,
                             port_options.hud_fade,
                             port_options.crosshair,
                             port_options.game_speed_q,
                             port_automap,
                             port_controls_defaults(),
                             port_options.pause_when_open,
                             port_options.save_slot,
                             port_options.setup_version,
                             port_volumes_defaults(),
                             port_options.draw_native,
                             port_options.english,
                             port_options.difficulty,
                             port_options.even_diagonals,
                             port_options.modern_gun_view};
    PortSettingsFile file = port_settings_file_read(port_settings_path());

    settings.kept = port_settings_parse(file.text, defaults);
    free(file.text);
    settings.found = file.state != PORT_SETTINGS_FILE_NONE;
    settings.locked = file.state == PORT_SETTINGS_FILE_LOCKED;
    settings.active = 1;
    if (atexit(write_at_exit) != 0) {
        port_log("settings: a write that failed is not tried again at the end");
    }
    port_options.renderer = settings.kept.renderer;
    port_options.scale_auto = settings.kept.scale == PORT_SCALE_AUTO;
    port_options.scale = port_options.scale_auto ? 1 : settings.kept.scale;
    port_options.frame_rate = settings.kept.frame_rate;
    port_options.native_draw = settings.kept.native_draw;
    port_options.draw_native = settings.kept.draw_native;
    port_options.english = settings.kept.english;
    port_options.difficulty = settings.kept.difficulty;
    port_options.even_diagonals = settings.kept.even_diagonals;
    port_options.modern_gun_view = settings.kept.modern_gun_view;
    port_options.ps2_scanout = settings.kept.ps2_scanout;
    port_options.flicker_filter = settings.kept.flicker_filter;
    port_options.widescreen = settings.kept.widescreen;
    port_options.widescreen_hud = settings.kept.widescreen_hud;
    port_options.widescreen_menus = settings.kept.widescreen_menus;
    port_options.fov = settings.kept.fov;
    port_options.antialias = settings.kept.antialias;
    port_options.anisotropy = settings.kept.anisotropy;
    port_options.screen_shader = settings.kept.screen_shader;
    port_options.screen_look = settings.kept.screen_look;
    port_options.vsync = settings.kept.vsync;
    port_options.adaptive_sync = settings.kept.adaptive_sync;
    port_options.game_speed_q = settings.kept.game_speed_q;
    port_options.hud_fade = settings.kept.hud_fade;
    port_options.crosshair = settings.kept.crosshair;
    port_options.pause_when_open = settings.kept.pause_when_open;
    port_options.save_slot = settings.kept.save_slot;
    port_options.setup_version = settings.kept.setup_version;
    if (!port_options.pickup_card_asked) { /* (--pickup-card wins) */
        port_options.pickup_card = settings.kept.pickup_card;
    }
    port_options.extended_stats = port_options.extended_stats || settings.kept.extended_stats; /* (--extended-stats wins) */
    {
        int on = port_automap.enabled || settings.kept.automap.enabled; /* (--automap wins) */
        port_automap = settings.kept.automap;
        port_automap.enabled = on;
    }
    port_controls_set(&settings.kept.controls);
    log_controls(&settings.kept.controls);
    port_volumes_set(&settings.kept.volumes); /* (the output takes them when it opens) */
}

void port_settings_apply_window(void) {
    if (!settings.active || !port_window_is_open()) {
        return;
    }
    port_window_set_fullscreen(settings.kept.fullscreen);
    port_window_set_sharp(settings.kept.sharp);
}

/* One setting: taken into what is kept when the run changed it. 1 when it did */
static int take(int *kept, int was, int is) {
    if (is == was) {
        return 0;
    }
    *kept = is;
    return 1;
}

/* Each setting the run changed since the last poll taken into what is kept: 1 when any was */
static int take_changes(const PortSettings *was, const PortSettings *is) {
    int changed = 0;

    changed |= take(&settings.kept.scale, was->scale, is->scale); /* (Graphics > Resolution, live) */
    changed |= take(&settings.kept.frame_rate, was->frame_rate, is->frame_rate);
    changed |= take(&settings.kept.native_draw, was->native_draw, is->native_draw);
    changed |= take(&settings.kept.ps2_scanout, was->ps2_scanout, is->ps2_scanout);
    changed |= take(&settings.kept.flicker_filter, was->flicker_filter, is->flicker_filter);
    changed |= take(&settings.kept.fullscreen, was->fullscreen, is->fullscreen);
    changed |= take(&settings.kept.sharp, was->sharp, is->sharp);
    changed |= take(&settings.kept.widescreen, was->widescreen, is->widescreen);
    changed |= take(&settings.kept.widescreen_hud, was->widescreen_hud, is->widescreen_hud);
    changed |= take(&settings.kept.widescreen_menus, was->widescreen_menus, is->widescreen_menus);
    changed |= take(&settings.kept.fov, was->fov, is->fov);
    changed |= take(&settings.kept.antialias, was->antialias, is->antialias);
    changed |= take(&settings.kept.anisotropy, was->anisotropy, is->anisotropy);
    changed |= take(&settings.kept.screen_shader, was->screen_shader, is->screen_shader);
    changed |= take(&settings.kept.vsync, was->vsync, is->vsync);
    changed |= take(&settings.kept.adaptive_sync, was->adaptive_sync, is->adaptive_sync);
    changed |= take(&settings.kept.game_speed_q, was->game_speed_q, is->game_speed_q);
    changed |= take(&settings.kept.hud_fade, was->hud_fade, is->hud_fade);
    changed |= take(&settings.kept.crosshair, was->crosshair, is->crosshair);
    changed |= take(&settings.kept.extended_stats, was->extended_stats, is->extended_stats);
    changed |= take(&settings.kept.pickup_card, was->pickup_card, is->pickup_card);
    changed |= take(&settings.kept.pause_when_open, was->pause_when_open, is->pause_when_open);
    changed |= take(&settings.kept.english, was->english, is->english);
    changed |= take(&settings.kept.difficulty, was->difficulty, is->difficulty);
    changed |= take(&settings.kept.even_diagonals, was->even_diagonals, is->even_diagonals);
    changed |= take(&settings.kept.modern_gun_view, was->modern_gun_view, is->modern_gun_view);
    changed |= take(&settings.kept.save_slot, was->save_slot, is->save_slot);
    changed |= take(&settings.kept.setup_version, was->setup_version, is->setup_version);
    if (!port_controls_same(&was->controls, &is->controls)) {
        settings.kept.controls = is->controls; /* (the menu's Key Bindings and Controls rows) */
        changed = 1;
    }
    if (memcmp(&was->volumes, &is->volumes, sizeof(is->volumes)) != 0) {
        settings.kept.volumes = is->volumes;
        changed = 1;
    }
    if (memcmp(&was->automap, &is->automap, sizeof(is->automap)) != 0) {
        settings.kept.automap = is->automap;
        changed = 1;
    }
    for (int i = 0; i < PORT_LOOK_COUNT; i++) {
        changed |= take(&settings.kept.screen_look.value[i], was->screen_look.value[i], is->screen_look.value[i]);
    }
    return changed;
}

int port_settings_active(void) {
    return settings.active;
}

int port_settings_found(void) { return settings.found; }

void port_settings_set_next_start(int renderer, int scale) {
    if (!settings.active || (renderer == settings.kept.renderer && scale == settings.kept.scale)) {
        return;
    }
    settings.kept.renderer = renderer;
    settings.kept.scale = scale < 1 ? PORT_SCALE_AUTO : scale > PORT_GS_SCALE_MOST ? PORT_GS_SCALE_MOST : scale;
    write_file();
}

int port_settings_next_renderer(void) {
    return settings.active ? settings.kept.renderer : port_options.renderer;
}

int port_settings_next_scale(void) {
    return settings.active ? settings.kept.scale : port_gs_scale_chosen();
}

void port_settings_poll(void) {
    PortSettings is;

    if (!settings.active) {
        return;
    }
    is = now();
    if (!settings.seen) {
        settings.last = is;
        settings.seen = 1;
        return;
    }
    if (take_changes(&settings.last, &is) || (settings.unsaved && port_wall_seconds() >= settings.write_again_s)) {
        write_file();
    }
    settings.last = is;
}
