/* settings.json's text and which runs keep it (port/include/port/settings.h): no state, no game. */
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "port/anisotropy.h"
#include "port/antialias.h"
#include "port/auto_scale.h"
#include "port/fov.h"
#include "port/game_speed.h"
#include "port/gs_backend.h"
#include "port/crosshair.h"
#include "port/difficulty.h"
#include "port/hud_fade.h"
#include "port/pacing.h"
#include "port/platform.h"
#include "port/save_slots.h"
#include "port/screen_shader.h"
#include "port/settings.h"
#include "port/widescreen.h"

static const struct {
    const char *name;
    int renderer;
} renderers[] = {{"scene", PORT_RENDERER_SCENE}, {"native", PORT_RENDERER_NATIVE}, {"gs", PORT_RENDERER_GS}};

static int read_bool(const cJSON *object, const char *key, int fallback) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsBool(item) ? cJSON_IsTrue(item) : fallback;
}

/* The values a setting may take: low to high */
typedef struct {
    int low, high;
} Range;

/* A whole number in its range, else fallback */
static int read_int(const cJSON *object, const char *key, Range range, int fallback) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    if (!cJSON_IsNumber(item) || item->valuedouble < range.low || item->valuedouble > range.high ||
        item->valuedouble != (double)(int)item->valuedouble) {
        return fallback;
    }
    return (int)item->valuedouble;
}

/* 1 to 2, to the nearest quarter: in quarters */
static int read_game_speed(const cJSON *object, int fallback) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, "game_speed");
    int quarters = cJSON_IsNumber(item) ? port_game_speed_quarters(item->valuedouble) : 0;
    return quarters != 0 ? quarters : fallback;
}

/* A number (30, 60 to PORT_PACING_MOST) or "screen" */
static int read_frame_rate(const cJSON *object, int fallback) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, "frame_rate");
    if (cJSON_IsString(item) && strcmp(item->valuestring, "screen") == 0) {
        return PORT_PACING_SCREEN;
    }
    int rate = read_int(object, "frame_rate", (Range){PORT_PACING_PS2, PORT_PACING_MOST}, fallback);
    return port_pacing_valid(rate) ? rate : fallback;
}

/* A number (1 to PORT_GS_SCALE_MOST) or "auto" */
static int read_scale(const cJSON *object, int fallback) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, "scale");
    if (cJSON_IsString(item) && strcmp(item->valuestring, "auto") == 0) {
        return PORT_SCALE_AUTO;
    }
    return read_int(object, "scale", (Range){1, PORT_GS_SCALE_MOST}, fallback);
}

static int read_renderer(const cJSON *object, int fallback) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, "renderer");
    if (!cJSON_IsString(item)) {
        return fallback;
    }
    for (size_t i = 0; i < sizeof(renderers) / sizeof(renderers[0]); i++) {
        if (strcmp(item->valuestring, renderers[i].name) == 0) {
            return renderers[i].renderer;
        }
    }
    return fallback;
}

static const char *renderer_name(int renderer) {
    for (size_t i = 0; i < sizeof(renderers) / sizeof(renderers[0]); i++) {
        if (renderers[i].renderer == renderer) {
            return renderers[i].name;
        }
    }
    return "scene";
}

/* "automap": its own object, each key in its range (port_automap_clamped's), the others the fallback's */
static PortAutomapSettings read_automap(const cJSON *object, PortAutomapSettings fallback) {
    PortAutomapSettings s = fallback;

    if (!cJSON_IsObject(object)) {
        return fallback;
    }
    s.enabled = read_bool(object, "enabled", fallback.enabled);
    s.minimap = read_bool(object, "minimap", fallback.minimap);
    s.minimap_corner = read_int(object, "corner", (Range){0, 3}, fallback.minimap_corner);
    s.minimap_size = read_int(object, "size", (Range){10, 45}, fallback.minimap_size);
    s.minimap_zoom = read_int(object, "zoom", (Range){20, 120}, fallback.minimap_zoom);
    s.opacity = read_int(object, "opacity", (Range){20, 100}, fallback.opacity);
    s.minimap_name = read_bool(object, "name", fallback.minimap_name);
    s.cheat_items = read_bool(object, "cheat_items", fallback.cheat_items);
    s.cheat_mechanisms = read_bool(object, "cheat_mechanisms", fallback.cheat_mechanisms);
    s.cheat_reveal = read_bool(object, "cheat_reveal", fallback.cheat_reveal);
    s.cheat_enemies = read_bool(object, "cheat_enemies", fallback.cheat_enemies);
    return s;
}

