/* The PC's controls on SDL3 (port/include/port/controls.h): the table, its names, the play actions' presets
   (port/include/port/play_controls.h), and the devices read through it, as Holyland's port/sdk/controls.c. The table
   is set on the main thread before the window opens, then changed only by the player menu on the game's thread. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/controls.h"
#include "port/key_hints.h"
#include "port/key_script.h"
#include "port/menu_mouse.h"
#include "port/mouse_look.h"
#include "port/play_controls.h"

#define KEY(name) (BINDING_KEY | SDL_SCANCODE_##name)
#define MOUSE(button) (BINDING_MOUSE | (button))
#define PAD(name) (BINDING_PAD | SDL_GAMEPAD_BUTTON_##name)
#define TRIGGER(name) (BINDING_TRIGGER | SDL_GAMEPAD_AXIS_##name##_TRIGGER)
#define STICK(half) (BINDING_STICK | STICK_HALF_##half)

enum { STICK_LX, STICK_LY, STICK_RX, STICK_RY };

/* Each action: its names and its defaults */
static const struct {
    const char *id;
    const char *label;
    int defaults[BINDING_SLOTS];
} actions[ACTION_COUNT] = {
    [ACTION_ITEM_GUIDE] = {"item_guide", "Item guide", {KEY(Q), 0, PAD(NORTH)}},
    [ACTION_ITEM_DATA] = {"item_data", "Item data", {KEY(F), 0, PAD(WEST)}},
    [ACTION_STATE_SAVE] = {"state_save", "Save state", {KEY(F5)}},
    [ACTION_STATE_LOAD] = {"state_load", "Load state", {KEY(F7)}},
    [ACTION_GAME_SAVE] = {"game_save", "Quick save", {KEY(F2)}},
    [ACTION_GAME_LOAD] = {"game_load", "Quick load", {KEY(F4)}},
    [ACTION_FLASH_RECORD] = {"flash_record", "Flash recorder", {KEY(F8)}},
    [ACTION_FULLSCREEN] = {"fullscreen", "Fullscreen", {KEY(F11)}},
    [ACTION_STATS_PANEL] = {"stats_panel", "Stats panel", {KEY(F6)}},
    [ACTION_AUTOMAP] = {"automap", "Map", {KEY(M)}},
    /* the play actions: their defaults are a preset's (port_controls_apply_preset) */
    [ACTION_WALK_FORWARD] = {"walk_forward", "Walk forward", {0}},
    [ACTION_WALK_BACK] = {"walk_back", "Walk back", {0}},
    [ACTION_AUTO_WALK] = {"auto_walk", "Walk forward (toggle)", {0}},
    [ACTION_TURN_LEFT] = {"turn_left", "Turn left", {0}},
    [ACTION_TURN_RIGHT] = {"turn_right", "Turn right", {0}},
    [ACTION_STRAFE_LEFT] = {"strafe_left", "Step left", {0}},
    [ACTION_STRAFE_RIGHT] = {"strafe_right", "Step right", {0}},
    [ACTION_LOOK_UP] = {"look_up", "Look up", {0}},
    [ACTION_LOOK_DOWN] = {"look_down", "Look down", {0}},
    [ACTION_LEVEL_VIEW] = {"level_view", "Level view", {0}},
    [ACTION_ATTACK_UP] = {"attack_up", "Attack up", {0}},
    [ACTION_ATTACK_DOWN] = {"attack_down", "Attack down", {0}},
    [ACTION_ATTACK_LEFT] = {"attack_left", "Attack left", {0}},
    [ACTION_ATTACK_RIGHT] = {"attack_right", "Attack right", {0}},
    [ACTION_FIRE] = {"fire", "Fire gun or bow", {0}},
    [ACTION_LOWER_WEAPON] = {"lower_weapon", "Lower gun or bow", {0}},
    [ACTION_MAGIC] = {"magic", "Magic", {0}},
    [ACTION_SWITCH_HANDS] = {"switch_hands", "Switch hands", {0}},
    [ACTION_INTERACT] = {"interact", "Interact / Confirm", {0}},
    [ACTION_STATUS_MENU] = {"status_menu", "Status menu / Back", {0}},
    [ACTION_USE_ITEM] = {"use_item", "Use shortcut item", {0}},
    [ACTION_PAUSE_MENU] = {"pause_menu", "Pause menu", {0}},
};

/* ---- The play actions' presets ---------------------------------------------------------------------------------
   Each of the game's Control Types as the play actions' slots: its controller slots do what that type's pad did
   (the game's Player_MapControls and its gun, bow and melee code); the keys and the mouse are the same in all six,
   but for A and D, which turn where the d-pad turned (Types 1 and 3) and step aside where it stepped (2 and 4); E
   interacts, as in the other Verdite ports. An action a preset does not name has no binding. */
typedef struct {
    int action;
    int slots[BINDING_SLOTS];
} PresetSlots;

/* every preset's, before its own */
static const PresetSlots preset_common[] = {
    {ACTION_WALK_FORWARD, {KEY(W), 0, PAD(DPAD_UP), STICK(LEFT_UP)}},
    {ACTION_WALK_BACK, {KEY(S), 0, PAD(DPAD_DOWN), STICK(LEFT_DOWN)}},
    {ACTION_INTERACT, {KEY(E), 0, PAD(EAST)}},
    {ACTION_STATUS_MENU, {KEY(TAB), 0, PAD(SOUTH)}},
    {ACTION_SWITCH_HANDS, {KEY(Q), 0, PAD(NORTH)}},
    {ACTION_MAGIC, {KEY(F), 0, PAD(WEST)}},
    {ACTION_USE_ITEM, {KEY(RETURN), 0, PAD(START)}},
    {ACTION_PAUSE_MENU, {KEY(ESCAPE), 0, PAD(BACK)}},
};

/* Types 1 and 2: look on L2 and R2 (both: the view level), attack on the right stick, fire on R3; no lower button
   on the controller (Attack down held lowers the gun) */
