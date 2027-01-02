/* The controller (port/include/port/input.h): --press's script and the host's devices. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "port/input.h"

#define MAX_PRESSES 1024
#define DEFAULT_HOLD_VBLANKS 6

enum { STICK_LX, STICK_LY, STICK_RX, STICK_RY, STICK_AXES };

typedef struct {
    long long from_vblank;
    long long hold_vblanks;
    uint16_t buttons;
    uint8_t pushed[STICK_AXES]; /* PUSH_*: where each stick axis is pushed */
} Press;

enum { PUSH_NONE, PUSH_LOW, PUSH_HIGH }; /* not pushed; to 0 (left, up); to 0xFF (right, down) */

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

static const struct {
    const char *name;
    uint8_t axis, push;
} stick_names[] = {
    {"lup", STICK_LY, PUSH_LOW},   {"ldown", STICK_LY, PUSH_HIGH}, {"lleft", STICK_LX, PUSH_LOW},
    {"lright", STICK_LX, PUSH_HIGH}, {"rup", STICK_RY, PUSH_LOW},  {"rdown", STICK_RY, PUSH_HIGH},
    {"rleft", STICK_RX, PUSH_LOW}, {"rright", STICK_RX, PUSH_HIGH},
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

/* pushes the stick named by text[0..length) in press; 0 if there is no such stick */
static int push_stick(Press *press, const char *text, size_t length) {
    for (size_t i = 0; i < sizeof(stick_names) / sizeof(stick_names[0]); i++) {
        if (strlen(stick_names[i].name) == length && strncmp(stick_names[i].name, text, length) == 0) {
            press->pushed[stick_names[i].axis] = stick_names[i].push;
            return 1;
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

int port_input_scripted(void) {
    return press_count > 0;
}

int port_input_script_add(const char *spec) {
    Press press = {0, DEFAULT_HOLD_VBLANKS, 0, {PUSH_NONE, PUSH_NONE, PUSH_NONE, PUSH_NONE}};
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

        if (bit == 0 && !push_stick(&press, at, length)) {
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

static PortPadState last_state = {0, 0x80, 0x80, 0x80, 0x80};

PortPadState port_input_last(void) {
    return last_state;
}

PortPadState port_input_state(long long vblank) {
    PortPadState state = port_input_host_state();

    for (int i = 0; i < press_count; i++) {
        if (vblank >= presses[i].from_vblank && vblank - presses[i].from_vblank < presses[i].hold_vblanks) {
            uint8_t *axes[STICK_AXES] = {&state.lx, &state.ly, &state.rx, &state.ry};

            state.buttons |= presses[i].buttons;
            for (int a = 0; a < STICK_AXES; a++) {
                if (presses[i].pushed[a] != PUSH_NONE) {
                    *axes[a] = presses[i].pushed[a] == PUSH_LOW ? 0x00 : 0xFF;
                }
            }
        }
    }
    last_state = state;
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

PortPadMotors port_pad_motors(const unsigned char align[PORT_PAD_ACT_BYTES],
                              const unsigned char act[PORT_PAD_ACT_BYTES]) {
    PortPadMotors motors = {0, 0};

    for (int i = 0; i < PORT_PAD_ACT_BYTES; i++) {
        if (align[i] == 0 && act[i] != 0) {
            motors.weak = 0xFF;
        } else if (align[i] == 1) {
            motors.strong = act[i];
        }
    }
    return motors;
}
