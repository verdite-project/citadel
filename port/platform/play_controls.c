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

/* Whether the player walks on by itself after this read */
static int auto_walk_after(PlayLatch *latch, const float amounts[PLAY_ACTION_COUNT]) {
    int held = amount(amounts, ACTION_AUTO_WALK) >= PLAY_HELD_AMOUNT;
    int pressed = held && !latch->auto_walk_held;

    latch->auto_walk_held = held;
    if (latch->reads_since_play < 2) {
        latch->reads_since_play++;
    }
    if (latch->reads_since_play > 1 || amount(amounts, ACTION_WALK_BACK) > 0.0f) {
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