#define TYPE_1_2_SLOTS                                                                                                 \
    {ACTION_LOOK_UP, {0, 0, TRIGGER(LEFT)}}, {ACTION_LOOK_DOWN, {0, 0, TRIGGER(RIGHT)}},                               \
        {ACTION_ATTACK_UP, {MOUSE(MOUSE_WHEEL_UP), 0, STICK(RIGHT_UP)}},                                               \
        {ACTION_ATTACK_DOWN, {MOUSE(MOUSE_WHEEL_DOWN), 0, STICK(RIGHT_DOWN)}},                                         \
        {ACTION_ATTACK_LEFT, {MOUSE(3), 0, STICK(RIGHT_LEFT)}}, {ACTION_ATTACK_RIGHT, {MOUSE(1), 0, STICK(RIGHT_RIGHT)}}, \
        {ACTION_FIRE, {MOUSE(1), 0, PAD(RIGHT_STICK)}}, {ACTION_LOWER_WEAPON, {MOUSE(3)}}

/* Types 3 and 4: attack right, left, up, down on L1, R1, L2, R2; fire R1, lower L1, level the view R3 */
#define TYPE_3_4_SLOTS                                                                                                 \
    {ACTION_ATTACK_UP, {MOUSE(MOUSE_WHEEL_UP), 0, TRIGGER(LEFT)}},                                                     \
        {ACTION_ATTACK_DOWN, {MOUSE(MOUSE_WHEEL_DOWN), 0, TRIGGER(RIGHT)}},                                            \
        {ACTION_ATTACK_LEFT, {MOUSE(3), 0, PAD(RIGHT_SHOULDER)}}, {ACTION_ATTACK_RIGHT, {MOUSE(1), 0, PAD(LEFT_SHOULDER)}}, \
        {ACTION_FIRE, {MOUSE(1), 0, PAD(RIGHT_SHOULDER)}}, {ACTION_LOWER_WEAPON, {MOUSE(3), 0, PAD(LEFT_SHOULDER)}},   \
        {ACTION_LEVEL_VIEW, {0, 0, PAD(RIGHT_STICK)}}

/* turning on A, D, the d-pad and the left stick (Types 1 and 3) */
#define TURN_ON_LEFT_SLOTS                                                                                             \
    {ACTION_TURN_LEFT, {KEY(A), 0, PAD(DPAD_LEFT), STICK(LEFT_LEFT)}},                                                 \
        {ACTION_TURN_RIGHT, {KEY(D), 0, PAD(DPAD_RIGHT), STICK(LEFT_RIGHT)}}
/* stepping aside there (Types 2 and 4) */
#define STEP_ON_LEFT_SLOTS                                                                                             \
    {ACTION_STRAFE_LEFT, {KEY(A), 0, PAD(DPAD_LEFT), STICK(LEFT_LEFT)}},                                               \
        {ACTION_STRAFE_RIGHT, {KEY(D), 0, PAD(DPAD_RIGHT), STICK(LEFT_RIGHT)}}

static const PresetSlots type_1[] = {
    TURN_ON_LEFT_SLOTS,
    {ACTION_STRAFE_LEFT, {0, 0, PAD(LEFT_SHOULDER)}},
    {ACTION_STRAFE_RIGHT, {0, 0, PAD(RIGHT_SHOULDER)}},
    TYPE_1_2_SLOTS,
};
static const PresetSlots type_2[] = {
    STEP_ON_LEFT_SLOTS,
    {ACTION_TURN_LEFT, {0, 0, PAD(LEFT_SHOULDER)}},
    {ACTION_TURN_RIGHT, {0, 0, PAD(RIGHT_SHOULDER)}},
    TYPE_1_2_SLOTS,
};
static const PresetSlots type_3[] = {
    TURN_ON_LEFT_SLOTS,
    {ACTION_STRAFE_LEFT, {0, 0, STICK(RIGHT_LEFT)}},
    {ACTION_STRAFE_RIGHT, {0, 0, STICK(RIGHT_RIGHT)}},
    {ACTION_LOOK_UP, {0, 0, STICK(RIGHT_UP)}},
    {ACTION_LOOK_DOWN, {0, 0, STICK(RIGHT_DOWN)}},
    TYPE_3_4_SLOTS,
};
static const PresetSlots type_3_reverse[] = {
    TURN_ON_LEFT_SLOTS,
    {ACTION_STRAFE_LEFT, {0, 0, STICK(RIGHT_LEFT)}},
    {ACTION_STRAFE_RIGHT, {0, 0, STICK(RIGHT_RIGHT)}},
    {ACTION_LOOK_UP, {0, 0, STICK(RIGHT_DOWN)}},
    {ACTION_LOOK_DOWN, {0, 0, STICK(RIGHT_UP)}},
    TYPE_3_4_SLOTS,
};
static const PresetSlots type_4[] = {
    STEP_ON_LEFT_SLOTS,
    {ACTION_TURN_LEFT, {0, 0, STICK(RIGHT_LEFT)}},
    {ACTION_TURN_RIGHT, {0, 0, STICK(RIGHT_RIGHT)}},
    {ACTION_LOOK_UP, {0, 0, STICK(RIGHT_UP)}},
    {ACTION_LOOK_DOWN, {0, 0, STICK(RIGHT_DOWN)}},
    TYPE_3_4_SLOTS,
};
static const PresetSlots type_4_reverse[] = {
    STEP_ON_LEFT_SLOTS,
    {ACTION_TURN_LEFT, {0, 0, STICK(RIGHT_LEFT)}},
    {ACTION_TURN_RIGHT, {0, 0, STICK(RIGHT_RIGHT)}},
    {ACTION_LOOK_UP, {0, 0, STICK(RIGHT_DOWN)}},
    {ACTION_LOOK_DOWN, {0, 0, STICK(RIGHT_UP)}},
    TYPE_3_4_SLOTS,
};

