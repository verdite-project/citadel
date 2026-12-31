/* The play actions' pure part (port/include/port/play_controls.h): the presets' names, the game's stick curve, the
   actions' amounts and what the player code reads from them. No state. */
#include <stdlib.h>
#include <string.h>

#include "port/input.h"
#include "port/play_controls.h"

static const struct {
    const char *id;
    const char *label;
} presets[PLAY_PRESET_COUNT] = {
    [PLAY_PRESET_TYPE_1] = {"type_1", "Type 1"},
    [PLAY_PRESET_TYPE_2] = {"type_2", "Type 2"},
    [PLAY_PRESET_TYPE_3] = {"type_3", "Type 3"},
    [PLAY_PRESET_TYPE_3_REVERSE] = {"type_3_reverse", "Type 3 Reverse"},
    [PLAY_PRESET_TYPE_4] = {"type_4", "Type 4"},
    [PLAY_PRESET_TYPE_4_REVERSE] = {"type_4_reverse", "Type 4 Reverse"},
};

const char *play_preset_id(int preset) {
    return preset >= 0 && preset < PLAY_PRESET_COUNT ? presets[preset].id : "";
}

const char *play_preset_label(int preset) {
    return preset >= 0 && preset < PLAY_PRESET_COUNT ? presets[preset].label : "";
}

int play_preset_from_id(const char *id) {
    for (int preset = 0; preset < PLAY_PRESET_COUNT; preset++) {
        if (strcmp(id, presets[preset].id) == 0) {
            return preset;
        }
    }
    return -1;
}

/* The game's Input_NormalizeAxis (game/input/input.c): within 30 of the middle nothing, then the rest over 97 */
float play_stick_amount(uint8_t byte, int toward_high) {
    int sample = (int)byte - 127;

    if (abs(sample) < 30) {
        return 0.0f;
    }
    sample += sample < 0 ? 30 : -30;
    if (toward_high ? sample <= 0 : sample >= 0) {
        return 0.0f;
    }
    return (float)abs(sample) / 97.0f; /* (98/97 at 0xFF, as the game's) */
}

uint32_t play_action_amounts(const PortControls *controls, PlayBindingAmount amount_of, const void *devices,
                         float out[PLAY_ACTION_COUNT]) {
    uint32_t from_stick = 0;

    for (int i = 0; i < PLAY_ACTION_COUNT; i++) {
        float most = 0.0f;
        int by_stick = 0;

        for (int slot = 0; slot < BINDING_SLOTS; slot++) {
            int binding = controls->bindings[PORT_ACTION_PLAY_FIRST + i][slot];
            float amount = binding != BINDING_NONE ? amount_of(binding, devices) : 0.0f;

            if (amount > most) {
                most = amount;
                by_stick = BINDING_KIND(binding) == BINDING_STICK;
            }
        }
        out[i] = most;
        from_stick |= by_stick ? UINT32_C(1) << i : 0u;
    }
    return from_stick;
}

static float amount(const float amounts[PLAY_ACTION_COUNT], int action) {
    return amounts[action - PORT_ACTION_PLAY_FIRST];
}

/* ---- The pad ---------------------------------------------------------------------------------------------------- */
typedef struct {
    int action;
    uint16_t bit;
} ActionBit;

/* the menus' actions; START and SELECT, which the title and the pause screen read; the play actions Type 4 has on a
   button; the d-pad; and what else Type 4 has on a button, by the keyboard and the mouse (a controller's shoulders,
   triggers and stick presses are the pad's own) */
static const ActionBit menu_bits[] = {{ACTION_INTERACT, PAD_CIRCLE},
                                      {ACTION_STATUS_MENU, PAD_CROSS},
                                      {ACTION_ITEM_GUIDE, PAD_TRIANGLE},
                                      {ACTION_ITEM_DATA, PAD_SQUARE}};
static const ActionBit start_bits[] = {{ACTION_USE_ITEM, PAD_START}, {ACTION_PAUSE_MENU, PAD_SELECT}};
static const ActionBit play_bits[] = {{ACTION_INTERACT, PAD_CIRCLE},
                                      {ACTION_STATUS_MENU, PAD_CROSS},
                                      {ACTION_SWITCH_HANDS, PAD_TRIANGLE},
                                      {ACTION_MAGIC, PAD_SQUARE}};
static const ActionBit move_bits[] = {{ACTION_WALK_FORWARD, PAD_UP},   {ACTION_WALK_BACK, PAD_DOWN},
                                      {ACTION_STRAFE_LEFT, PAD_LEFT},  {ACTION_TURN_LEFT, PAD_LEFT},
                                      {ACTION_STRAFE_RIGHT, PAD_RIGHT}, {ACTION_TURN_RIGHT, PAD_RIGHT}};