static int write_automap(cJSON *root, const PortAutomapSettings *automap) {
    cJSON *object = cJSON_AddObjectToObject(root, "automap");

    return object != NULL && cJSON_AddBoolToObject(object, "enabled", automap->enabled) != NULL &&
           cJSON_AddBoolToObject(object, "minimap", automap->minimap) != NULL &&
           cJSON_AddNumberToObject(object, "corner", automap->minimap_corner) != NULL &&
           cJSON_AddNumberToObject(object, "size", automap->minimap_size) != NULL &&
           cJSON_AddNumberToObject(object, "zoom", automap->minimap_zoom) != NULL &&
           cJSON_AddNumberToObject(object, "opacity", automap->opacity) != NULL &&
           cJSON_AddBoolToObject(object, "name", automap->minimap_name) != NULL &&
           cJSON_AddBoolToObject(object, "cheat_items", automap->cheat_items) != NULL &&
           cJSON_AddBoolToObject(object, "cheat_mechanisms", automap->cheat_mechanisms) != NULL &&
           cJSON_AddBoolToObject(object, "cheat_reveal", automap->cheat_reveal) != NULL &&
           cJSON_AddBoolToObject(object, "cheat_enemies", automap->cheat_enemies) != NULL;
}

/* "audio": its own object, each volume 0 to 100 and "mute", the others the fallback's */
static PortVolumes read_audio(const cJSON *object, PortVolumes fallback) {
    PortVolumes v = fallback;

    if (!cJSON_IsObject(object)) {
        return fallback;
    }
    for (int i = 0; i < PORT_VOLUME_COUNT; i++) {
        v.percent[i] = read_int(object, port_volume_key(i), (Range){0, PORT_VOLUME_MOST}, fallback.percent[i]);
    }
    v.mute = read_bool(object, "mute", fallback.mute);
    return v;
}

static int write_audio(cJSON *root, const PortVolumes *volumes) {
    cJSON *object = cJSON_AddObjectToObject(root, "audio");

    if (object == NULL || cJSON_AddNumberToObject(object, port_volume_key(PORT_VOLUME_MASTER),
                                                  volumes->percent[PORT_VOLUME_MASTER]) == NULL ||
        cJSON_AddBoolToObject(object, "mute", volumes->mute) == NULL) {
        return 0;
    }
    for (int i = PORT_VOLUME_MUSIC; i < PORT_VOLUME_COUNT; i++) {
        if (cJSON_AddNumberToObject(object, port_volume_key(i), volumes->percent[i]) == NULL) {
            return 0;
        }
    }
    return 1;
}

