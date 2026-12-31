/* port/platform/settings_json.c: settings.json read and written, and which runs keep it */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/auto_scale.h"
#include "port/platform.h"
#include "port/crosshair.h"
#include "port/difficulty.h"
#include "port/hud_fade.h"
#include "port/settings.h"
#include "port/anisotropy.h"
#include "port/antialias.h"
#include "port/pacing.h"
#include "port/play_controls.h"
#include "port/screen_shader.h"
#include "port/fov.h"
#include "port/widescreen.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static PortSettings defaults;

static int same(PortSettings a, PortSettings b) {
    return a.renderer == b.renderer && a.scale == b.scale && a.frame_rate == b.frame_rate && a.vsync == b.vsync &&
           a.adaptive_sync == b.adaptive_sync && a.game_speed_q == b.game_speed_q && a.hud_fade == b.hud_fade &&
           a.crosshair == b.crosshair && a.difficulty == b.difficulty && a.even_diagonals == b.even_diagonals &&
           a.modern_gun_view == b.modern_gun_view &&
           a.extended_stats == b.extended_stats && a.pickup_card == b.pickup_card &&
           a.pause_when_open == b.pause_when_open &&
           a.save_slot == b.save_slot && a.setup_version == b.setup_version &&
           memcmp(&a.automap, &b.automap, sizeof(a.automap)) == 0 && a.native_draw == b.native_draw &&
           a.draw_native == b.draw_native && a.english == b.english &&
           a.ps2_scanout == b.ps2_scanout && a.flicker_filter == b.flicker_filter && a.fullscreen == b.fullscreen && a.sharp == b.sharp &&
           a.widescreen == b.widescreen && a.widescreen_hud == b.widescreen_hud &&
           a.widescreen_menus == b.widescreen_menus && a.fov == b.fov &&
           a.antialias == b.antialias && a.anisotropy == b.anisotropy && a.screen_shader == b.screen_shader &&
           memcmp(&a.screen_look, &b.screen_look, sizeof(a.screen_look)) == 0 &&
           memcmp(&a.volumes, &b.volumes, sizeof(a.volumes)) == 0 && port_controls_same(&a.controls, &b.controls);
}

#ifdef CITADEL_TEST_CONTROLS
#include <SDL3/SDL.h>

static void retired_names(void);
static void play_preset_settings(void);
static void confirm_button_settings(void);

