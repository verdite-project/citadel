/* port/platform/play_controls.c and the presets of controls_sdl.c: each preset, through a controller, gives the
   player code what the game's own Control Type gave it from the same pad (Player_MapControls and the gun, bow and
   melee code, game/player/player.c, restated here); and the game's frame of play input (presses, the two rules). */
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/input.h"
#include "port/play_controls.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

/* game/player.h's PlayerAxis */
enum {
    AXIS_TURN_RIGHT, AXIS_TURN_LEFT, AXIS_FORWARD, AXIS_BACK, AXIS_STRAFE_LEFT, AXIS_STRAFE_RIGHT,
    AXIS_LOOK_UP, AXIS_LOOK_DOWN, AXIS_ATTACK_RIGHT, AXIS_ATTACK_LEFT, AXIS_ATTACK_UP, AXIS_ATTACK_DOWN,
};

/* The game's own types (game/ui_types.h), in the presets' order */
enum { TYPE_1, TYPE_2, TYPE_3, TYPE_3_REVERSE, TYPE_4, TYPE_4_REVERSE };

/* What the game reads from the pad: the stick values (Input_NormalizeAxis) and each button's pressure (held: 0xFF,
   1.0) */
typedef struct {
    float lx, ly, rx, ry;
    float pressure[12]; /* right left up down triangle circle cross square l1 r1 l2 r2 */
    uint16_t buttons;
} GamePad;

static float normalize(uint8_t raw) {
    int sample = (int)raw - 127;

    if (abs(sample) < 30) {
        return 0.0f;
    }
    sample += sample < 0 ? 30 : -30;
    return (float)sample / 97.0f;
}

static GamePad game_pad(PortPadState state) {
    static const uint16_t order[12] = {PAD_RIGHT, PAD_LEFT, PAD_UP, PAD_DOWN, PAD_TRIANGLE, PAD_CIRCLE,
                                       PAD_CROSS, PAD_SQUARE, PAD_L1, PAD_R1, PAD_L2, PAD_R2};
    GamePad pad = {normalize(state.lx), normalize(state.ly), normalize(state.rx), normalize(state.ry), {0},
                   state.buttons};

    for (int i = 0; i < 12; i++) {
        pad.pressure[i] = (state.buttons & order[i]) ? 1.0f : 0.0f;
    }
    return pad;
}

static float clamp1(float v) {
    return v > 1.0f ? 1.0f : v;
}

/* AX: the stick's value split onto two amounts, overriding them when pushed */
static void split(float v, float *negative, float *positive) {
    if (v < 0.0f) {
        *negative = -v;
    } else if (v > 0.0f) {
        *positive = v;
    }
}