PortSettings port_settings_parse(const char *json, PortSettings fallback) {
    cJSON *root = json != NULL ? cJSON_Parse(json) : NULL;
    PortSettings s = fallback;

    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return fallback;
    }
    s.renderer = read_renderer(root, fallback.renderer);
    const cJSON *language = cJSON_GetObjectItemCaseSensitive(root, "language");
    if (cJSON_IsString(language)) {
        if (strcmp(language->valuestring, "en") == 0) {
            s.english = 1;
        } else if (strcmp(language->valuestring, "ja") == 0) {
            s.english = 0;
        }
    }
    const cJSON *draw = cJSON_GetObjectItemCaseSensitive(root, "draw_path");
    if (cJSON_IsString(draw) && (strcmp(draw->valuestring, "native") == 0 || strcmp(draw->valuestring, "ps2") == 0)) {
        s.draw_native = strcmp(draw->valuestring, "native") == 0;
    }
    s.scale = read_scale(root, fallback.scale);
    s.frame_rate = read_frame_rate(root, fallback.frame_rate);
    s.native_draw = read_bool(root, "native_draw", fallback.native_draw);
    s.ps2_scanout = read_bool(root, "ps2_scanout", fallback.ps2_scanout);
    s.flicker_filter = read_bool(root, "flicker_filter", fallback.flicker_filter);
    s.vsync = read_bool(root, "vsync", fallback.vsync);
    s.adaptive_sync = read_bool(root, "adaptive_sync", fallback.adaptive_sync);
    s.game_speed_q = read_game_speed(root, fallback.game_speed_q);
    {
        const cJSON *fade = cJSON_GetObjectItemCaseSensitive(root, "hud_fade");
        int chosen = cJSON_IsString(fade) ? port_hud_fade_from_name(fade->valuestring) : -1;

        s.hud_fade = chosen >= 0 ? chosen : fallback.hud_fade;
    }
    {
        const cJSON *crosshair = cJSON_GetObjectItemCaseSensitive(root, "crosshair");
        int chosen = cJSON_IsString(crosshair) ? port_crosshair_from_name(crosshair->valuestring) : -1;

        s.crosshair = chosen >= 0 ? chosen : fallback.crosshair;
    }
    {
        const cJSON *difficulty = cJSON_GetObjectItemCaseSensitive(root, "difficulty");
        int chosen = cJSON_IsString(difficulty) ? port_difficulty_from_name(difficulty->valuestring) : -1;

        s.difficulty = chosen >= 0 ? chosen : fallback.difficulty;
    }
    s.fullscreen = read_bool(root, "fullscreen", fallback.fullscreen);
    s.sharp = read_bool(root, "sharp", fallback.sharp);
    s.extended_stats = read_bool(root, "extended_stats", fallback.extended_stats);
    s.pickup_card = read_bool(root, "pickup_card", fallback.pickup_card);
    s.even_diagonals = read_bool(root, "even_diagonals", fallback.even_diagonals);
    s.modern_gun_view = read_bool(root, "modern_gun_view", fallback.modern_gun_view);
    s.pause_when_open = read_bool(root, "pause_when_open", fallback.pause_when_open);
    s.save_slot = read_int(root, "save_slot", (Range){1, PORT_SAVE_SLOT_MOST}, fallback.save_slot);
    s.setup_version = read_int(root, "setup_version", (Range){0, 1000000}, fallback.setup_version);
    s.automap = read_automap(cJSON_GetObjectItemCaseSensitive(root, "automap"), fallback.automap);
    s.volumes = read_audio(cJSON_GetObjectItemCaseSensitive(root, "audio"), fallback.volumes);
    {
        const cJSON *shape = cJSON_GetObjectItemCaseSensitive(root, "widescreen");
        int choice = cJSON_IsString(shape) ? port_shape_from_name(shape->valuestring) : -1;

        s.widescreen = choice >= 0 ? choice : fallback.widescreen;
    }
    {
        const cJSON *hud = cJSON_GetObjectItemCaseSensitive(root, "widescreen_hud");
        int area = cJSON_IsString(hud) ? port_hud_area_from_name(hud->valuestring) : -1;

        s.widescreen_hud = area >= 0 ? area : fallback.widescreen_hud;
    }
    {
        const cJSON *menus = cJSON_GetObjectItemCaseSensitive(root, "widescreen_menus");
        int choice = cJSON_IsString(menus) ? port_menus_from_name(menus->valuestring) : -1;

        s.widescreen_menus = choice >= 0 ? choice : fallback.widescreen_menus;
    }
    s.fov = read_int(root, "fov", (Range){PORT_FOV_LEAST, PORT_FOV_MOST}, fallback.fov);
    {
        const cJSON *aa = cJSON_GetObjectItemCaseSensitive(root, "antialias");
        int method = cJSON_IsString(aa) ? port_antialias_from_name(aa->valuestring) : -1;

        s.antialias = method >= 0 ? method : fallback.antialias;
    }
    {
        const cJSON *taps = cJSON_GetObjectItemCaseSensitive(root, "anisotropy");

        s.anisotropy = cJSON_IsNumber(taps) && taps->valuedouble == (double)taps->valueint &&
                               port_anisotropy_valid(taps->valueint)
                           ? taps->valueint
                           : fallback.anisotropy;
    }
    {
        const cJSON *shader = cJSON_GetObjectItemCaseSensitive(root, "screen_shader");
        int chosen = cJSON_IsString(shader) ? port_screen_shader_from_name(shader->valuestring) : -1;

        s.screen_shader = chosen >= 0 ? chosen : fallback.screen_shader;
    }
    for (int i = 0; i < PORT_LOOK_COUNT; i++) {
        const PortLookSetting *l = port_look_setting(i);

        s.screen_look.value[i] = read_int(root, l->name, (Range){l->least, l->most}, fallback.screen_look.value[i]);
    }
    port_controls_from_json(cJSON_GetObjectItemCaseSensitive(root, "controls"), &s.controls);
    cJSON_Delete(root);
    return s;
}

