/* The names of the player's keys in the game's help lines and prompts (port/include/port/key_hints.h) */
#include "port/key_hints.h"

#include <stdio.h>
#include <string.h>

#include "port/controls.h"
#include "port/input.h"
#include "port/play_controls.h"

/* ---- Which device ------------------------------------------------------------------------------------------- */
static const char *const style_names[KEY_HINTS_COUNT] = {"symbols", "keys", "xbox", "playstation", "nintendo"};

static int forced = -1;
static int live;
static int device = KEY_HINTS_KEYS;

int port_key_hints_style(void) {
    if (forced >= 0) {
        return forced;
    }
    return !live ? KEY_HINTS_SYMBOLS : device;
}

void port_key_hints_used(int style) {
    if (style > KEY_HINTS_SYMBOLS && style < KEY_HINTS_COUNT) {
        device = style;
    }
}

void port_key_hints_live(void) {
    live = 1;
}

int port_key_hints_force(const char *name) {
    for (int style = 0; style < KEY_HINTS_COUNT; style++) {
        if (strcmp(name, style_names[style]) == 0) {
            forced = style;
            return 1;
        }
    }
    return 0;
}

/* ---- Names -------------------------------------------------------------------------------------------------- */
/* Shift-JIS */
#define SJIS_CIRCLE "\x81\x9B"
#define SJIS_CROSS "\x81\x7E"
#define SJIS_TRIANGLE "\x81\xA2"
#define SJIS_SQUARE "\x81\xA0"
#define SJIS_RIGHT "\x81\xA8"
#define SJIS_LEFT "\x81\xA9"
#define SJIS_UP "\x81\xAA"
#define SJIS_DOWN "\x81\xAB"
#define SJIS_COLON "\x81\x46"
#define SJIS_SPACE "\x81\x40"

typedef struct {
    const char *label; /* port_controls_binding_label's */
    const char *name;
} ShortName;

/* the keys and the mouse's buttons whose names are long */
static const ShortName key_names[] = {
    {"Return", "Enter"},     {"Escape", "Esc"},        {"Backspace", "Bksp"},   {"CapsLock", "Caps"},
    {"PrintScreen", "PrtSc"}, {"ScrollLock", "ScrLk"}, {"Insert", "Ins"},       {"Delete", "Del"},
    {"PageUp", "PgUp"},      {"PageDown", "PgDn"},     {"Numlock", "NumLk"},    {"Application", "Menu"},
    {"Left Shift", "L.Shift"}, {"Right Shift", "R.Shift"}, {"Left Ctrl", "L.Ctrl"}, {"Right Ctrl", "R.Ctrl"},
    {"Left Alt", "L.Alt"},   {"Right Alt", "R.Alt"},   {"Left GUI", "L.Win"},   {"Right GUI", "R.Win"},
    {"Left", SJIS_LEFT},     {"Right", SJIS_RIGHT},    {"Up", SJIS_UP},         {"Down", SJIS_DOWN},
    {"Keypad Enter", "NumEnt"},
    {"Mouse left", "LMB"},   {"Mouse middle", "MMB"},  {"Mouse right", "RMB"},  {"Mouse 4", "MB4"},
    {"Mouse 5", "MB5"},      {"Mouse wheel up", "Wheel" SJIS_UP}, {"Mouse wheel down", "Wheel" SJIS_DOWN},
};