/* Player_MapControls, restated */
static void game_axes(int type, const GamePad *p, float axis[12]) {
    memset(axis, 0, sizeof(float) * 12);
    axis[AXIS_FORWARD] = clamp1(7.0f * p->pressure[2]);
    axis[AXIS_BACK] = clamp1(7.0f * p->pressure[3]);
    split(p->ly, &axis[AXIS_FORWARD], &axis[AXIS_BACK]);
    switch (type) {
    case TYPE_1:
    case TYPE_2:
        if (type == TYPE_1) {
            axis[AXIS_TURN_LEFT] = clamp1(5.0f * p->pressure[1]);
            axis[AXIS_TURN_RIGHT] = clamp1(5.0f * p->pressure[0]);
            split(p->lx, &axis[AXIS_TURN_LEFT], &axis[AXIS_TURN_RIGHT]);
            axis[AXIS_STRAFE_LEFT] = p->pressure[8];
            axis[AXIS_STRAFE_RIGHT] = p->pressure[9];
        } else {
            axis[AXIS_TURN_LEFT] = clamp1(3.0f * p->pressure[8]);
            axis[AXIS_TURN_RIGHT] = clamp1(3.0f * p->pressure[9]);
            axis[AXIS_STRAFE_LEFT] = clamp1(3.0f * p->pressure[1]);
            axis[AXIS_STRAFE_RIGHT] = clamp1(3.0f * p->pressure[0]);
            split(p->lx, &axis[AXIS_STRAFE_LEFT], &axis[AXIS_STRAFE_RIGHT]);
        }
        axis[AXIS_LOOK_UP] = p->pressure[10];
        axis[AXIS_LOOK_DOWN] = p->pressure[11];
        split(p->rx, &axis[AXIS_ATTACK_LEFT], &axis[AXIS_ATTACK_RIGHT]);
        split(p->ry, &axis[AXIS_ATTACK_UP], &axis[AXIS_ATTACK_DOWN]);
        return;
    default:
        if (type == TYPE_3 || type == TYPE_3_REVERSE) {
            axis[AXIS_TURN_LEFT] = clamp1(5.0f * p->pressure[1]);
            axis[AXIS_TURN_RIGHT] = clamp1(5.0f * p->pressure[0]);
            split(p->lx, &axis[AXIS_TURN_LEFT], &axis[AXIS_TURN_RIGHT]);
            split(p->rx, &axis[AXIS_STRAFE_LEFT], &axis[AXIS_STRAFE_RIGHT]);
        } else {
            split(p->rx, &axis[AXIS_TURN_LEFT], &axis[AXIS_TURN_RIGHT]);
            axis[AXIS_STRAFE_LEFT] = clamp1(3.0f * p->pressure[1]);
            axis[AXIS_STRAFE_RIGHT] = clamp1(3.0f * p->pressure[0]);
            split(p->lx, &axis[AXIS_STRAFE_LEFT], &axis[AXIS_STRAFE_RIGHT]);
        }
        if (type == TYPE_3 || type == TYPE_4) {
            split(p->ry, &axis[AXIS_LOOK_UP], &axis[AXIS_LOOK_DOWN]);
        } else {
            split(p->ry, &axis[AXIS_LOOK_DOWN], &axis[AXIS_LOOK_UP]);
        }
        if (p->buttons & PAD_L1) { /* (BT: one of L1, R1; one of L2, R2) */
            axis[AXIS_ATTACK_RIGHT] = 1.0f;
        } else if (p->buttons & PAD_R1) {
            axis[AXIS_ATTACK_LEFT] = 1.0f;
        }
        if (p->buttons & PAD_L2) {
            axis[AXIS_ATTACK_UP] = 1.0f;
        } else if (p->buttons & PAD_R2) {
            axis[AXIS_ATTACK_DOWN] = 1.0f;
        }
        return;
    }
}

/* What the type's gun, bow and melee code acts on, as held: fire (raise, draw), lower, level the view */
typedef struct {
    int fire, lower, level;
} Weapon;

static Weapon game_weapon(int type, const GamePad *p, const float axis[12]) {
    Weapon w;

    if (type < TYPE_3) {
        w.fire = (p->buttons & PAD_R3) != 0;
        w.lower = 0; /* (Attack down held: play_latch_frame's rule, checked below) */
        w.level = axis[AXIS_LOOK_DOWN] > 0.0f && axis[AXIS_LOOK_UP] > 0.0f;
    } else {
        w.fire = (p->buttons & PAD_R1) != 0;
        w.lower = (p->buttons & PAD_L1) != 0;
        w.level = (p->buttons & PAD_R3) != 0;
    }
    return w;
}

/* The same under the port: the game runs as Type 4 and reads the frame's bits */
static Weapon port_weapon(uint16_t held) {
    Weapon w = {(held & PAD_R1) != 0, (held & PAD_L1) != 0, (held & PAD_R3) != 0};
    return w;
}

