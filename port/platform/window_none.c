/* Built without SDL3: no window, and the host's devices give nothing (port/include/port/window.h, input.h). */
#include "port/dev_menu.h"
#include "port/input.h"
#include "port/window.h"

int port_window_open(void) {
    return 0;
}

int port_window_is_open(void) {
    return 0;
}

void port_window_present(const PortGsFrame *frame) {
    (void)frame;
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

PortPadState port_input_host_state(void) {
    PortPadState none = {0, 0x80, 0x80, 0x80, 0x80};
    return none;
}

PortPadState port_input_devices(void) {
    return port_input_host_state();
}
