/* Built without SDL3: no window, and the host's devices give nothing (port/include/port/window.h, input.h). */
#include <stdio.h>
#include <string.h>

#include "port/dev_menu.h"
#include "port/input.h"
#include "port/overlay.h"
#include "port/platform.h"
#include "port/play_controls.h"
#include "port/window.h"

int port_window_open(const PortGsDevice *gpu) {
    (void)gpu;
    return 0;
}

void port_window_close(void) {
}

int port_window_is_open(void) {
    return 0;
}

int port_window_takes_images(void) {
    return 0;
}

const PortGsFrame *port_window_picture(void) {
    return NULL;
}

void port_window_forget_pictures(void) {
}

void port_window_present(const PortGsFrame *frame) {
    (void)frame;
}

void port_window_present_later(const PortGsImage *image) {
    (void)image;
}

void port_window_poll(void) {
}

int port_window_read_motion(void) {
    return 0;
}

/* (the developer menu draws in the window: port/include/port/dev_menu.h) */
int dev_menu_add_shots(const char *spec) {
    (void)spec;
    return 0;
}

int port_window_sharp(void) {
    return 0;
}

void port_window_set_sharp(int sharp) {
    (void)sharp;
}

void port_window_set_vsync(int vsync) {
    port_options.vsync = vsync != 0;
}

int port_window_fullscreen(void) {
    return 0;
}

void port_window_set_fullscreen(int fullscreen) {
    (void)fullscreen;
}

void port_window_request_shot(void) {
    port_log("shot: built without a window");
}

void port_window_facts(char *out, size_t size) {
    if (size > 0) {
        snprintf(out, size, "Window: none (built without SDL3)\n");
    }
}

int port_window_open_url(const char *url) {
    port_log("no window to open %s with (built without SDL3)", url);
    return 0;
}

void port_window_ask_quit(void) {}

void port_window_set_size(int width, int height) {
    (void)width;
    (void)height;
}

int port_window_picture_size(int *width, int *height) {
    (void)width;
    (void)height;
    return 0;
}

int port_window_refresh_hz(void) {
    return 0;
}

int port_window_refresh(int every, double *at_s, double *period_s) {
    (void)every;
    (void)at_s;
    (void)period_s;
    return 0;
}

double port_window_pictures_per_second(void) {
    return 0.0;
}

/* (the overlays draw in the window: port/include/port/overlay.h) */
int port_overlay_init(void *sdl_window, void *sdl_renderer) {
    (void)sdl_window;
    (void)sdl_renderer;
    return -1;
}

void port_overlay_shutdown(void) {
}

int port_overlay_event(const void *sdl_event) {
    (void)sdl_event;
    return 0;
}

void port_overlay_draw(void) {
}

void port_overlay_draw_again(void) {
}

void port_overlay_notice(const char *text, double seconds) {
    (void)seconds;
    port_log("%s", text != NULL ? text : "");
}

void port_overlay_automap_press(const char *input) {
    (void)input;
}

int port_overlay_holds_input(void) {
    return 0;
}

int port_overlay_holds_game(void) {
    return 0;
}

void port_overlay_menu_show(const char *tab_id) {
    (void)tab_id;
    port_log("menu: built without a window");
}

void port_overlay_menu_press(const char *input) {
    (void)input;
    port_log("menu: built without a window");
}

void port_overlay_menu_setup(void) {
    port_log("menu: built without a window");
}

int port_overlay_profiler_shown(void) {
    return 0;
}

void port_overlay_profiler_show(int shown) {
    (void)shown;
    port_log("profiler: built without a window");
}

void port_overlay_profiler_key(char key) {
    port_log("profiler: Shift+%c: built without a window", key);
}

PortPadState port_input_host_state(void) {
    PortPadState none = {0, 0x80, 0x80, 0x80, 0x80};
    return none;
}

void port_input_host_rumble(PortPadMotors motors) {
    (void)motors;
}

PortPadState port_input_devices(void) {
    return port_input_host_state();
}

uint32_t port_play_host_amounts(float out[PLAY_ACTION_COUNT]) {
    memset(out, 0, sizeof(float) * PLAY_ACTION_COUNT);
    return 0;
}