/* ---- The controller, faked: a DualShock 2's state, read through the bindings ------------------------------------ */
static uint16_t pad_bit(int binding) {
    static const struct {
        int binding;
        uint16_t bit;
    } bits[] = {
        {BINDING_PAD | SDL_GAMEPAD_BUTTON_DPAD_UP, PAD_UP},       {BINDING_PAD | SDL_GAMEPAD_BUTTON_DPAD_DOWN, PAD_DOWN},
        {BINDING_PAD | SDL_GAMEPAD_BUTTON_DPAD_LEFT, PAD_LEFT},   {BINDING_PAD | SDL_GAMEPAD_BUTTON_DPAD_RIGHT, PAD_RIGHT},
        {BINDING_PAD | SDL_GAMEPAD_BUTTON_SOUTH, PAD_CROSS},      {BINDING_PAD | SDL_GAMEPAD_BUTTON_EAST, PAD_CIRCLE},
        {BINDING_PAD | SDL_GAMEPAD_BUTTON_WEST, PAD_SQUARE},      {BINDING_PAD | SDL_GAMEPAD_BUTTON_NORTH, PAD_TRIANGLE},
        {BINDING_PAD | SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, PAD_L1}, {BINDING_PAD | SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, PAD_R1},
        {BINDING_TRIGGER | SDL_GAMEPAD_AXIS_LEFT_TRIGGER, PAD_L2}, {BINDING_TRIGGER | SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, PAD_R2},
        {BINDING_PAD | SDL_GAMEPAD_BUTTON_LEFT_STICK, PAD_L3},    {BINDING_PAD | SDL_GAMEPAD_BUTTON_RIGHT_STICK, PAD_R3},
        {BINDING_PAD | SDL_GAMEPAD_BUTTON_START, PAD_START},      {BINDING_PAD | SDL_GAMEPAD_BUTTON_BACK, PAD_SELECT},
    };

    for (size_t i = 0; i < sizeof(bits) / sizeof(bits[0]); i++) {
        if (bits[i].binding == binding) {
            return bits[i].bit;
        }
    }
    return 0;
}

static float fake_amount(int binding, const void *devices) {
    const PortPadState *state = devices;
    const uint8_t sticks[4] = {state->ly, state->lx, state->ry, state->rx}; /* (STICK_HALF_*: up down left right) */

    if (BINDING_KIND(binding) == BINDING_STICK) {
        int half = BINDING_CODE(binding);
        int vertical = half % 4 < 2;
        uint8_t byte = sticks[(half / 4) * 2 + (vertical ? 0 : 1)];

        return play_stick_amount(byte, half % 2 == 1);
    }
    uint16_t bit = pad_bit(binding);
    return bit != 0 && (state->buttons & bit) ? 1.0f : 0.0f;
}

/* ---- The pads tried ----------------------------------------------------------------------------------------------- */
#define CENTRE 0x80

static int pads_tried;

/* Whether the game's own reading of this pad under the type leaves an amount to one of two buttons (BT's L1 before
   R1, L2 before R2; the d-pad's value overridden by the stick on the same amounts), which the port gives both */
static int game_picks_one(int type, PortPadState s) {
    if (type >= TYPE_3 && (((s.buttons & PAD_L1) && (s.buttons & PAD_R1)) ||
                           ((s.buttons & PAD_L2) && (s.buttons & PAD_R2)))) {
        return 1;
    }
    return ((s.buttons & (PAD_UP | PAD_DOWN)) && s.ly != CENTRE) ||
           ((s.buttons & (PAD_LEFT | PAD_RIGHT)) && s.lx != CENTRE);
}

static void try_pad(PortPadState state) {
    for (int type = 0; type < PLAY_PRESET_COUNT; type++) {
        PortControls controls = port_controls_defaults();
        float amounts[PLAY_ACTION_COUNT];
        float axis[PLAY_AXIS_COUNT];
        float want[12];
        uint16_t held;

        if (game_picks_one(type, state)) {
            continue;
        }
        port_controls_apply_preset(&controls, type);
        play_action_amounts(&controls, fake_amount, &state, amounts);
        play_game_input(amounts, axis, &held);

        GamePad pad = game_pad(state);
        game_axes(type, &pad, want);
        for (int i = 0; i < 12; i++) {
            if (fabsf(axis[i] - want[i]) > 1e-6f) {
                fprintf(stderr, "  %s, buttons %04x sticks %02x %02x %02x %02x: amount %d is %g, the game's %g\n",
                        play_preset_label(type), state.buttons, state.lx, state.ly, state.rx, state.ry, i, axis[i],
                        want[i]);
                failures++;
            }
        }

        /* the button actions (the rules' bits from the frame, as play_latch_frame gives them) */
        PlayLatch latch = {0};
        PlayFrame frame = play_latch_frame(&latch, amounts, 1);
        const uint16_t face = PAD_CIRCLE | PAD_CROSS | PAD_TRIANGLE | PAD_SQUARE | PAD_START | PAD_SELECT;
        Weapon game = game_weapon(type, &pad, want);
        Weapon port = port_weapon(frame.held);

        CHECK((frame.held & face) == (state.buttons & face));
        if (game.fire != port.fire || game.lower != port.lower || game.level != port.level) {
            fprintf(stderr, "  %s, buttons %04x: fire %d lower %d level %d, the game's %d %d %d\n",
                    play_preset_label(type), state.buttons, port.fire, port.lower, port.level, game.fire, game.lower,
                    game.level);
            failures++;
        }
    }
    pads_tried++;
}

