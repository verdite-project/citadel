/* The controller (port/include/port/input.h): --press's script and the host's devices. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "port/input.h"

#define MAX_PRESSES 1024
#define DEFAULT_HOLD_VBLANKS 6

typedef struct {
    long long from_vblank;
    long long hold_vblanks;
    uint16_t buttons;
} Press;

static Press presses[MAX_PRESSES];
static int press_count;

static const struct {
    const char *name;
    uint16_t bit;
} button_names[] = {
    {"select", PAD_SELECT}, {"l3", PAD_L3},     {"r3", PAD_R3},       {"start", PAD_START},
    {"up", PAD_UP},         {"right", PAD_RIGHT}, {"down", PAD_DOWN}, {"left", PAD_LEFT},
    {"l2", PAD_L2},         {"r2", PAD_R2},     {"l1", PAD_L1},       {"r1", PAD_R1},
    {"triangle", PAD_TRIANGLE}, {"circle", PAD_CIRCLE}, {"cross", PAD_CROSS}, {"square", PAD_SQUARE},
};

/* the button named by text[0..length), 0 if none */
static uint16_t button_of(const char *text, size_t length) {
    for (size_t i = 0; i < sizeof(button_names) / sizeof(button_names[0]); i++) {
        if (strlen(button_names[i].name) == length && strncmp(button_names[i].name, text, length) == 0) {
            return button_names[i].bit;
        }
    }
    return 0;
}

/* a whole decimal number >= 0 from text up to its end or ':'; -1 if there is none */
static long long number_of(const char **text) {
    char *end;
    long long value;

    if (**text < '0' || **text > '9') {
        return -1;
    }
    value = strtoll(*text, &end, 10);
    if (value < 0 || (*end != '\0' && *end != ':')) {
        return -1;
    }
    *text = end;
    return value;
}

int port_input_script_add(const char *spec) {
    Press press = {0, DEFAULT_HOLD_VBLANKS, 0};
    const char *at = spec;

    if (press_count >= MAX_PRESSES) {
        return 0;
    }
    press.from_vblank = number_of(&at);
    if (press.from_vblank < 0 || *at != ':') {
        return 0;
    }
    at++;
    for (;;) {
        size_t length = strcspn(at, "+:");
        uint16_t bit = button_of(at, length);

        if (bit == 0) {
            return 0;
        }
        press.buttons |= bit;
        at += length;
        if (*at != '+') {
            break;
        }
        at++;
    }
    if (*at == ':') {
        at++;
        press.hold_vblanks = number_of(&at);
        if (press.hold_vblanks <= 0 || *at != '\0') {
            return 0;
        }
    }
    if (*at != '\0') {
        return 0;
    }
    presses[press_count++] = press;
    return 1;
}

PortPadState port_input_state(long long vblank) {
    PortPadState state = port_input_host_state();

    for (int i = 0; i < press_count; i++) {
        if (vblank >= presses[i].from_vblank && vblank - presses[i].from_vblank < presses[i].hold_vblanks) {
            state.buttons |= presses[i].buttons;
        }
    }
    return state;
}

void port_pad_report(PortPadState state, PortPadMode mode, unsigned char report[PORT_PAD_REPORT_BYTES]) {
    /* the buttons whose pressure the report gives, in its order */
    static const uint16_t pressure_order[] = {
        PAD_RIGHT, PAD_LEFT, PAD_UP, PAD_DOWN, PAD_TRIANGLE, PAD_CIRCLE,
        PAD_CROSS, PAD_SQUARE, PAD_L1, PAD_R1, PAD_L2, PAD_R2,
    };
    uint16_t released = (uint16_t)~state.buttons;

    memset(report, 0, PORT_PAD_REPORT_BYTES);
    report[1] = mode == PORT_PAD_PRESSURE ? 0x79 : 0x73;
    report[2] = (unsigned char)released;
    report[3] = (unsigned char)(released >> 8);
    report[4] = state.rx;
    report[5] = state.ry;
    report[6] = state.lx;
    report[7] = state.ly;
    if (mode != PORT_PAD_PRESSURE) {
        return;
    }
    for (size_t i = 0; i < sizeof(pressure_order) / sizeof(pressure_order[0]); i++) {
        report[8 + i] = (state.buttons & pressure_order[i]) ? 0xFF : 0;
    }
}