/* a controller's buttons, by their Xbox labels, as each kind of controller names them */
static const struct {
    const char *label;
    const char *names[3]; /* Xbox, PlayStation, Nintendo */
} pad_names[] = {
    {"Pad A", {"A", SJIS_CROSS, "B"}},
    {"Pad B", {"B", SJIS_CIRCLE, "A"}},
    {"Pad X", {"X", SJIS_SQUARE, "Y"}},
    {"Pad Y", {"Y", SJIS_TRIANGLE, "X"}},
    {"Pad LB", {"LB", "L1", "L"}},
    {"Pad RB", {"RB", "R1", "R"}},
    {"Pad LT", {"LT", "L2", "ZL"}},
    {"Pad RT", {"RT", "R2", "ZR"}},
    {"Pad left stick", {"LS", "L3", "LS"}},
    {"Pad right stick", {"RS", "R3", "RS"}},
    {"Pad Back", {"Back", "Share", "-"}},
    {"Pad Start", {"Start", "Options", "+"}},
    {"Pad mute / share", {"Share", "Mute", "Capture"}},
    {"Pad touchpad", {"Touch", "Touch", "Touch"}},
    {"Pad up", {SJIS_UP, SJIS_UP, SJIS_UP}},
    {"Pad down", {SJIS_DOWN, SJIS_DOWN, SJIS_DOWN}},
    {"Pad left", {SJIS_LEFT, SJIS_LEFT, SJIS_LEFT}},
    {"Pad right", {SJIS_RIGHT, SJIS_RIGHT, SJIS_RIGHT}},
    {"Pad right paddle 1", {"RP1", "RP1", "RP1"}},
    {"Pad left paddle 1", {"LP1", "LP1", "LP1"}},
    {"Pad right paddle 2", {"RP2", "RP2", "RP2"}},
    {"Pad left paddle 2", {"LP2", "LP2", "LP2"}},
    {"L stick up", {"LS" SJIS_UP, "LS" SJIS_UP, "LS" SJIS_UP}},
    {"L stick down", {"LS" SJIS_DOWN, "LS" SJIS_DOWN, "LS" SJIS_DOWN}},
    {"L stick left", {"LS" SJIS_LEFT, "LS" SJIS_LEFT, "LS" SJIS_LEFT}},
    {"L stick right", {"LS" SJIS_RIGHT, "LS" SJIS_RIGHT, "LS" SJIS_RIGHT}},
    {"R stick up", {"RS" SJIS_UP, "RS" SJIS_UP, "RS" SJIS_UP}},
    {"R stick down", {"RS" SJIS_DOWN, "RS" SJIS_DOWN, "RS" SJIS_DOWN}},
    {"R stick left", {"RS" SJIS_LEFT, "RS" SJIS_LEFT, "RS" SJIS_LEFT}},
    {"R stick right", {"RS" SJIS_RIGHT, "RS" SJIS_RIGHT, "RS" SJIS_RIGHT}},
};

#define COUNT(array) (sizeof(array) / sizeof((array)[0]))
#define KEY_NAME_MOST 8 /* a key of no short name is cut to so many letters */

void port_hint_binding_name(int binding, int style, char *out, size_t size) {
    char label[64];
    const char *name = label;
    int most = KEY_NAME_MOST;

    if (size == 0) {
        return;
    }
    port_controls_binding_label(binding, label, sizeof(label));
    if (BINDING_KIND(binding) == BINDING_KEY || BINDING_KIND(binding) == BINDING_MOUSE) {
        for (size_t i = 0; i < COUNT(key_names); i++) {
            if (strcmp(label, key_names[i].label) == 0) {
                snprintf(out, size, "%s", key_names[i].name);
                return;
            }
        }
        if (strcmp(label, "#") == 0) {
            name = "##"; /* (one '#' to the game's text) */
        } else if (strncmp(label, "Keypad ", 7) == 0) {
            snprintf(out, size, "Num%.4s", label + 7);
            return;
        }
        snprintf(out, size, "%.*s", most, name);
        return;
    }
    for (size_t i = 0; i < COUNT(pad_names); i++) {
        if (strcmp(label, pad_names[i].label) == 0) {
            int kind = style >= KEY_HINTS_XBOX && style < KEY_HINTS_COUNT ? style - KEY_HINTS_XBOX : 0;

            snprintf(out, size, "%s", pad_names[i].names[kind]);
            return;
        }
    }
    if (BINDING_KIND(binding) == BINDING_JOY) {
        snprintf(out, size, "B%d", BINDING_CODE(binding));
        return;
    }
    snprintf(out, size, "%.*s", most, strncmp(label, "Pad ", 4) == 0 ? label + 4 : label);
}

/* ---- The binding a symbol stands for ------------------------------------------------------------------------ */
typedef struct {
    const char *symbol;
    uint16_t bit;
    int actions[2]; /* the actions that give it in the menus (play_controls.c), the likelier first; -1: no second */
} Symbol;

static const Symbol symbols[] = {
    {SJIS_CIRCLE, PAD_CIRCLE, {ACTION_INTERACT, -1}},
    {SJIS_CROSS, PAD_CROSS, {ACTION_STATUS_MENU, -1}},
    {SJIS_TRIANGLE, PAD_TRIANGLE, {ACTION_ITEM_GUIDE, -1}},
    {SJIS_SQUARE, PAD_SQUARE, {ACTION_ITEM_DATA, -1}},
    {SJIS_LEFT, PAD_LEFT, {ACTION_STRAFE_LEFT, ACTION_TURN_LEFT}},
    {SJIS_RIGHT, PAD_RIGHT, {ACTION_STRAFE_RIGHT, ACTION_TURN_RIGHT}},
};