static void presets_play_as_the_types(void) {
    static const uint8_t pushes[] = {0x00, 0x30, 0x60, 0xA0, 0xD0, 0xFF};
    PortPadState none = {0, CENTRE, CENTRE, CENTRE, CENTRE};

    try_pad(none);
    for (int bit = 0; bit < 16; bit++) { /* each button alone */
        PortPadState s = none;
        s.buttons = (uint16_t)(1u << bit);
        try_pad(s);
    }
    for (int stick = 0; stick < 4; stick++) { /* each stick axis, all the way and part of it */
        for (size_t i = 0; i < sizeof(pushes); i++) {
            PortPadState s = none;
            uint8_t *axes[4] = {&s.lx, &s.ly, &s.rx, &s.ry};
            *axes[stick] = pushes[i];
            try_pad(s);
        }
    }
    for (int a = 0; a < 16; a++) { /* two buttons, with each stick pushed one way */
        for (int b = a + 1; b < 16; b++) {
            PortPadState s = none;
            s.buttons = (uint16_t)((1u << a) | (1u << b));
            try_pad(s);
            s.rx = 0x10;
            s.ly = 0xE0;
            try_pad(s);
        }
    }
}

/* ---- The game's frame --------------------------------------------------------------------------------------------- */
static void frames(void) {
    float amounts[PLAY_ACTION_COUNT] = {0};
    PlayLatch latch = {0};
    PlayFrame frame;

    /* a press is the first frame held */
    amounts[ACTION_INTERACT - PORT_ACTION_PLAY_FIRST] = 1.0f;
    frame = play_latch_frame(&latch, amounts, 1);
    CHECK((frame.held & PAD_CIRCLE) && (frame.pressed & PAD_CIRCLE));
    frame = play_latch_frame(&latch, amounts, 1);
    CHECK((frame.held & PAD_CIRCLE) && !(frame.pressed & PAD_CIRCLE));
    amounts[ACTION_INTERACT - PORT_ACTION_PLAY_FIRST] = 0.4f; /* (under half: not held) */
    frame = play_latch_frame(&latch, amounts, 1);
    CHECK(!(frame.held & PAD_CIRCLE));
    amounts[ACTION_INTERACT - PORT_ACTION_PLAY_FIRST] = 0.0f;

    /* Attack down held 10 frames lowers once, with no controller button for it; never with one */
    amounts[ACTION_ATTACK_DOWN - PORT_ACTION_PLAY_FIRST] = 0.8f;
    int lowered = 0;
    for (int i = 0; i < 25; i++) {
        frame = play_latch_frame(&latch, amounts, 0);
        if (frame.pressed & PAD_L1) {
            lowered++;
            CHECK(i == 9 || i == 19);
        }
        CHECK(!(frame.held & PAD_L1));
    }
    CHECK(lowered == 2);
    latch.attack_down_frames = 0;
    for (int i = 0; i < 25; i++) {
        CHECK(!(play_latch_frame(&latch, amounts, 1).pressed & PAD_L1));
    }
    amounts[ACTION_ATTACK_DOWN - PORT_ACTION_PLAY_FIRST] = 0.0f;

    /* Look up and down together level the view */
    amounts[ACTION_LOOK_UP - PORT_ACTION_PLAY_FIRST] = 1.0f;
    CHECK(!(play_latch_frame(&latch, amounts, 1).held & PAD_R3));
    amounts[ACTION_LOOK_DOWN - PORT_ACTION_PLAY_FIRST] = 0.3f;
    frame = play_latch_frame(&latch, amounts, 1);
    CHECK((frame.held & PAD_R3) && (frame.pressed & PAD_R3));
}