#define PRESET(slots) {(slots), sizeof(slots) / sizeof((slots)[0])}
static const struct {
    const PresetSlots *slots;
    size_t count;
} preset_slots[PLAY_PRESET_COUNT] = {
    [PLAY_PRESET_TYPE_1] = PRESET(type_1),
    [PLAY_PRESET_TYPE_2] = PRESET(type_2),
    [PLAY_PRESET_TYPE_3] = PRESET(type_3),
    [PLAY_PRESET_TYPE_3_REVERSE] = PRESET(type_3_reverse),
    [PLAY_PRESET_TYPE_4] = PRESET(type_4),
    [PLAY_PRESET_TYPE_4_REVERSE] = PRESET(type_4_reverse),
};

static void write_slots(PortControls *controls, const PresetSlots *slots, size_t count) {
    for (size_t i = 0; i < count; i++) {
        memcpy(controls->bindings[slots[i].action], slots[i].slots, sizeof(slots[i].slots));
    }
}

/* The bottom and right face buttons traded in the controller's slots of Interact and Status menu */
static void swap_face_buttons(PortControls *controls) {
    static const int swapped[] = {ACTION_INTERACT, ACTION_STATUS_MENU};

    for (size_t i = 0; i < sizeof(swapped) / sizeof(swapped[0]); i++) {
        int *slots = controls->bindings[swapped[i]];

        for (int slot = BINDING_PAD_SLOT; slot < BINDING_SLOTS; slot++) {
            if (slots[slot] == PAD(SOUTH)) {
                slots[slot] = PAD(EAST);
            } else if (slots[slot] == PAD(EAST)) {
                slots[slot] = PAD(SOUTH);
            }
        }
    }
}


void port_controls_set_confirm(PortControls *controls, int confirm_button) {
    if (confirm_button < 0 || confirm_button >= PORT_CONFIRM_COUNT || confirm_button == controls->confirm_button) {
        return;
    }
    swap_face_buttons(controls);
    controls->confirm_button = confirm_button;
}

void port_controls_apply_preset(PortControls *controls, int preset) {
    if (preset < 0 || preset >= PLAY_PRESET_COUNT) {
        return;
    }
    memset(controls->bindings[PORT_ACTION_PLAY_FIRST], 0,
           sizeof(controls->bindings[0]) * (size_t)PLAY_ACTION_COUNT);
    write_slots(controls, preset_common, sizeof(preset_common) / sizeof(preset_common[0]));
    write_slots(controls, preset_slots[preset].slots, preset_slots[preset].count);
    if (controls->confirm_button == PORT_CONFIRM_CROSS) { /* (the tables have the game's own way) */
        swap_face_buttons(controls);
    }
    controls->play_preset = preset;
}

int port_controls_preset_of(const PortControls *controls) {
    for (int preset = 0; preset < PLAY_PRESET_COUNT; preset++) {
        PortControls with = *controls;

        port_controls_apply_preset(&with, preset);
        if (memcmp(with.bindings, controls->bindings, sizeof(with.bindings)) == 0) {
            return preset;
        }
    }
    return -1;
}

/* ---- The table -------------------------------------------------------------------------------- */
PortControls port_controls_defaults(void) {
    PortControls controls;

    for (int action = 0; action < ACTION_COUNT; action++) {
        memcpy(controls.bindings[action], actions[action].defaults, sizeof(controls.bindings[action]));
    }
    controls.trigger_press = PORT_TRIGGER_PRESS_DEFAULT;
    controls.stick_turn_speed = PORT_STICK_TURN_SPEED_DEFAULT;
    controls.invert_stick_x = 0;
    controls.invert_stick_y = 0;
    controls.mouse_look = 1;
    controls.mouse_sensitivity = 1.0;
    controls.invert_y = 0;
    controls.mouse_lead = 0;
    controls.menu_mouse = 1;
    controls.stat_tips = 1;
    controls.confirm_button = PORT_CONFIRM_CIRCLE;
    port_controls_apply_preset(&controls, PLAY_PRESET_DEFAULT);
    return controls;
}

PortControls port_controls_unchanged(const PortControls *controls) {
    PortControls defaults = port_controls_defaults();

    port_controls_apply_preset(&defaults, controls->play_preset);
    port_controls_set_confirm(&defaults, controls->confirm_button);
    return defaults;
}

static int table_set;
static PortControls table;

void port_controls_set(const PortControls *controls) {
    table = *controls;
    if (table.trigger_press < PORT_TRIGGER_PRESS_MIN || table.trigger_press > PORT_TRIGGER_PRESS_MAX) {
        table.trigger_press = PORT_TRIGGER_PRESS_DEFAULT;
    }
    if (table.stick_turn_speed < PORT_STICK_TURN_SPEED_MIN || table.stick_turn_speed > PORT_STICK_TURN_SPEED_MAX) {
        table.stick_turn_speed = PORT_STICK_TURN_SPEED_DEFAULT;
    }
    table.invert_stick_x = table.invert_stick_x != 0;
    table.invert_stick_y = table.invert_stick_y != 0;
    table.mouse_look = table.mouse_look != 0;
    table.invert_y = table.invert_y != 0;
    table.mouse_lead = table.mouse_lead != 0;
    table.menu_mouse = table.menu_mouse != 0;
    table.stat_tips = table.stat_tips != 0;
    if (table.confirm_button < 0 || table.confirm_button >= PORT_CONFIRM_COUNT) {
        table.confirm_button = PORT_CONFIRM_CIRCLE;
    }
    if (table.play_preset < 0 || table.play_preset >= PLAY_PRESET_COUNT) {
        table.play_preset = PLAY_PRESET_DEFAULT;
    }
    if (!(table.mouse_sensitivity >= PORT_MOUSE_SENSITIVITY_MIN &&
          table.mouse_sensitivity <= PORT_MOUSE_SENSITIVITY_MAX)) {
        table.mouse_sensitivity = 1.0;
    }
    table_set = 1;
}