/* port/platform/controls_sdl.c and controls_json.c: the bindings' text, and "controls" read and written */
static void controls(void) {
    static const char *const texts[] = {"key:Space", "key:F2", "mouse:left", "mouse:x2", "mouse:wheelup",
                                        "mouse:wheeldown", "pad:a", "pad:paddle1",
                                        "trigger:lefttrigger", "joy:12", "stick:left_up", "stick:right_right",
                                        "none"};
    static const char *const bad[] = {"key:", "key:NoSuchKey", "mouse:x9", "pad:nothing", "trigger:leftx",
                                      "joy:256", "joy:-1", "joy:", "joy:1x", "stick:", "stick:up", "space", ""};
    char out[64];
    int binding;

    for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
        CHECK(port_controls_binding_parse(texts[i], &binding));
        port_controls_binding_text(binding, out, sizeof(out));
        CHECK(strcmp(out, texts[i]) == 0);
        port_controls_binding_label(binding, out, sizeof(out));
        CHECK(out[0] != 0 && out[0] != '?');
    }
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        binding = 7;
        CHECK(!port_controls_binding_parse(bad[i], &binding) && binding == BINDING_NONE);
    }
    for (int action = 0; action < ACTION_COUNT; action++) {
        CHECK(port_controls_action_from_id(port_controls_action_id(action)) == action);
    }
    CHECK(port_controls_action_from_id("jump") == -1);

    /* a changed table written and read back the same; only the changed actions written */
    PortSettings chosen = defaults;
    chosen.controls.bindings[ACTION_STATUS_MENU][1] = BINDING_MOUSE | 1;
    chosen.controls.bindings[ACTION_ITEM_GUIDE][3] = BINDING_JOY | 200;
    chosen.controls.bindings[ACTION_GAME_SAVE][0] = BINDING_NONE;
    chosen.controls.trigger_press = 20;
    chosen.controls.stick_turn_speed = 75;
    chosen.controls.invert_stick_y = 1;
    chosen.controls.mouse_look = 0;
    chosen.controls.menu_mouse = 0;
    chosen.controls.stat_tips = 0;
    chosen.controls.mouse_sensitivity = 2.5;
    chosen.controls.invert_y = 1;
    char *text = port_settings_text(&chosen);
    CHECK(text != NULL && strstr(text, "\"mouse_invert_y\"") != NULL && strstr(text, "\"invert_y\"") == NULL);
    CHECK(text != NULL && strstr(text, "\"status_menu\"") != NULL && strstr(text, "\"interact\"") == NULL);
    CHECK(same(port_settings_parse(text, defaults), chosen));
    free(text);

    /* each action's slots: those given, the rest none; a wrong one left as it was; out of range not taken */
    PortSettings s = port_settings_parse("{\"controls\": {\"trigger_press\": 100, \"invert_stick_x\": true,"
                                         " \"bindings\": {\"item_data\": [\"key:G\"], \"jump\": [\"key:J\"],"
                                         " \"item_guide\": [\"key:Nope\", \"key:H\", \"pad:y\", \"none\", \"key:X\"]}}}",
                                         defaults);
    CHECK(s.controls.trigger_press == PORT_TRIGGER_PRESS_DEFAULT && s.controls.invert_stick_x == 1);
    CHECK(port_controls_binding_parse("key:G", &binding) && s.controls.bindings[ACTION_ITEM_DATA][0] == binding);
    CHECK(s.controls.bindings[ACTION_ITEM_DATA][1] == BINDING_NONE &&
          s.controls.bindings[ACTION_ITEM_DATA][2] == BINDING_NONE);
    CHECK(s.controls.bindings[ACTION_ITEM_GUIDE][0] == defaults.controls.bindings[ACTION_ITEM_GUIDE][0]); /* (kept) */
    CHECK(port_controls_binding_parse("key:H", &binding) && s.controls.bindings[ACTION_ITEM_GUIDE][1] == binding);
    CHECK(memcmp(s.controls.bindings[ACTION_INTERACT], defaults.controls.bindings[ACTION_INTERACT],
                 sizeof(defaults.controls.bindings[ACTION_INTERACT])) == 0);
    s = port_settings_parse("{\"controls\": {\"mouse_sensitivity\": 50, \"mouse_look\": 1}}", defaults);
    CHECK(s.controls.mouse_sensitivity == 1.0 && s.controls.mouse_look == 1); /* (out of range; not a bool) */
    s = port_settings_parse("{\"controls\": {\"stick_turn_speed\": 49}}", defaults);
    CHECK(s.controls.stick_turn_speed == PORT_STICK_TURN_SPEED_DEFAULT); /* (under the slowest) */
    s = port_settings_parse("{\"controls\": {\"stick_turn_speed\": 300}}", defaults);
    CHECK(s.controls.stick_turn_speed == PORT_STICK_TURN_SPEED_MAX);
    s = port_settings_parse("{\"controls\": {\"mouse_sensitivity\": 0.5, \"mouse_look\": false}}", defaults);
    CHECK(s.controls.mouse_sensitivity == 0.5 && s.controls.mouse_look == 0);
    CHECK(s.controls.menu_mouse == 1); /* (on, unless it says not) */
    CHECK(s.controls.stat_tips == 1);
    s = port_settings_parse("{\"controls\": {\"menu_mouse\": false}}", defaults);
    CHECK(s.controls.menu_mouse == 0);
    s = port_settings_parse("{\"controls\": {\"stat_tooltips\": false}}", defaults);
    CHECK(s.controls.stat_tips == 0 && s.controls.menu_mouse == 1);
    s = port_settings_parse("{\"controls\": {\"invert_y\": true}}", defaults); /* (the old name: left out) */
    CHECK(s.controls.invert_y == 0);
    s = port_settings_parse("{\"controls\": {\"invert_y\": false, \"mouse_invert_y\": true}}", defaults);
    CHECK(s.controls.invert_y == 1);
    retired_names();
    play_preset_settings();
    confirm_button_settings();
}

/* The bindings' old names, the DualShock 2's buttons and sticks: "triangle" and "square" are the menus' own actions
   now, the rest are left out, and none is written again */
static void retired_names(void) {
    int key_e, key_f, key_g, key_h;

    port_controls_binding_parse("key:E", &key_e);
    port_controls_binding_parse("key:F", &key_f);
    port_controls_binding_parse("key:G", &key_g);
    port_controls_binding_parse("key:H", &key_h);

    /* a player who had put E on interacting and confirming, F on magic and the item's data, by both tables */
    PortSettings s = port_settings_parse(
        "{\"controls\": {\"invert_y\": true, \"play_preset\": \"type_4\", \"bindings\": {"
        "\"circle\": [\"key:E\", \"none\", \"pad:b\", \"none\"], \"square\": [\"key:F\", \"none\", \"pad:x\", \"none\"],"
        "\"magic\": [\"key:F\", \"none\", \"pad:x\", \"none\"], \"interact\": [\"key:E\", \"none\", \"pad:b\", \"none\"]}}}",
        defaults);
    CHECK(s.controls.bindings[ACTION_INTERACT][0] == key_e && s.controls.bindings[ACTION_MAGIC][0] == key_f &&
          s.controls.bindings[ACTION_ITEM_DATA][0] == key_f && s.controls.invert_y == 0);
    CHECK(same(s, defaults)); /* (what everybody starts with now) */

    /* only the menus' button changed: the play action keeps its own; the old names carried over to the menus' */
    s = port_settings_parse("{\"controls\": {\"bindings\": {\"circle\": [\"key:G\"], \"left_stick_up\": [\"key:G\"],"
                            " \"triangle\": [\"key:G\"], \"square\": [\"key:G\"], \"item_data\": [\"key:H\"]}}}",
                            defaults);
    CHECK(s.controls.bindings[ACTION_INTERACT][0] == key_e);
    CHECK(s.controls.bindings[ACTION_ITEM_GUIDE][0] == key_g && s.controls.bindings[ACTION_ITEM_DATA][0] == key_h);
    char *text = port_settings_text(&s);
    CHECK(text != NULL && strstr(text, "\"item_guide\"") != NULL && strstr(text, "\"triangle\"") == NULL &&
          strstr(text, "\"circle\":") == NULL && strstr(text, "\"left_stick_up\"") == NULL);
    free(text);
}