/* One read of the pad in play: the frame, taken by the player code */
static PlayFrame play_frame(PlayLatch *latch, const float amounts[PLAY_ACTION_COUNT]) {
    PlayFrame frame = play_latch_frame(latch, amounts, 1);

    play_latch_moved(latch);
    return frame;
}

/* Walk forward (toggle): on at a press, off at the next, at Walk back and when play stops */
static void auto_walk(void) {
    float amounts[PLAY_ACTION_COUNT] = {0};
    float *key = &amounts[ACTION_AUTO_WALK - PORT_ACTION_PLAY_FIRST];
    float *back = &amounts[ACTION_WALK_BACK - PORT_ACTION_PLAY_FIRST];
    PlayLatch latch = {0};

    CHECK(play_frame(&latch, amounts).axis[AXIS_FORWARD] == 0.0f);
    *key = 1.0f;
    CHECK(play_frame(&latch, amounts).axis[AXIS_FORWARD] == 1.0f);
    CHECK(play_frame(&latch, amounts).axis[AXIS_FORWARD] == 1.0f); /* (held: one press) */
    *key = 0.0f;
    CHECK(play_frame(&latch, amounts).axis[AXIS_FORWARD] == 1.0f);
    *key = 1.0f;
    CHECK(play_frame(&latch, amounts).axis[AXIS_FORWARD] == 0.0f);

    *key = 0.0f;
    play_frame(&latch, amounts);
    *key = 1.0f;
    play_frame(&latch, amounts);
    *key = 0.0f;
    *back = 0.3f;
    CHECK(play_frame(&latch, amounts).axis[AXIS_FORWARD] == 0.0f);
    *back = 0.0f;
    CHECK(play_frame(&latch, amounts).axis[AXIS_FORWARD] == 0.0f); /* (and it stays off) */

    *key = 1.0f;
    CHECK(play_frame(&latch, amounts).axis[AXIS_FORWARD] == 1.0f);
    *key = 0.0f;
    play_latch_frame(&latch, amounts, 1); /* a menu: read after read, nobody moved */
    CHECK(play_latch_frame(&latch, amounts, 1).axis[AXIS_FORWARD] == 0.0f);
    *key = 1.0f; /* (pressed there: nothing) */
    CHECK(play_latch_frame(&latch, amounts, 1).axis[AXIS_FORWARD] == 0.0f);
    play_latch_moved(&latch);
    CHECK(play_frame(&latch, amounts).axis[AXIS_FORWARD] == 0.0f);
}

/* ---- The pad ------------------------------------------------------------------------------------------------------ */
/* Keys and mouse buttons held, for the pad */
typedef struct {
    int held[4];
} Keys;

static float key_amount(int binding, const void *devices) {
    const Keys *keys = devices;

    for (int i = 0; i < 4; i++) {
        if (keys->held[i] == binding) {
            return 1.0f;
        }
    }
    return 0.0f;
}

#define KEY(name) (BINDING_KEY | SDL_SCANCODE_##name)
#define CLICK(button) (BINDING_MOUSE | (button))

static uint16_t keys_give(const PortControls *controls, int in_menus, Keys keys) {
    size_t count;
    const PlayFixedInput *fixed = play_fixed_inputs(&count);

    return play_pad_buttons(controls, fixed, count, in_menus, key_amount, &keys);
}