static const Symbol *symbol_at(const char *text) {
    for (size_t i = 0; i < COUNT(symbols); i++) {
        if (strncmp(text, symbols[i].symbol, 2) == 0) {
            return &symbols[i];
        }
    }
    return NULL;
}

static float only(int binding, const void *held) {
    return binding == *(const int *)held ? 1.0f : 0.0f;
}

/* Whether the binding, pressed in the menus, gives this button and does nothing else there */
static int gives(int binding, uint16_t bit) {
    const uint16_t acting = PAD_CIRCLE | PAD_CROSS | PAD_TRIANGLE | PAD_SQUARE | PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT;
    size_t count;
    const PlayFixedInput *fixed = play_fixed_inputs(&count);

    return binding != BINDING_NONE &&
           (play_pad_buttons(port_controls(), fixed, count, 1, only, &binding) & acting) == bit;
}

static int is_pad(int binding) {
    return BINDING_KIND(binding) != BINDING_KEY && BINDING_KIND(binding) != BINDING_MOUSE;
}

/* The device's binding for a button in the menus: the actions' slots, then the inputs that always do it; BINDING_NONE
   when the device has none */
static int binding_for(const Symbol *symbol, int pad) {
    size_t count;
    const PlayFixedInput *fixed = play_fixed_inputs(&count);

    for (int i = 0; i < 2 && symbol->actions[i] >= 0; i++) {
        const int *slots = port_controls()->bindings[symbol->actions[i]] + (pad ? BINDING_PAD_SLOT : 0);

        for (int slot = 0; slot < BINDING_PAD_SLOT; slot++) {
            if (gives(slots[slot], symbol->bit)) {
                return slots[slot];
            }
        }
    }
    for (size_t i = 0; i < count; i++) {
        if (is_pad(fixed[i].binding) == pad && gives(fixed[i].binding, symbol->bit)) {
            return fixed[i].binding;
        }
    }
    return BINDING_NONE;
}

/* ---- The text ----------------------------------------------------------------------------------------------- */
#define NAME_SIZE 24

/* appends, or nothing when it would not fit */
static void append(char *out, size_t size, const char *text) {
    size_t at = strlen(out), length = strlen(text);

    if (at + length < size) {
        memcpy(out + at, text, length + 1);
    }
}

/* The length of a run of symbols with a "：" after it, or 0 */
static size_t hint_length(const char *text) {
    size_t length = 0;

    while (symbol_at(text + length) != NULL) {
        length += 2;
    }
    return length != 0 && strncmp(text + length, SJIS_COLON, 2) == 0 ? length : 0;
}

/* The names of a run of symbols, "[A/D]", or 0 when the device has none of them */
static int hint_names(const char *run, size_t length, int style, char *out, size_t size) {
    int any = 0;

    out[0] = '\0';
    for (size_t at = 0; at < length; at += 2) {
        const Symbol *symbol = symbol_at(run + at);
        int arrow = symbol->bit == PAD_LEFT || symbol->bit == PAD_RIGHT;
        char name[NAME_SIZE];

        if (style != KEY_HINTS_KEYS && arrow) {
            snprintf(name, sizeof(name), "%s", symbol->symbol); /* (a controller's d-pad and its left stick) */
        } else {
            int binding = binding_for(symbol, style != KEY_HINTS_KEYS);

            if (binding == BINDING_NONE) {
                continue;
            }
            port_hint_binding_name(binding, style, name, sizeof(name));
        }
        if (any && !(arrow && strcmp(name, symbol->symbol) == 0)) {
            append(out, size, "/"); /* ("A/D", but the arrows close together) */
        }
        append(out, size, name);
        any = 1;
    }
    return any;
}

/* the next character of Shift-JIS text: one byte or two */
static size_t character(const char *text) {
    unsigned char c = (unsigned char)text[0];

    return ((c >= 0x81 && c <= 0x9F) || (c >= 0xE0 && c <= 0xFC)) && text[1] != '\0' ? 2 : 1;
}