const PortControls *port_controls(void) {
    if (!table_set) {
        PortControls defaults = port_controls_defaults();

        port_controls_set(&defaults);
    }
    return &table;
}

const char *port_controls_action_id(int action) {
    return action >= 0 && action < ACTION_COUNT ? actions[action].id : "";
}

const char *port_controls_action_label(int action) {
    return action >= 0 && action < ACTION_COUNT ? actions[action].label : "";
}

int port_controls_action_from_id(const char *id) {
    for (int action = 0; action < ACTION_COUNT; action++) {
        if (strcmp(id, actions[action].id) == 0) {
            return action;
        }
    }
    return -1;
}

/* ---- Names ------------------------------------------------------------------------------------ */
static const char *const mouse_ids[MOUSE_INPUT_LAST + 1] = {"",   "left", "middle",  "right",
                                                            "x1", "x2",   "wheelup", "wheeldown"};
static const char *const mouse_labels[MOUSE_INPUT_LAST + 1] = {
    "", "Mouse left", "Mouse middle", "Mouse right", "Mouse 4", "Mouse 5", "Mouse wheel up", "Mouse wheel down"};
static const char *const stick_ids[STICK_HALF_COUNT] = {"left_up",  "left_down",  "left_left",  "left_right",
                                                        "right_up", "right_down", "right_left", "right_right"};
static const char *const stick_labels[STICK_HALF_COUNT] = { /* (short enough for a slot) */
    "L stick up", "L stick down", "L stick left", "L stick right",
    "R stick up", "R stick down", "R stick left", "R stick right"};

/* the controller's own name, as SDL lays the buttons out (Xbox's) */
static const char *pad_label(int button) {
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return "Pad A";
    case SDL_GAMEPAD_BUTTON_EAST: return "Pad B";
    case SDL_GAMEPAD_BUTTON_WEST: return "Pad X";
    case SDL_GAMEPAD_BUTTON_NORTH: return "Pad Y";
    case SDL_GAMEPAD_BUTTON_BACK: return "Pad Back";
    case SDL_GAMEPAD_BUTTON_GUIDE: return "Pad Guide";
    case SDL_GAMEPAD_BUTTON_START: return "Pad Start";
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return "Pad left stick";
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return "Pad right stick";
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return "Pad LB";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return "Pad RB";
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return "Pad up";
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return "Pad down";
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return "Pad left";
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return "Pad right";
    case SDL_GAMEPAD_BUTTON_MISC1: return "Pad mute / share";
    case SDL_GAMEPAD_BUTTON_TOUCHPAD: return "Pad touchpad";
    case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1: return "Pad right paddle 1";
    case SDL_GAMEPAD_BUTTON_LEFT_PADDLE1: return "Pad left paddle 1";
    case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2: return "Pad right paddle 2";
    case SDL_GAMEPAD_BUTTON_LEFT_PADDLE2: return "Pad left paddle 2";
    default: return NULL;
    }
}

void port_controls_binding_label(int binding, char *out, size_t size) {
    int code = BINDING_CODE(binding);
    const char *name;

    switch (BINDING_KIND(binding)) {
    case BINDING_KEY:
        name = SDL_GetScancodeName((SDL_Scancode)code);
        snprintf(out, size, "%s", name != NULL && *name != 0 ? name : "?");
        return;
    case BINDING_MOUSE:
        snprintf(out, size, "%s", code >= 1 && code <= MOUSE_INPUT_LAST ? mouse_labels[code] : "Mouse ?");
        return;
    case BINDING_PAD:
        name = pad_label(code);
        if (name != NULL) {
            snprintf(out, size, "%s", name);
            return;
        }
        name = SDL_GetGamepadStringForButton((SDL_GamepadButton)code);
        snprintf(out, size, "Pad %s", name != NULL ? name : "?");
        return;
    case BINDING_TRIGGER:
        snprintf(out, size, "%s", code == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? "Pad LT" : "Pad RT");
        return;
    case BINDING_JOY:
        snprintf(out, size, "Pad button %d", code);
        return;
    case BINDING_STICK:
        snprintf(out, size, "%s", code < STICK_HALF_COUNT ? stick_labels[code] : "Stick ?");
        return;
    default:
        snprintf(out, size, "-");
        return;
    }
}

void port_controls_binding_text(int binding, char *out, size_t size) {
    int code = BINDING_CODE(binding);
    const char *name;

    switch (BINDING_KIND(binding)) {
    case BINDING_KEY:
        name = SDL_GetScancodeName((SDL_Scancode)code);
        snprintf(out, size, "key:%s", name != NULL ? name : "");
        return;
    case BINDING_MOUSE:
        snprintf(out, size, "mouse:%s", code >= 1 && code <= MOUSE_INPUT_LAST ? mouse_ids[code] : "");
        return;
    case BINDING_PAD:
        name = SDL_GetGamepadStringForButton((SDL_GamepadButton)code);
        snprintf(out, size, "pad:%s", name != NULL ? name : "");
        return;
    case BINDING_TRIGGER:
        name = SDL_GetGamepadStringForAxis((SDL_GamepadAxis)code);
        snprintf(out, size, "trigger:%s", name != NULL ? name : "");
        return;
    case BINDING_JOY:
        snprintf(out, size, "joy:%d", code);
        return;
    case BINDING_STICK:
        snprintf(out, size, "stick:%s", code < STICK_HALF_COUNT ? stick_ids[code] : "");
        return;
    default:
        snprintf(out, size, "none");
        return;
    }
}

/* "0" to "255" whole, else -1 */
static int small_number(const char *text) {
    int value = 0;

    if (*text == 0) {
        return -1;
    }
    for (; *text != 0; text++) {
        if (*text < '0' || *text > '9') {
            return -1;
        }
        value = value * 10 + (*text - '0');
        if (value > 255) {
            return -1;
        }
    }
    return value;
}

