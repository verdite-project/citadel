/* The play actions as the game reads them (port/include/port/play_controls.h, play_input.h): captured with the pad
   each vblank, made the game's frame when it reads the pad. Game's thread (the vblank's handler and the game run on
   it in turn). */
#include <string.h>

#include "port/input.h"
#include "port/play_controls.h"
#include "port/play_input.h"

static float captured[PLAY_ACTION_COUNT];
static uint32_t captured_from_stick; /* a bit per play action whose amount a stick gave */
static uint32_t frame_from_stick;    /* the same, of the game's frame */
static PlayLatch latch;
static PlayFrame frame;

void port_play_capture(void) {
    captured_from_stick = port_play_host_amounts(captured);
}

/* whether a controller's slot of Lower weapon has a binding (Types 1 and 2 have none: Attack down held lowers) */
static int lower_weapon_on_controller(void) {
    const int *slots = port_controls()->bindings[ACTION_LOWER_WEAPON];

    for (int slot = BINDING_PAD_SLOT; slot < BINDING_SLOTS; slot++) {
        if (slots[slot] != BINDING_NONE) {
            return 1;
        }
    }
    return 0;
}

void port_play_latch(void) {
    frame = play_latch_frame(&latch, captured, lower_weapon_on_controller());
    frame_from_stick = captured_from_stick;
}

int port_play_in_menus(void) {
    return play_latch_in_menus(&latch);
}

void port_play_stop_auto_walk(void) {
    latch.auto_walk = 0;
}

float port_play_view_speed(int player_axis) {
    if (port_input_scripted() || player_axis < 0 || player_axis >= PLAY_AXIS_COUNT) {
        return 1.0f;
    }
    if (!(frame_from_stick & (UINT32_C(1) << (play_axis_action(player_axis) - PORT_ACTION_PLAY_FIRST)))) {
        return 1.0f;
    }
    return (float)port_controls()->stick_turn_speed / 100.0f;
}

int port_play_input(float axis[12], unsigned *pressed, unsigned *held, int asking) {
    if (!asking) {
        play_latch_moved(&latch);
    }
    if (asking || port_input_scripted()) {
        return 0;
    }
    memcpy(axis, frame.axis, sizeof(frame.axis));
    *pressed = frame.pressed;
    *held = frame.held;
    return 1;
}
