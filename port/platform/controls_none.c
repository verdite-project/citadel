/* The PC's controls without SDL (port/include/port/controls.h): a headless build has no devices, so no binding but
   "none" and the table all none. settings.json is never written by such a build (port_settings_kept). */
#include <stdio.h>
#include <string.h>

#include "port/controls.h"
#include "port/mouse_fire.h"

PortControls port_controls_defaults(void) {
    PortControls controls;

    memset(&controls, 0, sizeof(controls));
    controls.trigger_press = PORT_TRIGGER_PRESS_DEFAULT;
    controls.mouse_sensitivity = 1.0;
    return controls;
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

PortPadState port_controls_read(int keyboard_focused, void *sdl_gamepad) {
    PortPadState state = {0, 0x80, 0x80, 0x80, 0x80};

    (void)keyboard_focused;
    (void)sdl_gamepad;
    return state;
}

int port_controls_host_action(const void *sdl_event) {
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

int port_mouse_fire(void) {
    return 0;
}