/* A controller at any preset is the DualShock 2, button for button, in the menus and in play */
static void controller_is_the_pad(void) {
    size_t count;
    const PlayFixedInput *fixed = play_fixed_inputs(&count);

    for (int preset = 0; preset < PLAY_PRESET_COUNT; preset++) {
        PortControls controls = port_controls_defaults();
        PlayPadLatch latch = {0};

        port_controls_apply_preset(&controls, preset);
        for (int a = 0; a < 16; a++) {
            for (int b = a; b < 16; b++) {
                for (int push = 0; push < 9; push++) { /* (each stick's half pushed, or none: no button of its own) */
                    PortPadState s = {(uint16_t)((1u << a) | (1u << b)), CENTRE, CENTRE, CENTRE, CENTRE};
                    uint8_t *axes[4] = {&s.lx, &s.ly, &s.rx, &s.ry};
                    uint16_t play, menus;

                    if (push < 8) {
                        *axes[push / 2] = push % 2 ? 0xFF : 0x00;
                    }
                    play = play_pad_buttons(&controls, fixed, count, 0, fake_amount, &s);
                    menus = play_pad_buttons(&controls, fixed, count, 1, fake_amount, &s);
                    CHECK(play == s.buttons && menus == s.buttons);
                    CHECK(play_pad_latch(&latch, a & 1, play, menus) == s.buttons); /* (never held back) */
                }
            }
        }
    }
}

/* What the keys give in the menus and in play, by the defaults and rebound */
static void keys_on_the_pad(void) {
    static const struct {
        int input;
        uint16_t in_menus, in_play;
    } wanted[] = {
        {KEY(E), PAD_CIRCLE, PAD_CIRCLE},       {KEY(TAB), PAD_CROSS, PAD_CROSS},
        {KEY(Q), PAD_TRIANGLE, PAD_TRIANGLE},   {KEY(F), PAD_SQUARE, PAD_SQUARE},
        {KEY(W), PAD_UP, PAD_UP},               {KEY(S), PAD_DOWN, PAD_DOWN},
        {KEY(A), PAD_LEFT, PAD_LEFT},           {KEY(D), PAD_RIGHT, PAD_RIGHT},
        {KEY(UP), PAD_UP, 0},                   {KEY(DOWN), PAD_DOWN, 0},
        {KEY(LEFT), PAD_LEFT, 0},               {KEY(RIGHT), PAD_RIGHT, 0},
        {KEY(RETURN), PAD_CIRCLE | PAD_START, PAD_START},
        {KEY(ESCAPE), PAD_CROSS, PAD_SELECT},
        {CLICK(1), PAD_CIRCLE | PAD_START, PAD_L1}, {CLICK(3), PAD_CROSS, PAD_R1},
        {CLICK(MOUSE_WHEEL_UP), 0, PAD_L2},     {CLICK(MOUSE_WHEEL_DOWN), 0, PAD_R2},
        {KEY(F2), 0, 0},
    };
    PortControls c = port_controls_defaults();

    for (int preset = 0; preset < PLAY_PRESET_COUNT; preset++) { /* (A and D turn or step aside: the same here) */
        port_controls_apply_preset(&c, preset);
        for (size_t i = 0; i < sizeof(wanted) / sizeof(wanted[0]); i++) {
            Keys keys = {{wanted[i].input}};

            CHECK(keys_give(&c, 1, keys) == wanted[i].in_menus);
            CHECK(keys_give(&c, 0, keys) == wanted[i].in_play);
        }
    }

    /* one key, one thing in each place: Q turns in play and is the guide in the menus, not left as well */
    c = port_controls_defaults();
    c.bindings[ACTION_TURN_LEFT][0] = KEY(Q);
    c.bindings[ACTION_SWITCH_HANDS][0] = KEY(X);
    CHECK(keys_give(&c, 1, (Keys){{KEY(Q)}}) == PAD_TRIANGLE && keys_give(&c, 0, (Keys){{KEY(Q)}}) == PAD_LEFT);
    CHECK(keys_give(&c, 1, (Keys){{KEY(X)}}) == 0 && keys_give(&c, 0, (Keys){{KEY(X)}}) == PAD_TRIANGLE);
    /* nobody is locked out: the fixed keys whatever they are bound to, and with nothing bound */
    c.bindings[ACTION_STATUS_MENU][0] = KEY(RETURN);
    c.bindings[ACTION_USE_ITEM][0] = KEY(UP);
    CHECK(keys_give(&c, 1, (Keys){{KEY(RETURN)}}) == (PAD_CIRCLE | PAD_START));
    CHECK(keys_give(&c, 0, (Keys){{KEY(RETURN)}}) == PAD_CROSS);
    CHECK(keys_give(&c, 1, (Keys){{KEY(UP)}}) == PAD_UP && keys_give(&c, 0, (Keys){{KEY(UP)}}) == PAD_START);
    memset(c.bindings, 0, sizeof(c.bindings));
    CHECK(keys_give(&c, 1, (Keys){{KEY(DOWN), KEY(ESCAPE)}}) == (PAD_DOWN | PAD_CROSS));
    /* a controller: its d-pad, A and B in the menus unless a menus' action has them */
    c = port_controls_defaults();
    c.bindings[ACTION_SWITCH_HANDS][2] = BINDING_PAD | SDL_GAMEPAD_BUTTON_DPAD_LEFT;
    c.bindings[ACTION_INTERACT][2] = BINDING_PAD | SDL_GAMEPAD_BUTTON_WEST;
    c.bindings[ACTION_STATUS_MENU][2] = BINDING_PAD | SDL_GAMEPAD_BUTTON_EAST;
    CHECK(keys_give(&c, 1, (Keys){{BINDING_PAD | SDL_GAMEPAD_BUTTON_DPAD_LEFT}}) == PAD_LEFT);
    CHECK(keys_give(&c, 0, (Keys){{BINDING_PAD | SDL_GAMEPAD_BUTTON_DPAD_LEFT}}) == PAD_TRIANGLE);
    CHECK(keys_give(&c, 1, (Keys){{BINDING_PAD | SDL_GAMEPAD_BUTTON_EAST}}) == PAD_CROSS);
    CHECK(keys_give(&c, 1, (Keys){{BINDING_PAD | SDL_GAMEPAD_BUTTON_SOUTH}}) == PAD_CROSS);
    CHECK(keys_give(&c, 0, (Keys){{BINDING_PAD | SDL_GAMEPAD_BUTTON_SOUTH}}) == 0);
}