static const ActionBit attack_bits[] = {{ACTION_ATTACK_RIGHT, PAD_L1},
                                        {ACTION_ATTACK_LEFT, PAD_R1},
                                        {ACTION_ATTACK_UP, PAD_L2},
                                        {ACTION_ATTACK_DOWN, PAD_R2},
                                        {ACTION_LEVEL_VIEW, PAD_R3}};

/* the bits of those of the actions that have the binding in a slot */
static uint16_t bits_of(const PortControls *controls, const ActionBit *bits, size_t count, int binding) {
    uint16_t found = 0;

    for (size_t i = 0; i < count; i++) {
        for (int slot = 0; slot < BINDING_SLOTS; slot++) {
            if (controls->bindings[bits[i].action][slot] == binding) {
                found |= bits[i].bit;
            }
        }
    }
    return found;
}
#define BITS_OF(bits) bits_of(controls, (bits), sizeof(bits) / sizeof((bits)[0]), binding)

/* what one input held gives */
static uint16_t input_bits(const PortControls *controls, const PlayFixedInput *fixed, size_t fixed_count, int in_menus,
                           int binding) {
    int key = BINDING_KIND(binding) == BINDING_KEY || BINDING_KIND(binding) == BINDING_MOUSE;
    const PlayFixedInput *own = NULL;
    uint16_t found = in_menus ? BITS_OF(menu_bits) : BITS_OF(play_bits);

    for (size_t i = 0; i < fixed_count; i++) {
        if (fixed[i].binding == binding) {
            own = &fixed[i];
        }
    }
    if (in_menus && own != NULL && (own->always || found == 0)) {
        return own->in_menus;
    }
    found |= BITS_OF(start_bits);
    if (found == 0 && own != NULL) {
        found = own->in_play;
    }
    if (found != 0 || !key) {
        return found;
    }
    return (uint16_t)(BITS_OF(move_bits) | (in_menus ? 0 : BITS_OF(attack_bits)));
}

uint16_t play_pad_buttons(const PortControls *controls, const PlayFixedInput *fixed, size_t fixed_count, int in_menus,
                          PlayBindingAmount amount_of, const void *devices) {
    uint16_t buttons = 0;

    for (int action = 0; action < ACTION_COUNT; action++) {
        if (action >= PORT_ACTION_HOST_FIRST && action < PORT_ACTION_PLAY_FIRST) {
            continue; /* (the port's own: none of the game's) */
        }
        for (int slot = 0; slot < BINDING_SLOTS; slot++) {
            int binding = controls->bindings[action][slot];

            if (binding != BINDING_NONE && amount_of(binding, devices) >= PLAY_HELD_AMOUNT) {
                buttons |= input_bits(controls, fixed, fixed_count, in_menus, binding);
            }
        }
    }
    for (size_t i = 0; i < fixed_count; i++) {
        if (amount_of(fixed[i].binding, devices) >= PLAY_HELD_AMOUNT) {
            buttons |= input_bits(controls, fixed, fixed_count, in_menus, fixed[i].binding);
        }
    }
    return buttons;
}

uint16_t play_pad_latch(PlayPadLatch *latch, int in_menus, uint16_t play_buttons, uint16_t menu_buttons) {
    uint16_t now = in_menus ? menu_buttons : play_buttons;
    uint16_t before = in_menus ? play_buttons : menu_buttons;

    if (in_menus != latch->in_menus) {
        latch->in_menus = in_menus;
        latch->waiting = (uint16_t)(now & ~before);
    }
    latch->waiting &= now;
    return (uint16_t)(now & ~latch->waiting);
}

/* the devices, less the inputs spent in the menus */
typedef struct {
    PlayBindingAmount amount_of;
    const void *devices;
    const PlayFixedInput *fixed;
    size_t fixed_count;
    uint32_t spent;
} UnspentDevices;

static float unspent_amount(int binding, const void *devices) {
    const UnspentDevices *d = devices;

    for (size_t i = 0; i < d->fixed_count; i++) {
        if (d->fixed[i].binding == binding && (d->spent & (UINT32_C(1) << i))) {
            return 0.0f;
        }
    }
    return d->amount_of(binding, d->devices);
}

uint32_t play_action_amounts_after_menus(const PortControls *controls, const PlayFixedInput *fixed, size_t fixed_count,
                                         PlayPadLatch *latch, int in_menus, PlayBindingAmount amount_of,
                                         const void *devices, float out[PLAY_ACTION_COUNT]) {
    uint32_t held = 0;

    for (size_t i = 0; i < fixed_count; i++) {
        if (fixed[i].always && (fixed[i].in_menus & (PAD_CIRCLE | PAD_CROSS)) &&
            amount_of(fixed[i].binding, devices) >= PLAY_HELD_AMOUNT) {
            held |= UINT32_C(1) << i;
        }
    }
    latch->spent = in_menus ? held : latch->spent & held;

    UnspentDevices unspent = {amount_of, devices, fixed, fixed_count, latch->spent};
    return play_action_amounts(controls, unspent_amount, &unspent, out);
}

