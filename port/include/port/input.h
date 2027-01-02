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
   r1 triangle circle cross square; and the sticks pushed all the way: lup ldown lleft lright (the left stick),
   rup rdown rleft rright (the right). Returns 1 when it was understood (at most 1024 presses). */
int port_input_script_add(const char *spec);
/* 1 when the run presses buttons by script (--press given) */
int port_input_scripted(void);

/* The pad as it is at a vblank: the script's presses and the host's devices together. */
PortPadState port_input_state(long long vblank);
/* What port_input_state gave last: the pad as the game last read it (the developer menu's Input tab). */
PortPadState port_input_last(void);

/* The host's devices' part (port/platform/window_sdl.c when there is a window; none otherwise): what they hold, less
   what the developer menu keeps from the game (port/include/port/dev_menu.h). */
PortPadState port_input_host_state(void);
/* What the keyboard and the gamepad hold now, the developer menu or not. */
PortPadState port_input_devices(void);

/* The modes the pad's report comes in: analog (sticks), or pressure once the game has entered it (libpad's
   scePadEnterPressMode), which the game walks and turns by. */
typedef enum {
    PORT_PAD_ANALOG,
    PORT_PAD_PRESSURE,
} PortPadMode;

#define PORT_PAD_REPORT_BYTES 32

/* The report scePadRead gives for a pad state, as a DualShock 2 sends it: status 0, the ID (0x73 analog, 0x79
   pressure), the buttons active low, the right stick, the left; in pressure mode then each button's pressure in the
   DualShock 2's order (right left up down triangle circle cross square l1 r1 l2 r2), 0xFF held and 0 not, as for a
   button with no pressure of its own (a key, a d-pad). The rest is 0. */
void port_pad_report(PortPadState state, PortPadMode mode, unsigned char report[PORT_PAD_REPORT_BYTES]);

/* The DualShock's two motors: the strong one turns at any speed, the weak one only runs or stops. */
typedef struct {
    uint8_t strong; /* 0 stopped to 255 */
    uint8_t weak;   /* 0 stopped, 255 running */
} PortPadMotors;

#define PORT_PAD_ACT_BYTES 6

/* The motors that libpad's bytes ask for. `align` is scePadSetActAlign's: what each byte of `act`
   (scePadSetActDirect's) is for, 0 the weak motor, 1 the strong one, anything else none. Any weak value but 0 is
   running (the game sends a level there too). */
PortPadMotors port_pad_motors(const unsigned char align[PORT_PAD_ACT_BYTES],
                              const unsigned char act[PORT_PAD_ACT_BYTES]);

/* Turns the host controller's motors so, at each of the game's frames: they stop by themselves soon after the last
   call, so a game that stands still does not leave them running. Stopped while the window is not the player's or a
   menu of the port has the input. Nothing without a window or a controller. */
void port_input_host_rumble(PortPadMotors motors);

#endif
