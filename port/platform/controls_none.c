/* The PC's controls without SDL (port/include/port/controls.h): a headless build has no devices, so no binding but
   "none" and the table all none. settings.json is never written by such a build (port_settings_kept). */
#include <stdio.h>
#include <string.h>

#include "port/controls.h"
#include "port/play_controls.h"

PortControls port_controls_defaults(void) {
    PortControls controls;

    memset(&controls, 0, sizeof(controls));
    controls.trigger_press = PORT_TRIGGER_PRESS_DEFAULT;
    controls.stick_turn_speed = PORT_STICK_TURN_SPEED_DEFAULT;
    controls.mouse_sensitivity = 1.0;
    controls.menu_mouse = 1;
    controls.stat_tips = 1;
    controls.play_preset = PLAY_PRESET_DEFAULT;
    return controls;
}

/* (no devices: every preset's slots are none) */
void port_controls_apply_preset(PortControls *controls, int preset) {
    if (preset >= 0 && preset < PLAY_PRESET_COUNT) {
        controls->play_preset = preset;
    }
}

void port_controls_set_confirm(PortControls *controls, int confirm_button) {
    if (confirm_button >= 0 && confirm_button < PORT_CONFIRM_COUNT) {
        controls->confirm_button = confirm_button;
    }
}

PortControls port_controls_unchanged(const PortControls *controls) {
    PortControls defaults = port_controls_defaults();

    port_controls_apply_preset(&defaults, controls->play_preset);
    port_controls_set_confirm(&defaults, controls->confirm_button);
    return defaults;
}

int port_controls_preset_of(const PortControls *controls) {
    return controls->play_preset;
}

static PortControls table;

void port_controls_set(const PortControls *controls) {
    table = *controls;
}

const PortControls *port_controls(void) {
    return &table;
}

const char *port_controls_action_id(int action) {
    (void)action;
    return "";
}

int port_controls_action_from_id(const char *id) {
    (void)id;
    return -1;
}

const char *port_controls_action_label(int action) {
    (void)action;
    return "";
}

void port_controls_binding_text(int binding, char *out, size_t size) {
    (void)binding;
    snprintf(out, size, "none");
}

int port_controls_binding_parse(const char *text, int *binding) {
    *binding = BINDING_NONE;
    return strcmp(text, "none") == 0;
}

void port_controls_binding_label(int binding, char *out, size_t size) {
    (void)binding;
    snprintf(out, size, "-");
}

const PlayFixedInput *play_fixed_inputs(size_t *count) {
    *count = 0;
    return NULL;
}

PortPadState port_controls_read(int keyboard_focused, void *sdl_gamepad, int in_menus) {
    PortPadState state = {0, 0x80, 0x80, 0x80, 0x80};

    (void)keyboard_focused;
    (void)sdl_gamepad;
    (void)in_menus;
    return state;
}

uint32_t port_controls_read_play(int keyboard_focused, void *sdl_gamepad, int in_menus, float out[PLAY_ACTION_COUNT]) {
    (void)keyboard_focused;
    (void)sdl_gamepad;
    (void)in_menus;
    memset(out, 0, sizeof(float) * PLAY_ACTION_COUNT);
    return 0;
}

void port_controls_note_device(const void *sdl_event) {
    (void)sdl_event;
}

int port_controls_host_action(const void *sdl_event, int in_menus) {
    (void)in_menus;
    (void)sdl_event;
    return -1;
}

void port_controls_set_binding(int action, int slot, int binding) {
    (void)action;
    (void)slot;
    (void)binding;
}

void port_controls_listen(int action, int slot) {
    (void)action;
    (void)slot;
}

int port_controls_listening(int *action, int *slot) {
    (void)action;
    (void)slot;
    return 0;
}

void port_controls_listen_cancel(void) {}

int port_controls_event(const void *sdl_event) {
    (void)sdl_event;
    return 0;
}