static int parse(const char *text) {
    if (strncmp(text, "key:", 4) == 0) {
        SDL_Scancode key = SDL_GetScancodeFromName(text + 4);
        return key != SDL_SCANCODE_UNKNOWN && text[4] != 0 ? BINDING_KEY | (int)key : -1;
    }
    if (strncmp(text, "mouse:", 6) == 0) {
        for (int i = 1; i <= MOUSE_INPUT_LAST; i++) {
            if (strcmp(text + 6, mouse_ids[i]) == 0) {
                return BINDING_MOUSE | i;
            }
        }
        return -1;
    }
    if (strncmp(text, "pad:", 4) == 0) {
        SDL_GamepadButton button = SDL_GetGamepadButtonFromString(text + 4);
        return button != SDL_GAMEPAD_BUTTON_INVALID ? BINDING_PAD | (int)button : -1;
    }
    if (strncmp(text, "trigger:", 8) == 0) {
        SDL_GamepadAxis axis = SDL_GetGamepadAxisFromString(text + 8);
        return axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER
                   ? BINDING_TRIGGER | (int)axis
                   : -1;
    }
    if (strncmp(text, "joy:", 4) == 0) {
        int button = small_number(text + 4);
        return button >= 0 ? BINDING_JOY | button : -1;
    }
    if (strncmp(text, "stick:", 6) == 0) {
        for (int half = 0; half < STICK_HALF_COUNT; half++) {
            if (strcmp(text + 6, stick_ids[half]) == 0) {
                return BINDING_STICK | half;
            }
        }
        return -1;
    }
    return strcmp(text, "none") == 0 ? BINDING_NONE : -1;
}

int port_controls_binding_parse(const char *text, int *binding) {
    int parsed = parse(text);

    *binding = parsed < 0 ? BINDING_NONE : parsed;
    return parsed >= 0;
}

/* ---- The devices ------------------------------------------------------------------------------ */
/* a trigger's value (0 to 32767) past which it presses */
static int trigger_down(void) {
    return port_controls()->trigger_press * 32767 / 100;
}

/* ---- The wheel -------------------------------------------------------------------------------- */
/* A notch has no release, so it is held this long (the game reads the pad once a frame) and then let go as long, so
   that the next notch is a press of its own. One more notch waits its turn; the rest of a fast spin is dropped. */
#define WHEEL_HOLD_MS 66u
#define WHEEL_GAP_MS 66u

static float wheel_turned;          /* of the notch under way (a touchpad turns in parts) */
static uint64_t wheel_press_ms[2][2]; /* up and down: when the last two presses start (0: none) */

/* SDL's clock, from 1: its first millisecond is 0, which here is no press */
static uint64_t wheel_ms(void) {
    return SDL_GetTicks() + 1;
}

/* The binding of the notch this event completes, or BINDING_NONE */
static int wheel_binding(const SDL_Event *event) {
    float turn = event->wheel.y;

    if (turn * wheel_turned < 0.0f) {
        wheel_turned = 0.0f;
    }
    wheel_turned += turn;
    if (wheel_turned > -1.0f && wheel_turned < 1.0f) {
        return BINDING_NONE;
    }
    wheel_turned = 0.0f;
    return BINDING_MOUSE | (turn > 0.0f ? MOUSE_WHEEL_UP : MOUSE_WHEEL_DOWN);
}

static void wheel_press(int binding) {
    uint64_t *at = wheel_press_ms[BINDING_CODE(binding) - MOUSE_WHEEL_UP];
    uint64_t now = wheel_ms();

    if (at[1] > now) {
        return; /* (one waits already) */
    }
    uint64_t free_ms = at[1] != 0 ? at[1] + WHEEL_HOLD_MS + WHEEL_GAP_MS : 0;

    at[0] = at[1];
    at[1] = free_ms > now ? free_ms : now;
}

/* A turn of the wheel in the menus is the pointer's: every notch of it, for a fast spin is not to be lost. 1 when it
   was, or is nobody's. */
static int wheel_menus(const SDL_Event *event, int in_menus) {
    static float turned;
    float turn = -event->wheel.y; /* (down: positive) */
    int notches;

    if (turn * turned < 0.0f) {
        turned = 0.0f;
    }
    turned += turn;
    notches = (int)turned;
    turned -= (float)notches;
    return port_menu_mouse_turned(notches, wheel_ms(), in_menus);
}

static int wheel_down(int code) {
    const uint64_t *at = wheel_press_ms[code - MOUSE_WHEEL_UP];
    uint64_t now = wheel_ms();

    for (int i = 0; i < 2; i++) {
        if (at[i] != 0 && now >= at[i] && now - at[i] < WHEEL_HOLD_MS) {
            return 1;
        }
    }
    return 0;
}

static uint8_t stick_byte(int value) {
    return (uint8_t)((value + 32768) >> 8);
}

/* the controller's stick axis past the dead zone (turned around if the player chose), or 0x80 */
#define STICK_DEAD_ZONE 8000
static const SDL_GamepadAxis gamepad_sticks[4] = {SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY,
                                                  SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY};

static int gamepad_stick(SDL_Gamepad *gamepad, int axis, uint8_t *out) {
    const PortControls *controls = port_controls();
    int value = SDL_GetGamepadAxis(gamepad, gamepad_sticks[axis]);

    if (value > -STICK_DEAD_ZONE && value < STICK_DEAD_ZONE) {
        return 0;
    }
    if ((axis == STICK_RX && controls->invert_stick_x) || (axis == STICK_RY && controls->invert_stick_y)) {
        value = value == -32768 ? 32767 : -value;
    }
    *out = stick_byte(value);
    return 1;
}