/* "play_preset": the play actions from that preset, "bindings" changing some; only those differing written */
static void play_preset_settings(void) {
    int binding;

    CHECK(defaults.controls.play_preset == PLAY_PRESET_DEFAULT &&
          port_controls_preset_of(&defaults.controls) == PLAY_PRESET_DEFAULT);
    PortSettings s = port_settings_parse("{\"controls\": {\"play_preset\": \"type_1\","
                                         " \"bindings\": {\"fire\": [\"key:G\"]}}}",
                                         defaults);
    CHECK(s.controls.play_preset == PLAY_PRESET_TYPE_1 && port_controls_preset_of(&s.controls) == -1);
    CHECK(port_controls_binding_parse("key:G", &binding) && s.controls.bindings[ACTION_FIRE][0] == binding);
    PortControls type_1 = defaults.controls;
    port_controls_apply_preset(&type_1, PLAY_PRESET_TYPE_1);
    CHECK(memcmp(s.controls.bindings[ACTION_TURN_LEFT], type_1.bindings[ACTION_TURN_LEFT],
                 sizeof(type_1.bindings[ACTION_TURN_LEFT])) == 0);
    CHECK(memcmp(s.controls.bindings[ACTION_ITEM_GUIDE], defaults.controls.bindings[ACTION_ITEM_GUIDE],
                 sizeof(type_1.bindings[ACTION_ITEM_GUIDE])) == 0); /* (the menus' actions are not the preset's) */

    char *text = port_settings_text(&s);
    CHECK(text != NULL && strstr(text, "\"type_1\"") != NULL && strstr(text, "\"fire\"") != NULL &&
          strstr(text, "\"turn_left\"") == NULL);
    CHECK(same(port_settings_parse(text, defaults), s));
    free(text);

    s = port_settings_parse("{\"controls\": {\"play_preset\": \"type_9\"}}", defaults); /* (no such: kept) */
    CHECK(s.controls.play_preset == PLAY_PRESET_DEFAULT && port_controls_preset_of(&s.controls) == PLAY_PRESET_DEFAULT);
    for (int preset = 0; preset < PLAY_PRESET_COUNT; preset++) {
        PortControls c = defaults.controls;
        port_controls_apply_preset(&c, preset);
        CHECK(port_controls_preset_of(&c) == preset && c.play_preset == preset);
        CHECK(play_preset_from_id(play_preset_id(preset)) == preset && play_preset_label(preset)[0] != 0);
    }
    CHECK(play_preset_from_id("type_5") == -1);
}