/* ---- The player code's input ------------------------------------------------------------------------------------- */
/* The player code's amounts, in PlayerAxis's order (game/player.h) */
#define PLAY_AXIS_FORWARD 2
static const int axis_actions[PLAY_AXIS_COUNT] = {
    ACTION_TURN_RIGHT,   ACTION_TURN_LEFT,   ACTION_WALK_FORWARD, ACTION_WALK_BACK,
    ACTION_STRAFE_LEFT,  ACTION_STRAFE_RIGHT, ACTION_LOOK_UP,     ACTION_LOOK_DOWN,
    ACTION_ATTACK_RIGHT, ACTION_ATTACK_LEFT, ACTION_ATTACK_UP,   ACTION_ATTACK_DOWN,
};

int play_axis_action(int player_axis) {
    return axis_actions[player_axis];
}

/* The button actions as the pad's bits the player code checks under Type 4 */
static const struct {
    int action;
    uint16_t bit;
} button_actions[] = {
    {ACTION_INTERACT, PAD_CIRCLE},  {ACTION_STATUS_MENU, PAD_CROSS},  {ACTION_SWITCH_HANDS, PAD_TRIANGLE},
    {ACTION_MAGIC, PAD_SQUARE},     {ACTION_USE_ITEM, PAD_START},     {ACTION_PAUSE_MENU, PAD_SELECT},
    {ACTION_FIRE, PAD_R1},          {ACTION_LOWER_WEAPON, PAD_L1},    {ACTION_LEVEL_VIEW, PAD_R3},
};

void play_game_input(const float amounts[PLAY_ACTION_COUNT], float axis[PLAY_AXIS_COUNT], uint16_t *held) {
    *held = 0;
    for (int i = 0; i < PLAY_AXIS_COUNT; i++) {
        axis[i] = amount(amounts, axis_actions[i]);
    }
    for (size_t i = 0; i < sizeof(button_actions) / sizeof(button_actions[0]); i++) {
        if (amount(amounts, button_actions[i].action) >= PLAY_HELD_AMOUNT) {
            *held |= button_actions[i].bit;
        }
    }
}

/* The game's Type 1 and 2 lowering: Attack down past half held this many frames */
#define LOWER_HOLD_FRAMES 10
#define LOWER_HOLD_AMOUNT 0.5f

void play_latch_moved(PlayLatch *latch) {
    latch->reads_since_play = 0;
}

int play_latch_in_menus(const PlayLatch *latch) {
    return latch->reads_since_play > 1;
}

/* Whether the player walks on by itself after this read */
static int auto_walk_after(PlayLatch *latch, const float amounts[PLAY_ACTION_COUNT]) {
    int held = amount(amounts, ACTION_AUTO_WALK) >= PLAY_HELD_AMOUNT;
    int pressed = held && !latch->auto_walk_held;

    latch->auto_walk_held = held;
    if (latch->reads_since_play < 2) {
        latch->reads_since_play++;
    }
    if (play_latch_in_menus(latch) || amount(amounts, ACTION_WALK_BACK) > 0.0f) {
        return 0;
    }
    return latch->auto_walk != pressed;
}

PlayFrame play_latch_frame(PlayLatch *latch, const float amounts[PLAY_ACTION_COUNT], int lower_on_controller) {
    PlayFrame frame;
    uint16_t pressed_by_rule = 0;

    play_game_input(amounts, frame.axis, &frame.held);
    latch->auto_walk = auto_walk_after(latch, amounts);
    if (latch->auto_walk) {
        frame.axis[PLAY_AXIS_FORWARD] = 1.0f;
    }
    if (amount(amounts, ACTION_LOOK_UP) > 0.0f && amount(amounts, ACTION_LOOK_DOWN) > 0.0f) {
        frame.held |= PAD_R3;
    }
    if (!lower_on_controller && amount(amounts, ACTION_ATTACK_DOWN) > LOWER_HOLD_AMOUNT) {
        latch->attack_down_frames++;
        if (latch->attack_down_frames >= LOWER_HOLD_FRAMES) {
            pressed_by_rule = PAD_L1;
            latch->attack_down_frames = 0;
        }
    } else {
        latch->attack_down_frames = 0;
    }
    frame.pressed = (uint16_t)((frame.held & ~latch->held) | pressed_by_rule);
    latch->held = frame.held;
    return frame;
}