/* One press does one thing as a menu opens and closes */
static void presses_across_menus(void) {
    const PortControls c = port_controls_defaults();
    PlayPadLatch latch = {0};
    float amounts[PLAY_ACTION_COUNT];
    size_t count;
    const PlayFixedInput *fixed = play_fixed_inputs(&count);
#define GIVES(menus, ...) \
    play_pad_latch(&latch, menus, keys_give(&c, 0, (Keys){{__VA_ARGS__}}), keys_give(&c, 1, (Keys){{__VA_ARGS__}}))
#define AMOUNT(menus, action, ...)                                                                                     \
    (play_action_amounts_after_menus(&c, fixed, count, &latch, menus, key_amount, &(Keys){{__VA_ARGS__}}, amounts),    \
     amounts[(action) - PORT_ACTION_PLAY_FIRST])

    /* Escape pauses; held as the pause screen has the pad, it does not leave it; pressed again, it does */
    CHECK(GIVES(0, KEY(ESCAPE)) == PAD_SELECT);
    CHECK(GIVES(1, KEY(ESCAPE)) == 0 && GIVES(1, KEY(ESCAPE)) == 0);
    CHECK(GIVES(1, 0) == 0 && GIVES(1, KEY(ESCAPE)) == PAD_CROSS);
    /* (and nothing in play until let go: neither the pad nor the pause) */
    CHECK(AMOUNT(1, ACTION_PAUSE_MENU, KEY(ESCAPE)) == 0.0f);
    CHECK(GIVES(0, KEY(ESCAPE)) == 0 && AMOUNT(0, ACTION_PAUSE_MENU, KEY(ESCAPE)) == 0.0f);
    CHECK(AMOUNT(0, ACTION_PAUSE_MENU, 0) == 0.0f && AMOUNT(0, ACTION_PAUSE_MENU, KEY(ESCAPE)) == 1.0f);

    /* the mouse held from a fight confirms nothing; the click that closes a message is no blow */
    CHECK(GIVES(0, CLICK(1)) == PAD_L1 && AMOUNT(0, ACTION_ATTACK_RIGHT, CLICK(1)) == 1.0f);
    CHECK(GIVES(1, CLICK(1)) == 0 && GIVES(1, CLICK(1), KEY(W)) == PAD_UP);
    CHECK(GIVES(1, 0) == 0 && GIVES(1, CLICK(1)) == (PAD_CIRCLE | PAD_START));
    AMOUNT(1, ACTION_ATTACK_RIGHT, CLICK(1));
    CHECK(AMOUNT(0, ACTION_ATTACK_RIGHT, CLICK(1)) == 0.0f && AMOUNT(0, ACTION_FIRE, CLICK(1)) == 0.0f);
    AMOUNT(0, ACTION_FIRE, 0);
    CHECK(AMOUNT(0, ACTION_ATTACK_RIGHT, CLICK(1)) == 1.0f);

    /* E and W mean the same in both: held on as they were (the game acts on a new press only) */
    GIVES(0, 0);
    CHECK(GIVES(0, KEY(E), KEY(W)) == (PAD_CIRCLE | PAD_UP) && GIVES(1, KEY(E), KEY(W)) == (PAD_CIRCLE | PAD_UP));
    CHECK(AMOUNT(1, ACTION_WALK_FORWARD, KEY(W)) == 1.0f && AMOUNT(0, ACTION_WALK_FORWARD, KEY(W)) == 1.0f);

    /* the menus have the pad from the second read that moved nobody */
    PlayLatch reads = {0};
    play_latch_frame(&reads, amounts, 1);
    CHECK(!play_latch_in_menus(&reads));
    play_latch_frame(&reads, amounts, 1);
    CHECK(play_latch_in_menus(&reads));
    play_latch_moved(&reads);
    CHECK(!play_latch_in_menus(&reads));
#undef GIVES
#undef AMOUNT
}