/* A stick half's amount (BINDING_STICK's code): the controller's stick past the dead zone, as the game reads it */
static const int stick_half_axis[STICK_HALF_COUNT] = {STICK_LY, STICK_LY, STICK_LX, STICK_LX,
                                                      STICK_RY, STICK_RY, STICK_RX, STICK_RX};

static float stick_half_amount(SDL_Gamepad *gamepad, int half) {
    uint8_t byte = 0x80;

    if (port_key_script_down(BINDING_STICK | half)) {
        return 1.0f;
    }
    if (gamepad == NULL || half < 0 || half >= STICK_HALF_COUNT) {
        return 0.0f;
    }
    gamepad_stick(gamepad, stick_half_axis[half], &byte);
    return play_stick_amount(byte, half % 2 == 1); /* (down and right: toward 0xFF) */
}

static int binding_down(int binding, const bool *keys, SDL_MouseButtonFlags mouse, SDL_Gamepad *gamepad) {
    int code = BINDING_CODE(binding);

    if (port_key_script_down(binding)) {
        return 1;
    }
    switch (BINDING_KIND(binding)) {
    case BINDING_KEY:
        return keys != NULL && code < SDL_SCANCODE_COUNT && keys[code];
    case BINDING_MOUSE:
        if (code == MOUSE_WHEEL_UP || code == MOUSE_WHEEL_DOWN) {
            return keys != NULL && wheel_down(code); /* (the window's keyboard: its mouse too) */
        }
        return code >= 1 && code <= 5 && (mouse & SDL_BUTTON_MASK(code)) != 0;
    case BINDING_PAD:
        return gamepad != NULL && SDL_GetGamepadButton(gamepad, (SDL_GamepadButton)code);
    case BINDING_TRIGGER:
        return gamepad != NULL && SDL_GetGamepadAxis(gamepad, (SDL_GamepadAxis)code) > trigger_down();
    case BINDING_JOY: {
        /* a button the gamepad's mapping does not name (a paddle, an extra): the joystick under it has it */
        SDL_Joystick *stick = gamepad != NULL ? SDL_GetGamepadJoystick(gamepad) : NULL;
        return stick != NULL && SDL_GetNumJoystickButtons(stick) > code && SDL_GetJoystickButton(stick, code);
    }
    case BINDING_STICK:
        return stick_half_amount(gamepad, code) >= PLAY_HELD_AMOUNT;
    default:
        return 0;
    }
}

/* What the devices hold, for the pad and the play actions' amounts */
typedef struct {
    const bool *keys;
    SDL_MouseButtonFlags mouse;
    SDL_Gamepad *gamepad;
    int left_taken; /* the left button is the pointer's (port/include/port/menu_mouse.h) */
} Devices;

static float binding_amount(int binding, const void *devices) {
    const Devices *d = devices;

    if (d->left_taken && binding == MOUSE(1)) {
        return 0.0f;
    }
    if (BINDING_KIND(binding) == BINDING_STICK) {
        return stick_half_amount(d->gamepad, BINDING_CODE(binding));
    }
    return binding_down(binding, d->keys, d->mouse, d->gamepad) ? 1.0f : 0.0f;
}

/* The inputs with a meaning of their own (play_controls.h's PlayFixedInput). In the menus the arrows move, Return and
   the left mouse button confirm (START too: the title), Escape and the right one go back, whatever they are bound to,
   as Zeptar's; a controller's d-pad, A and B do as much unless a menus' action has them. The rest of a controller is
   the DualShock's own: its d-pad, shoulders, triggers and stick presses. */
static const PlayFixedInput fixed_inputs[] = {
    {KEY(UP), PAD_UP, 0, 1},
    {KEY(DOWN), PAD_DOWN, 0, 1},
    {KEY(LEFT), PAD_LEFT, 0, 1},
    {KEY(RIGHT), PAD_RIGHT, 0, 1},
    {KEY(RETURN), PAD_CIRCLE | PAD_START, 0, 1},
    {KEY(KP_ENTER), PAD_CIRCLE | PAD_START, 0, 1},
    {MOUSE(1), PAD_CIRCLE | PAD_START, 0, 1},
    {KEY(ESCAPE), PAD_CROSS, 0, 1},
    {MOUSE(3), PAD_CROSS, 0, 1},
    {PAD(DPAD_UP), PAD_UP, PAD_UP, 0},
    {PAD(DPAD_DOWN), PAD_DOWN, PAD_DOWN, 0},
    {PAD(DPAD_LEFT), PAD_LEFT, PAD_LEFT, 0},
    {PAD(DPAD_RIGHT), PAD_RIGHT, PAD_RIGHT, 0},
    {PAD(EAST), PAD_CIRCLE, 0, 0},
    {PAD(SOUTH), PAD_CROSS, 0, 0},
    {PAD(LEFT_SHOULDER), PAD_L1, PAD_L1, 0},
    {PAD(RIGHT_SHOULDER), PAD_R1, PAD_R1, 0},
    {TRIGGER(LEFT), PAD_L2, PAD_L2, 0},
    {TRIGGER(RIGHT), PAD_R2, PAD_R2, 0},
    {PAD(LEFT_STICK), PAD_L3, PAD_L3, 0},
    {PAD(RIGHT_STICK), PAD_R3, PAD_R3, 0},
};
#define FIXED_INPUTS (sizeof(fixed_inputs) / sizeof(fixed_inputs[0]))
_Static_assert(FIXED_INPUTS <= 32, "a bit per input (PlayPadLatch)");

const PlayFixedInput *play_fixed_inputs(size_t *count) {
    *count = FIXED_INPUTS;
    return fixed_inputs;
}

static PlayPadLatch pad_latch; /* (the game's thread) */

static Devices devices_now(int keyboard_focused, void *sdl_gamepad) {
    Devices devices = {keyboard_focused ? SDL_GetKeyboardState(NULL) : NULL,
                       keyboard_focused ? SDL_GetMouseState(NULL, NULL) : 0, sdl_gamepad, 0};
    return devices;
}

