/* The controller the game reads through libpad (port/sdk/libpad.c), from the host's devices (SDL, when there
   is a window) and from --press, a script of presses for runs without one. Game's thread only. */
#ifndef PORT_INPUT_H
#define PORT_INPUT_H

#include <stdint.h>

/* The DualShock 2's buttons, as bits of its report's button word (set here when held; the report is active
   low) */
enum {
    PAD_SELECT = 1u << 0,
    PAD_L3 = 1u << 1,
    PAD_R3 = 1u << 2,
    PAD_START = 1u << 3,
    PAD_UP = 1u << 4,
    PAD_RIGHT = 1u << 5,
    PAD_DOWN = 1u << 6,
    PAD_LEFT = 1u << 7,
    PAD_L2 = 1u << 8,
    PAD_R2 = 1u << 9,
    PAD_L1 = 1u << 10,
    PAD_R1 = 1u << 11,
    PAD_TRIANGLE = 1u << 12,
    PAD_CIRCLE = 1u << 13,
    PAD_CROSS = 1u << 14,
    PAD_SQUARE = 1u << 15,
};

typedef struct {
    uint16_t buttons;            /* PAD_* held */
    uint8_t lx, ly, rx, ry;      /* sticks, 0x80 centred, 0 left/up */
} PortPadState;

/* One --press: "VBLANK:BUTTON[+BUTTON...][:HOLD]", the buttons held from that vblank for HOLD vblanks (6),
   e.g. "700:circle" or "1500:up+cross:30". Buttons by name: select l3 r3 start up right down left l2 r2 l1
   r1 triangle circle cross square. Returns 1 when it was understood (at most 1024 presses). */
int port_input_script_add(const char *spec);

/* The pad as it is at a vblank: the script's presses and the host's devices together. */
PortPadState port_input_state(long long vblank);

/* The host's devices' part (port/platform/window.c when there is a window; none otherwise). */
PortPadState port_input_host_state(void);

#endif