/* Which actions a stick gave the amount of: the turn, not the same turn from a button */
static void amounts_from_a_stick(void) {
    const uint32_t turn_left = UINT32_C(1) << (ACTION_TURN_LEFT - PORT_ACTION_PLAY_FIRST);
    PortControls controls = port_controls_defaults();
    float amounts[PLAY_ACTION_COUNT];
    PortPadState state = {0, CENTRE, CENTRE, 0x00, CENTRE};

    CHECK(play_action_amounts(&controls, fake_amount, &state, amounts) == turn_left);
    state.rx = CENTRE;
    CHECK(play_action_amounts(&controls, fake_amount, &state, amounts) == 0);
    port_controls_apply_preset(&controls, PLAY_PRESET_TYPE_1);
    state.buttons = PAD_LEFT;
    CHECK(play_action_amounts(&controls, fake_amount, &state, amounts) == 0);
    CHECK(amounts[ACTION_TURN_LEFT - PORT_ACTION_PLAY_FIRST] == 1.0f);
    CHECK(play_axis_action(AXIS_TURN_LEFT) == ACTION_TURN_LEFT && play_axis_action(AXIS_LOOK_UP) == ACTION_LOOK_UP);
}

static void stick_curve(void) {
    CHECK(play_stick_amount(0x80, 0) == 0.0f && play_stick_amount(0x80, 1) == 0.0f);
    CHECK(play_stick_amount(0x00, 0) == 1.0f && play_stick_amount(0x00, 1) == 0.0f);
    CHECK(play_stick_amount(0xFF, 1) == normalize(0xFF) && play_stick_amount(0xFF, 0) == 0.0f);
    for (int byte = 0; byte < 256; byte++) {
        float v = normalize((uint8_t)byte);
        CHECK(play_stick_amount((uint8_t)byte, 0) == (v < 0.0f ? -v : 0.0f));
        CHECK(play_stick_amount((uint8_t)byte, 1) == (v > 0.0f ? v : 0.0f));
    }
}

int main(void) {
    stick_curve();
    presets_play_as_the_types();
    frames();
    auto_walk();
    amounts_from_a_stick();
    controller_is_the_pad();
    keys_on_the_pad();
    presses_across_menus();
    if (failures != 0) {
        fprintf(stderr, "play_controls_test: %d failures (%d pads)\n", failures, pads_tried);
        return 1;
    }
    printf("play_controls_test: ok (%d pads, each under the six types)\n", pads_tried);
    return 0;
}