/* past what a button that the device lacks is for: to the next hint, or the text's end */
static const char *next_hint(const char *text) {
    while (*text != '\0' && hint_length(text) == 0) {
        text += character(text);
    }
    return text;
}

/* the buttons named in port_hint_text's last answer */
static PortHintPart parts[8];
static int part_count;

int port_hint_parts(const PortHintPart **out) {
    *out = parts;
    return part_count;
}

/* the button a run of symbols is: the first that is no arrow; the right arrow for arrows alone */
static uint16_t run_button(const char *run, size_t length) {
    for (size_t at = 0; at < length; at += 2) {
        uint16_t bit = symbol_at(run + at)->bit;

        if (bit != PAD_LEFT && bit != PAD_RIGHT) {
            return bit;
        }
    }
    return PAD_RIGHT;
}

const char *port_hint_text(const char *original) {
    static char line[512];
    const char *text = original;
    int style = port_key_hints_style();
    int found = 0;

    part_count = 0;
    if (text == NULL || style == KEY_HINTS_SYMBOLS) {
        return text;
    }
    line[0] = '\0';
    while (*text != '\0') {
        size_t length = hint_length(text);
        char names[4 * NAME_SIZE];
        char one[3] = {0};

        if (length != 0) {
            found = 1;
            if (!hint_names(text, length, style, names, sizeof(names))) {
                text = next_hint(text + length);
                continue;
            }
            if (line[0] != '\0') {
                append(line, sizeof(line), SJIS_SPACE); /* (one more: the names have spaces of their own) */
            }
            if (part_count < (int)COUNT(parts)) {
                parts[part_count].from = strlen(line);
                parts[part_count].button = run_button(text, length);
                part_count++;
            }
            append(line, sizeof(line), "[");
            append(line, sizeof(line), names);
            append(line, sizeof(line), "] ");
            text += length + 2; /* (the bracket stands for the colon) */
            continue;
        }
        length = character(text);
        memcpy(one, text, length);
        append(line, sizeof(line), one);
        text += length;
        if (part_count > 0 && strcmp(one, SJIS_SPACE) != 0 && strcmp(one, " ") != 0) {
            parts[part_count - 1].to = strlen(line);
        }
    }
    return found ? line : original;
}

const char *port_hint_push_start(const char *text) {
    static char line[64];
    int style = port_key_hints_style(), pad = style != KEY_HINTS_KEYS;
    const int *slots = port_controls()->bindings[ACTION_USE_ITEM] + (pad ? BINDING_PAD_SLOT : 0);
    size_t count;
    const PlayFixedInput *fixed = play_fixed_inputs(&count);
    int binding = BINDING_NONE;
    char name[NAME_SIZE];

    if (style == KEY_HINTS_SYMBOLS) {
        return text;
    }
    for (int slot = 0; slot < BINDING_PAD_SLOT && binding == BINDING_NONE; slot++) {
        binding = slots[slot];
    }
    for (size_t i = 0; i < count && binding == BINDING_NONE; i++) {
        if (is_pad(fixed[i].binding) == pad && (fixed[i].in_menus & (PAD_START | PAD_CIRCLE)) != 0) {
            binding = fixed[i].binding; /* (confirm starts too) */
        }
    }
    if (binding == BINDING_NONE) {
        return text;
    }
    port_hint_binding_name(binding, style, name, sizeof(name));
    snprintf(line, sizeof(line), "PUSH [%s]", name);
    return line;
}

float port_hint_narrowing(float gaps, float width, float room) {
    float letters = width - gaps;
    float narrow;

    if (width <= room || letters <= 0.0f) {
        return 1.0f;
    }
    narrow = (room - gaps) / letters;
    return narrow < KEY_HINT_NARROWEST ? KEY_HINT_NARROWEST : narrow;
}

float port_hint_pair(float width, float other, float apart, float gap, float room, float *x) {
    float way = apart < 0.0f ? -1.0f : 1.0f; /* (the other's side) */
    float narrow, all;

    if (other <= 0.0f) {
        return port_hint_narrowing(0.0f, width, room);
    }
    if ((width + other) / 2.0f + gap <= apart * way) {
        return 1.0f;
    }
    narrow = port_hint_narrowing(gap, width + gap + other, room);
    all = narrow * (width + other) + gap;
    *x += apart / 2.0f - way * (all - narrow * width) / 2.0f;
    return narrow;
}