/* Whether the left button gives the menus nothing: on a screen with something to pick, and held from there until it is
   let go */
static int left_taken(const Devices *devices) {
    static int taken;

    taken = (taken || port_menu_mouse_takes_left()) &&
            binding_down(MOUSE(1), devices->keys, devices->mouse, devices->gamepad);
    return taken;
}

PortPadState port_controls_read(int keyboard_focused, void *sdl_gamepad, int in_menus) {
    PortPadState state = {0, 0x80, 0x80, 0x80, 0x80};
    uint8_t *sticks[4] = {&state.lx, &state.ly, &state.rx, &state.ry};
    Devices devices = devices_now(keyboard_focused, sdl_gamepad);
    int taken = left_taken(&devices);
    uint16_t buttons[2];

    for (int menus = 0; menus < 2; menus++) {
        devices.left_taken = menus && taken;
        buttons[menus] =
            play_pad_buttons(port_controls(), fixed_inputs, FIXED_INPUTS, menus, binding_amount, &devices);
    }
    state.buttons = play_pad_latch(&pad_latch, in_menus, buttons[0], buttons[1]);
    for (int half = 0; half < STICK_HALF_COUNT; half++) { /* (--key's sticks, pushed all the way) */
        if (port_key_script_down(BINDING_STICK | half)) {
            *sticks[stick_half_axis[half]] = half % 2 == 1 ? 0xFF : 0x00;
        }
    }
    for (int axis = 0; axis < 4 && devices.gamepad != NULL; axis++) {
        gamepad_stick(devices.gamepad, axis, sticks[axis]);
    }
    return state;
}

uint32_t port_controls_read_play(int keyboard_focused, void *sdl_gamepad, int in_menus, float out[PLAY_ACTION_COUNT]) {
    Devices devices = devices_now(keyboard_focused, sdl_gamepad);

    return play_action_amounts_after_menus(port_controls(), fixed_inputs, FIXED_INPUTS, &pad_latch, in_menus,
                                           binding_amount, &devices, out);
}

/* The binding an event presses (BINDING_NONE: none). Triggers: crossing the press point upward. */
static int event_binding(const SDL_Event *event) {
    static int trigger_was_down[SDL_GAMEPAD_AXIS_COUNT]; /* (the window's thread, the one that takes events) */

    switch (event->type) {
    case SDL_EVENT_KEY_DOWN:
        return event->key.repeat ? BINDING_NONE : BINDING_KEY | (int)event->key.scancode;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        return event->button.button >= 1 && event->button.button <= 5 ? BINDING_MOUSE | event->button.button
                                                                      : BINDING_NONE;
    case SDL_EVENT_MOUSE_WHEEL:
        return wheel_binding(event);
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        return BINDING_PAD | event->gbutton.button;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        int axis = event->gaxis.axis;
        int down;

        if (axis != SDL_GAMEPAD_AXIS_LEFT_TRIGGER && axis != SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) {
            return BINDING_NONE;
        }
        down = event->gaxis.value > trigger_down();
        if (down == trigger_was_down[axis]) {
            return BINDING_NONE;
        }
        trigger_was_down[axis] = down;
        return down ? BINDING_TRIGGER | axis : BINDING_NONE;
    }
    case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
        return BINDING_JOY | event->jbutton.button;
    default:
        return BINDING_NONE;
    }
}

int port_controls_host_action(const void *sdl_event, int in_menus) {
    const PortControls *controls = port_controls();
    int binding = event_binding(sdl_event);
    int menus_wheel = ((const SDL_Event *)sdl_event)->type == SDL_EVENT_MOUSE_WHEEL &&
                      wheel_menus(sdl_event, in_menus);

    if (binding == BINDING_NONE) {
        return -1;
    }
    if (BINDING_KIND(binding) == BINDING_MOUSE && BINDING_CODE(binding) >= MOUSE_WHEEL_UP && !menus_wheel) {
        wheel_press(binding); /* (for port_controls_read) */
    }
    for (int action = PORT_ACTION_HOST_FIRST; action < PORT_ACTION_PLAY_FIRST; action++) {
        for (int slot = 0; slot < BINDING_SLOTS; slot++) {
            if (controls->bindings[action][slot] == binding) {
                return action;
            }
        }
    }
    return -1;
}

/* ---- The device last used --------------------------------------------------------------------- */
#define USED_AXIS_PUSH 16000  /* a trigger or a stick half way: a worn stick's drift is less */
#define USED_MOUSE_PIXELS 24.0f /* the mouse moved so far since the controller was used: a nudged desk is less */

static int pad_hints(SDL_JoystickID id) {
    switch (SDL_GetGamepadTypeForID(id)) {
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4:
    case SDL_GAMEPAD_TYPE_PS5:
        return KEY_HINTS_PLAYSTATION;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        return KEY_HINTS_NINTENDO;
    default:
        return KEY_HINTS_XBOX;
    }
}

void port_controls_note_device(const void *sdl_event) {
    static float mouse_moved;
    const SDL_Event *event = sdl_event;

    switch (event->type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_WHEEL:
        port_key_hints_used(KEY_HINTS_KEYS);
        return;
    case SDL_EVENT_MOUSE_MOTION:
        mouse_moved += SDL_fabsf(event->motion.xrel) + SDL_fabsf(event->motion.yrel);
        if (mouse_moved >= USED_MOUSE_PIXELS) {
            port_key_hints_used(KEY_HINTS_KEYS);
        }
        return;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        mouse_moved = 0.0f;
        port_key_hints_used(pad_hints(event->gbutton.which));
        return;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (event->gaxis.value > USED_AXIS_PUSH || event->gaxis.value < -USED_AXIS_PUSH) {
            mouse_moved = 0.0f;
            port_key_hints_used(pad_hints(event->gaxis.which));
        }
        return;
    default:
        return;
    }
}