/* "confirm_button": Cross trades the controller's two buttons, whatever the preset, and is no rebinding */
static void confirm_button_settings(void) {
    const int south = BINDING_PAD | SDL_GAMEPAD_BUTTON_SOUTH, east = BINDING_PAD | SDL_GAMEPAD_BUTTON_EAST;
    PortSettings s = port_settings_parse("{\"controls\": {\"confirm_button\": \"cross\", \"play_preset\": \"type_1\"}}",
                                         defaults);

    CHECK(defaults.controls.confirm_button == PORT_CONFIRM_CIRCLE);
    CHECK(defaults.controls.bindings[ACTION_INTERACT][BINDING_PAD_SLOT] == east);
    CHECK(s.controls.confirm_button == PORT_CONFIRM_CROSS);
    CHECK(s.controls.bindings[ACTION_INTERACT][BINDING_PAD_SLOT] == south);
    CHECK(s.controls.bindings[ACTION_STATUS_MENU][BINDING_PAD_SLOT] == east);
    CHECK(s.controls.bindings[ACTION_INTERACT][0] == defaults.controls.bindings[ACTION_INTERACT][0]); /* (keys stay) */
    CHECK(port_controls_preset_of(&s.controls) == PLAY_PRESET_TYPE_1);

    char *text = port_settings_text(&s);
    CHECK(text != NULL && strstr(text, "\"confirm_button\"") != NULL && strstr(text, "\"interact\"") == NULL &&
          strstr(text, "\"status_menu\"") == NULL);
    CHECK(same(port_settings_parse(text, defaults), s));
    free(text);

    for (int preset = 0; preset < PLAY_PRESET_COUNT; preset++) { /* a preset chosen after keeps it */
        port_controls_apply_preset(&s.controls, preset);
        CHECK(s.controls.bindings[ACTION_INTERACT][BINDING_PAD_SLOT] == south);
        CHECK(port_controls_preset_of(&s.controls) == preset);
    }
    s.controls.bindings[ACTION_STATUS_MENU][BINDING_PAD_SLOT] = BINDING_PAD | SDL_GAMEPAD_BUTTON_NORTH; /* the player's own */
    port_controls_set_confirm(&s.controls, PORT_CONFIRM_COUNT);
    CHECK(s.controls.confirm_button == PORT_CONFIRM_CROSS);
    port_controls_set_confirm(&s.controls, PORT_CONFIRM_CIRCLE);
    CHECK(s.controls.bindings[ACTION_INTERACT][BINDING_PAD_SLOT] == east);
    CHECK(s.controls.bindings[ACTION_STATUS_MENU][BINDING_PAD_SLOT] == (BINDING_PAD | SDL_GAMEPAD_BUTTON_NORTH));

    s = port_settings_parse("{\"controls\": {\"confirm_button\": \"cross\", \"bindings\": {\"interact\": [\"none\","
                            " \"none\", \"pad:x\"]}}}", defaults);
    CHECK(s.controls.bindings[ACTION_INTERACT][BINDING_PAD_SLOT] == (BINDING_PAD | SDL_GAMEPAD_BUTTON_WEST));
    s = port_settings_parse("{\"controls\": {\"confirm_button\": 1}}", defaults);
    CHECK(port_controls_same(&s.controls, &defaults.controls));
}

/* controls_sdl.c's rebinding: a slot set, and a slot waiting for the next key or button */
static void rebinding(void) {
    SDL_Event event;
    int action = -1, slot = -1;

    port_controls_set_binding(ACTION_INTERACT, 1, BINDING_KEY | SDL_SCANCODE_X);
    CHECK(port_controls()->bindings[ACTION_INTERACT][1] == (BINDING_KEY | SDL_SCANCODE_X));
    port_controls_set_binding(ACTION_COUNT, 0, BINDING_NONE); /* (no such action, no such slot: nothing) */
    port_controls_set_binding(ACTION_INTERACT, BINDING_SLOTS, BINDING_NONE);
    port_controls_set_binding(-1, -1, BINDING_NONE);

    memset(&event, 0, sizeof(event));
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.scancode = SDL_SCANCODE_K;
    CHECK(!port_controls_listening(NULL, NULL) && port_controls_event(&event) == 0); /* (not waiting: not taken) */
    port_controls_listen(ACTION_INTERACT, 0);
    CHECK(port_controls_listening(&action, &slot) && action == ACTION_INTERACT && slot == 0);
    CHECK(port_controls_event(&event) == 1 && !port_controls_listening(NULL, NULL));
    CHECK(port_controls()->bindings[ACTION_INTERACT][0] == (BINDING_KEY | SDL_SCANCODE_K));

    port_controls_listen(ACTION_INTERACT, BINDING_PAD_SLOT); /* a controller's slot: a key is taken, not bound */
    CHECK(port_controls_event(&event) == 1 && port_controls_listening(NULL, NULL));
    event.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    event.gbutton.button = SDL_GAMEPAD_BUTTON_NORTH;
    CHECK(port_controls_event(&event) == 1);
    CHECK(port_controls()->bindings[ACTION_INTERACT][BINDING_PAD_SLOT] == (BINDING_PAD | SDL_GAMEPAD_BUTTON_NORTH));

    port_controls_listen(ACTION_INTERACT, 1); /* Delete empties the slot; F1 stops, the slot as it was */
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.scancode = SDL_SCANCODE_DELETE;
    CHECK(port_controls_event(&event) == 1 && port_controls()->bindings[ACTION_INTERACT][1] == BINDING_NONE);
    port_controls_listen(ACTION_INTERACT, 0);
    event.key.scancode = SDL_SCANCODE_F1;
    CHECK(port_controls_event(&event) == 1 && !port_controls_listening(NULL, NULL));
    CHECK(port_controls()->bindings[ACTION_INTERACT][0] == (BINDING_KEY | SDL_SCANCODE_K));
    port_controls_listen(ACTION_INTERACT, 0); /* a release passes; the cancel stops */
    event.type = SDL_EVENT_KEY_UP;
    CHECK(port_controls_event(&event) == 0 && port_controls_listening(NULL, NULL));
    port_controls_listen_cancel();
    CHECK(!port_controls_listening(NULL, NULL));
    port_controls_listen(ACTION_COUNT, 0); /* (no such action: nothing waits) */
    CHECK(!port_controls_listening(NULL, NULL));

    /* the wheel: a whole notch binds a slot (a touchpad's parts add up), and in play is a press for a moment */
    memset(&event, 0, sizeof(event));
    event.type = SDL_EVENT_MOUSE_WHEEL;
    event.wheel.y = -0.5f;
    port_controls_listen(ACTION_ITEM_DATA, 0);
    CHECK(port_controls_event(&event) == 1 && port_controls_listening(NULL, NULL));
    CHECK(port_controls_event(&event) == 1 && !port_controls_listening(NULL, NULL));
    CHECK(port_controls()->bindings[ACTION_ITEM_DATA][0] == (BINDING_MOUSE | MOUSE_WHEEL_DOWN));
    CHECK((port_controls_read(1, NULL, 1).buttons & PAD_SQUARE) == 0); /* (binding it is not a press) */
    event.wheel.y = -1.0f;
    port_controls_host_action(&event, 0);
    CHECK((port_controls_read(1, NULL, 1).buttons & PAD_SQUARE) != 0);
    CHECK((port_controls_read(0, NULL, 1).buttons & PAD_SQUARE) == 0); /* (not the window's) */
    SDL_Delay(100);
    CHECK((port_controls_read(1, NULL, 1).buttons & PAD_SQUARE) == 0); /* (let go) */

    /* a controller's slot takes a stick pushed most of the way, not a nudge; a key's slot not at all */
    memset(&event, 0, sizeof(event));
    event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    event.gaxis.axis = SDL_GAMEPAD_AXIS_RIGHTX;
    event.gaxis.value = -9000;
    port_controls_listen(ACTION_TURN_LEFT, BINDING_PAD_SLOT + 1);
    CHECK(port_controls_event(&event) == 1 && port_controls_listening(NULL, NULL));
    event.gaxis.value = -30000;
    CHECK(port_controls_event(&event) == 1 && !port_controls_listening(NULL, NULL));
    CHECK(port_controls()->bindings[ACTION_TURN_LEFT][BINDING_PAD_SLOT + 1] == (BINDING_STICK | STICK_HALF_RIGHT_LEFT));
    event.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTY;
    event.gaxis.value = 30000;
    port_controls_listen(ACTION_WALK_BACK, 1);
    CHECK(port_controls_event(&event) == 1 && port_controls_listening(NULL, NULL));
    port_controls_listen_cancel();
    port_controls_listen(ACTION_WALK_BACK, BINDING_PAD_SLOT);
    CHECK(port_controls_event(&event) == 1 &&
          port_controls()->bindings[ACTION_WALK_BACK][BINDING_PAD_SLOT] == (BINDING_STICK | STICK_HALF_LEFT_DOWN));
}
#endif