char *port_settings_text(const PortSettings *settings) {
    cJSON *root = cJSON_CreateObject();
    cJSON *controls;
    char *text;

    if (root == NULL) {
        return NULL;
    }
    if (cJSON_AddStringToObject(root, "renderer", renderer_name(settings->renderer)) == NULL ||
        (settings->scale == PORT_SCALE_AUTO ? cJSON_AddStringToObject(root, "scale", "auto") == NULL
                                            : cJSON_AddNumberToObject(root, "scale", settings->scale) == NULL) ||
        (settings->frame_rate == PORT_PACING_SCREEN
             ? cJSON_AddStringToObject(root, "frame_rate", "screen") == NULL
             : cJSON_AddNumberToObject(root, "frame_rate", settings->frame_rate) == NULL) ||
        cJSON_AddBoolToObject(root, "vsync", settings->vsync) == NULL ||
        cJSON_AddBoolToObject(root, "adaptive_sync", settings->adaptive_sync) == NULL ||
        cJSON_AddNumberToObject(root, "game_speed", (double)settings->game_speed_q / PORT_GAME_SPEED_LEAST_Q) == NULL ||
        port_hud_fade_choice(settings->hud_fade) == NULL ||
        cJSON_AddStringToObject(root, "hud_fade", port_hud_fade_choice(settings->hud_fade)->name) == NULL ||
        port_difficulty_choice(settings->difficulty) == NULL ||
        cJSON_AddStringToObject(root, "difficulty", port_difficulty_choice(settings->difficulty)->name) == NULL ||
        port_crosshair_choice(settings->crosshair) == NULL ||
        cJSON_AddStringToObject(root, "crosshair", port_crosshair_choice(settings->crosshair)->name) == NULL ||
        cJSON_AddStringToObject(root, "language", settings->english ? "en" : "ja") == NULL ||
        cJSON_AddStringToObject(root, "draw_path", settings->draw_native ? "native" : "ps2") == NULL ||
        cJSON_AddBoolToObject(root, "native_draw", settings->native_draw) == NULL ||
        cJSON_AddBoolToObject(root, "ps2_scanout", settings->ps2_scanout) == NULL ||
        cJSON_AddBoolToObject(root, "flicker_filter", settings->flicker_filter) == NULL ||
        cJSON_AddBoolToObject(root, "fullscreen", settings->fullscreen) == NULL ||
        cJSON_AddBoolToObject(root, "sharp", settings->sharp) == NULL ||
        cJSON_AddBoolToObject(root, "extended_stats", settings->extended_stats) == NULL ||
        cJSON_AddBoolToObject(root, "pickup_card", settings->pickup_card) == NULL ||
        cJSON_AddBoolToObject(root, "even_diagonals", settings->even_diagonals) == NULL ||
        cJSON_AddBoolToObject(root, "modern_gun_view", settings->modern_gun_view) == NULL ||
        cJSON_AddBoolToObject(root, "pause_when_open", settings->pause_when_open) == NULL ||
        cJSON_AddNumberToObject(root, "save_slot", settings->save_slot) == NULL ||
        cJSON_AddNumberToObject(root, "setup_version", settings->setup_version) == NULL ||
        cJSON_AddStringToObject(root, "widescreen",
                                port_shape_choice(settings->widescreen) != NULL
                                    ? port_shape_choice(settings->widescreen)->name
                                    : "off") == NULL ||
        cJSON_AddStringToObject(root, "widescreen_hud",
                                port_hud_area(settings->widescreen_hud) != NULL
                                    ? port_hud_area(settings->widescreen_hud)->name
                                    : "corner") == NULL ||
        cJSON_AddStringToObject(root, "widescreen_menus",
                                port_menus_choice(settings->widescreen_menus) != NULL
                                    ? port_menus_choice(settings->widescreen_menus)->name
                                    : "spread") == NULL ||
        cJSON_AddNumberToObject(root, "fov", settings->fov) == NULL ||
        cJSON_AddStringToObject(root, "antialias",
                                port_antialias(settings->antialias) != NULL ? port_antialias(settings->antialias)->name
                                                                            : "off") == NULL ||
        cJSON_AddNumberToObject(root, "anisotropy", settings->anisotropy) == NULL ||
        cJSON_AddStringToObject(root, "screen_shader",
                                port_screen_shader(settings->screen_shader) != NULL
                                    ? port_screen_shader(settings->screen_shader)->name
                                    : "off") == NULL) {
        cJSON_Delete(root);
        return NULL;
    }
    for (int i = 0; i < PORT_LOOK_COUNT; i++) {
        if (cJSON_AddNumberToObject(root, port_look_setting(i)->name, settings->screen_look.value[i]) == NULL) {
            cJSON_Delete(root);
            return NULL;
        }
    }
    if (!write_automap(root, &settings->automap) || !write_audio(root, &settings->volumes)) {
        cJSON_Delete(root);
        return NULL;
    }
    controls = port_controls_to_json(&settings->controls);
    if (controls == NULL || !cJSON_AddItemToObject(root, "controls", controls)) {
        cJSON_Delete(controls); /* (NULL, or not taken) */
        cJSON_Delete(root);
        return NULL;
    }
    text = cJSON_Print(root);
    cJSON_Delete(root);
    return text;
}

int port_settings_kept(int argc, char **argv) {
    /* (the options a test or a developer's run gives: such a run is the same whatever the player chose) */
    static const char *const tests[] = {"--headless",   "--press",        "--dump-frames",   "--compare-renderers",
                                        "--record-gs",  "--frames",       "--teleport",      "--fast",
                                        "--event",      "--debug-at",     "--dev-menu-shot", "--profile-at",
                                        "--start-area", "--trace-player", "--trace-kernel", "--place",
                                        "--kill",       "--key"};

    for (int i = 1; i < argc; i++) {
        for (size_t t = 0; t < sizeof(tests) / sizeof(tests[0]); t++) {
            if (strcmp(argv[i], tests[t]) == 0) {
                return 0;
            }
        }
    }
    return 1;
}