/* ---- Rebinding -------------------------------------------------------------------------------- */
#define LISTEN_MS 5000u /* a slot waits this long for its key */

static struct {
    int action; /* the slot waiting, or -1 */
    int slot;
    uint64_t until_ms;
} listen = {-1, 0, 0};

void port_controls_set_binding(int action, int slot, int binding) {
    if (action < 0 || action >= ACTION_COUNT || slot < 0 || slot >= BINDING_SLOTS) {
        return;
    }
    (void)port_controls(); /* (the defaults, if nothing set the table yet) */
    table.bindings[action][slot] = binding;
}

void port_controls_listen(int action, int slot) {
    if (action < 0 || action >= ACTION_COUNT || slot < 0 || slot >= BINDING_SLOTS) {
        return;
    }
    listen.action = action;
    listen.slot = slot;
    listen.until_ms = SDL_GetTicks() + LISTEN_MS;
    wheel_turned = 0.0f;
}

int port_controls_listening(int *action, int *slot) {
    if (listen.action >= 0 && SDL_GetTicks() >= listen.until_ms) {
        listen.action = -1;
    }
    if (listen.action < 0) {
        return 0;
    }
    if (action != NULL) {
        *action = listen.action;
    }
    if (slot != NULL) {
        *slot = listen.slot;
    }
    return 1;
}

void port_controls_listen_cancel(void) { listen.action = -1; }

static void listened(int binding) {
    port_controls_set_binding(listen.action, listen.slot, binding);
    listen.action = -1;
}

/* Whether the gamepad's mapping gives this joystick button a gamepad button of its own: then the gamepad's event is
   the one to bind, not the raw joystick's. A button the mapping does not name (a paddle, an extra one) is bound as
   BINDING_JOY. */
static int joystick_button_mapped(SDL_JoystickID id, int button) {
    SDL_Gamepad *pad = SDL_GetGamepadFromID(id);
    char needle[16];
    char *mapping;
    size_t length;
    int mapped = 0;

    if (pad == NULL) {
        return 0; /* (not a gamepad: the joystick's own button is all there is) */
    }
    mapping = SDL_GetGamepadMapping(pad);
    if (mapping == NULL) {
        return 0;
    }
    snprintf(needle, sizeof(needle), ":b%d", button);
    length = strlen(needle);
    for (const char *at = strstr(mapping, needle); at != NULL && !mapped; at = strstr(at + 1, needle)) {
        mapped = at[length] == ',' || at[length] == '\0'; /* (":b5" is not a part of ":b50") */
    }
    SDL_free(mapping);
    return mapped;
}

/* The stick half a stick's axis is pushed most of the way into (the player's turning around of the right stick
   counted, as the amounts count it), or -1 */
#define LISTEN_STICK_PUSH 24000
static int pushed_stick_half(int axis, int value) {
    const PortControls *controls = port_controls();
    int right = axis == SDL_GAMEPAD_AXIS_RIGHTX || axis == SDL_GAMEPAD_AXIS_RIGHTY;
    int vertical = axis == SDL_GAMEPAD_AXIS_LEFTY || axis == SDL_GAMEPAD_AXIS_RIGHTY;

    if (axis != SDL_GAMEPAD_AXIS_LEFTX && axis != SDL_GAMEPAD_AXIS_LEFTY && !right) {
        return -1;
    }
    if (value > -LISTEN_STICK_PUSH && value < LISTEN_STICK_PUSH) {
        return -1;
    }
    if (right && ((vertical && controls->invert_stick_y) || (!vertical && controls->invert_stick_x))) {
        value = -value;
    }
    /* STICK_HALF_*: the stick, then up down left right */
    return (right ? STICK_HALF_RIGHT_UP : STICK_HALF_LEFT_UP) + (vertical ? 0 : 2) + (value > 0 ? 1 : 0);
}

/* While a slot waits the keyboard, the mouse and the controller go to it, not to the menu: the first two slots take
   a key, a mouse button or a notch of the wheel, the last two a controller's button, trigger, extra button or stick
   pushed most of the way. Releases pass. */
int port_controls_event(const void *sdl_event) {
    const SDL_Event *event = sdl_event;
    int pad_slot;

    if (!port_controls_listening(NULL, NULL)) {
        return 0;
    }
    pad_slot = listen.slot >= BINDING_PAD_SLOT;
    switch (event->type) {
    case SDL_EVENT_KEY_DOWN:
        if (event->key.repeat) {
            return 1;
        }
        if (event->key.scancode == SDL_SCANCODE_F1) {
            listen.action = -1;
        } else if (event->key.scancode == SDL_SCANCODE_DELETE) {
            listened(BINDING_NONE);
        } else if (!pad_slot) {
            listened(BINDING_KEY | (int)event->key.scancode);
        }
        return 1;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (!pad_slot && event->button.button >= 1 && event->button.button <= 5) {
            listened(BINDING_MOUSE | (int)event->button.button);
        }
        return 1;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (pad_slot) {
            listened(BINDING_PAD | (int)event->gbutton.button);
        }
        return 1;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (pad_slot && event->gaxis.value > trigger_down() &&
            (event->gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ||
             event->gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) {
            listened(BINDING_TRIGGER | (int)event->gaxis.axis);
        } else if (pad_slot) {
            int half = pushed_stick_half(event->gaxis.axis, event->gaxis.value);

            if (half >= 0) {
                listened(BINDING_STICK | half);
            }
        }
        return 1;
    case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
        if (pad_slot && !joystick_button_mapped(event->jbutton.which, event->jbutton.button)) {
            listened(BINDING_JOY | (int)event->jbutton.button);
        }
        return 1;
    case SDL_EVENT_MOUSE_WHEEL:
        if (!pad_slot) {
            int binding = wheel_binding(event);

            if (binding != BINDING_NONE) {
                listened(binding);
            }
        }
        return 1;
    case SDL_EVENT_TEXT_INPUT:
        return 1;
    default:
        return 0;
    }
}