int main(void) {
    defaults = (PortSettings){PORT_RENDERER_SCENE,
                              1,
                              60,
                              1,
                              0,
                              0,
                              0,
                              0,
                              PORT_SHAPE_4_3,
                              PORT_HUD_EDGES,
                              PORT_MENUS_SPREAD,
                              PORT_FOV_GAME,
                              PORT_AA_OFF,
                              PORT_ANISO_OFF,
                              PORT_SCREEN_OFF,
                              port_screen_look_defaults(),
                              0,
                              0,
                              0,
                              1,
                              PORT_HUD_FADE_OFF,
                              PORT_CROSSHAIR_OFF,
                              4,
                              {0, 1, 0, 28, 40, 85},
                              port_controls_defaults(),
                              1};
    PortSettings chosen = {PORT_RENDERER_NATIVE,
                           3,
                           240,
                           0,
                           1,
                           1,
                           1,
                           1,
                           PORT_SHAPE_21_9,
                           PORT_HUD_16_9,
                           PORT_MENUS_CENTRED,
                           90,
                           PORT_AA_FXAA,
                           8,
                           PORT_SCREEN_CRT_HYLLIAN,
                           port_screen_look_defaults(),
                           1,
                           1,
                           1,
                           0,
                           PORT_HUD_FADE_HIDE,
                           PORT_CROSSHAIR_ALWAYS,
                           6,
                           {1, 0, 3, 40, 100, 60},
                           port_controls_defaults(),
                           0};
    chosen.english = 1;
    chosen.even_diagonals = 1;
    chosen.modern_gun_view = 1;
    CHECK(port_settings_parse("{\"language\":\"en\"}", defaults).english == 1);
    CHECK(port_settings_parse("{\"language\":\"ja\"}", chosen).english == 0);
    CHECK(port_settings_parse("{\"language\":\"bogus\"}", chosen).english == 1);
    CHECK(port_settings_parse("{\"language\":true}", defaults).english == 0);
    CHECK(port_settings_parse("{}", chosen).english == 1);
    CHECK(port_settings_parse("{}", defaults).pickup_card == 1);
    CHECK(port_settings_parse("{\"pickup_card\":false}", defaults).pickup_card == 0);
    chosen.draw_native = 1;
    CHECK(port_settings_parse("{\"draw_path\":\"ps2\"}", chosen).draw_native == 0);
    CHECK(port_settings_parse("{\"draw_path\":\"native\"}", defaults).draw_native == 1);
    CHECK(port_settings_parse("{\"draw_path\":\"bad\"}", chosen).draw_native == 1);
    CHECK(port_settings_parse("{\"draw_path\":false}", chosen).draw_native == 1);
    CHECK(port_settings_parse("{\"draw\":\"ps2\"}", chosen).draw_native == 1); /* (the old key: not a choice) */
    defaults.volumes = port_volumes_defaults();
    chosen.volumes = (PortVolumes){{90, 50, 25, 70, 0, 60, 30}, 0};
    chosen.screen_look.value[PORT_LOOK_RETRO_TINT] = PORT_RETRO_TINT_AMBER;
    chosen.screen_look.value[PORT_LOOK_CRT_SCANLINES] = 40;
    char *text = port_settings_text(&chosen);

    /* written and read back the same */
    CHECK(text != NULL);
    CHECK(same(port_settings_parse(text, defaults), chosen));
    free(text);

    /* nothing, or no object: the defaults whole */
    CHECK(same(port_settings_parse(NULL, defaults), defaults));
    CHECK(same(port_settings_parse("", defaults), defaults));
    CHECK(same(port_settings_parse("[1, 2]", defaults), defaults));
    CHECK(same(port_settings_parse("{\"scale\": 2", defaults), defaults)); /* (cut short) */

    /* each value of its kind and range taken, the others the defaults' */
    PortSettings s = port_settings_parse("{\"scale\": 2, \"frame_rate\": 120, \"sharp\": true}", defaults);
    CHECK(s.scale == 2 && s.frame_rate == 120 && s.sharp == 1 && s.renderer == PORT_RENDERER_SCENE);
    s = port_settings_parse("{\"scale\": \"auto\"}", s);
    CHECK(s.scale == PORT_SCALE_AUTO);
    {
        char *text = port_settings_text(&s);
        CHECK(text != NULL && strstr(text, "\"auto\"") != NULL && same(port_settings_parse(text, defaults), s));
        free(text);
    }
    s = port_settings_parse("{\"scale\": 9, \"frame_rate\": 400, \"renderer\": \"vulkan\", \"native_draw\": 0,"
                            " \"fullscreen\": \"yes\", \"scale\": 2.5}",
                            defaults);
    CHECK(same(s, defaults));
    s = port_settings_parse("{\"renderer\": \"gs\", \"frame_rate\": 30}", defaults);
    CHECK(s.renderer == PORT_RENDERER_GS && s.frame_rate == 30);
    s = port_settings_parse("{\"widescreen\": \"fill\"}", defaults);
    CHECK(s.widescreen == PORT_SHAPE_FILL);
    s = port_settings_parse("{\"widescreen\": \"16x9\"}", defaults);
    CHECK(s.widescreen == PORT_SHAPE_4_3);
    s = port_settings_parse("{\"widescreen_hud\": \"centred\"}", defaults);
    CHECK(s.widescreen_hud == PORT_HUD_CENTRED);
    s = port_settings_parse("{\"widescreen_hud\": \"middle\"}", defaults);
    CHECK(s.widescreen_hud == PORT_HUD_EDGES);
    s = port_settings_parse("{\"widescreen_menus\": \"centred\"}", defaults);
    CHECK(s.widescreen_menus == PORT_MENUS_CENTRED);
    s = port_settings_parse("{\"widescreen_menus\": \"left\"}", defaults);
    CHECK(s.widescreen_menus == PORT_MENUS_SPREAD);
    /* the automap's own object: each key in its range, the rest kept */
    s = port_settings_parse("{\"automap\": {\"enabled\": true, \"size\": 30, \"zoom\": 500, \"corner\": 2}}", defaults);
    CHECK(s.automap.enabled == 1 && s.automap.minimap_size == 30 && s.automap.minimap_zoom == 40 &&
          s.automap.minimap_corner == 2 && s.automap.opacity == 85);
    CHECK(!s.automap.cheat_items && !s.automap.cheat_mechanisms && !s.automap.cheat_reveal &&
          !s.automap.cheat_enemies);
    s = port_settings_parse("{\"automap\": {\"name\": false, \"cheat_items\": true, \"cheat_reveal\": true, "
                            "\"cheat_enemies\": true}}", defaults);
    CHECK(s.automap.cheat_items && !s.automap.cheat_mechanisms && s.automap.cheat_reveal && s.automap.cheat_enemies &&
          !s.automap.minimap_name);
    s = port_settings_parse("{\"automap\": true}", defaults);
    CHECK(memcmp(&s.automap, &defaults.automap, sizeof(s.automap)) == 0);
    s = port_settings_parse("{\"flicker_filter\": true}", defaults);
    CHECK(s.flicker_filter == 1 && s.ps2_scanout == 0);
    s = port_settings_parse("{\"pause_when_open\": false}", defaults);
    CHECK(s.pause_when_open == 0);
    s = port_settings_parse("{\"pause_when_open\": 7}", defaults); /* (not a bool: the default) */
    CHECK(s.pause_when_open == 1);
    s = port_settings_parse("{\"save_slot\": 7}", defaults);
    CHECK(s.save_slot == 7);
    s = port_settings_parse("{\"save_slot\": 0}", defaults); /* (the slots begin at 1: the default) */
    CHECK(s.save_slot == defaults.save_slot);
    s = port_settings_parse("{\"setup_version\": 1}", defaults);
    CHECK(s.setup_version == 1);
    s = port_settings_parse("{\"setup_version\": -3}", defaults); /* (below 0: the default, and it shows) */
    CHECK(s.setup_version == 0);
    s = port_settings_parse("{\"fov\": 100}", defaults);
    CHECK(s.fov == 100);
    s = port_settings_parse("{\"fov\": 150}", defaults);
    CHECK(s.fov == PORT_FOV_GAME);
    s = port_settings_parse("{\"antialias\": \"fxaa\"}", defaults);
    CHECK(s.antialias == PORT_AA_FXAA);
    s = port_settings_parse("{\"antialias\": \"msaa\"}", defaults);
    CHECK(s.antialias == PORT_AA_OFF);
    s = port_settings_parse("{\"antialias\": 1}", defaults);
    CHECK(s.antialias == PORT_AA_OFF);

    s = port_settings_parse("{\"anisotropy\": 16}", defaults);
    CHECK(s.anisotropy == 16);
    s = port_settings_parse("{\"anisotropy\": 3}", defaults);
    CHECK(s.anisotropy == PORT_ANISO_OFF);
    s = port_settings_parse("{\"anisotropy\": 4.5}", defaults);
    CHECK(s.anisotropy == PORT_ANISO_OFF);
    s = port_settings_parse("{\"anisotropy\": 32}", defaults);
    CHECK(s.anisotropy == PORT_ANISO_OFF);
    CHECK(port_anisotropy_valid(1) && port_anisotropy_valid(2) && port_anisotropy_valid(16));
    CHECK(!port_anisotropy_valid(0) && !port_anisotropy_valid(6) && !port_anisotropy_valid(-2) &&
          !port_anisotropy_valid(1L << 40));

    s = port_settings_parse("{\"screen_shader\": \"retro\", \"retro_bits\": 3, \"crt_mask\": 99}", defaults);
    CHECK(s.screen_shader == PORT_SCREEN_RETRO && s.screen_look.value[PORT_LOOK_RETRO_BITS] == 3 &&
          s.screen_look.value[PORT_LOOK_CRT_MASK] == defaults.screen_look.value[PORT_LOOK_CRT_MASK]);
    s = port_settings_parse("{\"screen_shader\": \"vhs\"}", defaults);
    CHECK(s.screen_shader == PORT_SCREEN_OFF);

    s = port_settings_parse("{\"frame_rate\": \"screen\", \"vsync\": true}", defaults);
    CHECK(s.frame_rate == PORT_PACING_SCREEN && s.vsync == 1 && s.adaptive_sync == 0);
    s = port_settings_parse("{\"hud_fade\": \"dim\"}", defaults);
    CHECK(s.hud_fade == PORT_HUD_FADE_DIM);
    s = port_settings_parse("{\"hud_fade\": \"fog\"}", defaults);
    CHECK(s.hud_fade == defaults.hud_fade);
    s = port_settings_parse("{\"hud_fade\": 2}", defaults);
    CHECK(s.hud_fade == defaults.hud_fade);
    for (int i = 0; i < PORT_CROSSHAIR_COUNT; i++) {
        PortSettings chosen = defaults;
        char *kept;

        chosen.crosshair = i;
        kept = port_settings_text(&chosen);
        CHECK(kept != NULL && port_settings_parse(kept, defaults).crosshair == i);
        free(kept);
    }
    s = port_settings_parse("{\"crosshair\": \"laser\"}", defaults);
    CHECK(s.crosshair == defaults.crosshair);
    s = port_settings_parse("{\"crosshair\": 2}", defaults);
    CHECK(s.crosshair == defaults.crosshair);
    for (int i = 0; i < PORT_DIFFICULTY_COUNT; i++) {
        PortSettings chosen = defaults;
        char *kept;

        chosen.difficulty = i;
        kept = port_settings_text(&chosen);
        CHECK(kept != NULL && port_settings_parse(kept, defaults).difficulty == i);
        free(kept);
    }
    s = port_settings_parse("{\"difficulty\": \"hard\"}", defaults);
    CHECK(s.difficulty == defaults.difficulty);
    s = port_settings_parse("{\"difficulty\": 1}", defaults);
    CHECK(s.difficulty == defaults.difficulty);
    s = port_settings_parse("{\"game_speed\": 1.75}", defaults);
    CHECK(s.game_speed_q == 7);
    s = port_settings_parse("{\"game_speed\": 3}", defaults);
    CHECK(s.game_speed_q == defaults.game_speed_q);
    s = port_settings_parse("{\"frame_rate\": 144}", defaults);
    CHECK(s.frame_rate == 144);
    s = port_settings_parse("{\"frame_rate\": 45}", defaults);
    CHECK(s.frame_rate == 45);
    s = port_settings_parse("{\"frame_rate\": 35}", defaults);
    CHECK(s.frame_rate == defaults.frame_rate);
    {
        PortSettings screen = defaults;
        screen.frame_rate = PORT_PACING_SCREEN;
        char *written = port_settings_text(&screen);
        CHECK(written != NULL && strstr(written, "\"frame_rate\":\t\"screen\"") != NULL);
        CHECK(same(port_settings_parse(written, defaults), screen));
        free(written);
    }

    /* "audio": the volumes and the mute, as Holyland's "volume" and "mute" with a volume for each line */
    CHECK(memcmp(&defaults.volumes, &(PortVolumes){{100, 100, 100, 100, 100, 100, 100}, 0}, sizeof(PortVolumes)) == 0);
    {
        PortSettings quiet = defaults;
        quiet.volumes = (PortVolumes){{80, 35, 0, 100, 5, 45, 15}, 1};
        char *written = port_settings_text(&quiet);
        CHECK(written != NULL && strstr(written, "\"audio\":\t{") != NULL);
        CHECK(written != NULL && strstr(written, "\"volume\":\t80") != NULL &&
              strstr(written, "\"mute\":\ttrue") != NULL && strstr(written, "\"music\":\t35") != NULL &&
              strstr(written, "\"effects\":\t0") != NULL && strstr(written, "\"area_music\":\t100") != NULL &&
              strstr(written, "\"menu_sounds\":\t5") != NULL && strstr(written, "\"footsteps\":\t45") != NULL &&
              strstr(written, "\"heartbeat\":\t15") != NULL);
        s = port_settings_parse(written, defaults);
        CHECK(same(s, quiet));
        free(written);
    }
    /* a settings.json from before (no "audio"): every volume 100, not muted, the rest as written */
    s = port_settings_parse("{\"fov\": 90, \"hud_fade\": \"dim\", \"automap\": {\"enabled\": true}}", defaults);
    CHECK(memcmp(&s.volumes, &defaults.volumes, sizeof(s.volumes)) == 0);
    CHECK(s.fov == 90 && s.hud_fade == PORT_HUD_FADE_DIM && s.automap.enabled == 1);
    /* each key its own: out of range, of another kind or missing, the fallback's */
    s = port_settings_parse("{\"audio\": {\"volume\": 150, \"music\": 40, \"effects\": \"loud\", \"area_music\": "
                            "-5, \"menu_sounds\": 12.5, \"mute\": 1}}",
                            defaults);
    CHECK(s.volumes.percent[PORT_VOLUME_MASTER] == 100 && s.volumes.percent[PORT_VOLUME_MUSIC] == 40 &&
          s.volumes.percent[PORT_VOLUME_EFFECTS] == 100 && s.volumes.percent[PORT_VOLUME_AREA_MUSIC] == 100 &&
          s.volumes.percent[PORT_VOLUME_MENU] == 100 && s.volumes.mute == 0);
    s = port_settings_parse("{\"audio\": 50}", defaults);
    CHECK(memcmp(&s.volumes, &defaults.volumes, sizeof(s.volumes)) == 0);

    /* the methods by name and back */
    for (int m = 0; m < PORT_AA_COUNT; m++) {
        CHECK(port_antialias_from_name(port_antialias(m)->name) == m);
    }
    CHECK(port_antialias(PORT_AA_COUNT) == NULL && port_antialias(-1) == NULL);
    CHECK(port_antialias_from_name(NULL) == -1 && port_antialias_from_name("FXAA") == -1);

    /* a test's options keep none */
    char *player[] = {"citadel", "--disc", "x.iso", "--frame-rate", "120"};
    char *test[] = {"citadel", "--disc", "x.iso", "--press", "600:circle"};
    char *headless[] = {"citadel", "--headless"};
    CHECK(port_settings_kept(5, player));
    CHECK(!port_settings_kept(5, test));
    CHECK(!port_settings_kept(2, headless));
#ifdef CITADEL_TEST_CONTROLS
    controls();
    rebinding();
#endif
    if (failures != 0) {
        fprintf(stderr, "settings_test: %d failed\n", failures);
        return 1;
    }
    printf("settings_test: all passed\n");
    return 0;
}
