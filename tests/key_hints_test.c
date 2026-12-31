/* port/platform/key_hints.c: the names of the player's keys and buttons in the game's help lines, from the bindings
   as they are, for each device; and how a long line narrows. */
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/controls.h"
#include "port/key_hints.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

/* the disc's lines, in its Shift-JIS */
#define O "\x81\x9B"
#define X "\x81\x7E"
#define T "\x81\xA2"
#define S "\x81\xA0"
#define L "\x81\xA9"
#define R "\x81\xA8"
#define C "\x81\x46"
#define SP "\x81\x40"
#define GAP SP SP

#define SHOP_LINE L R C "CHANGE" SP O C "OK" SP T C "GUIDE" SP S C "DATA" SP X C "QUIT"
#define GUIDE_LINE L R C "CHANGE" SP O C "OK" SP S C "DATA" SP T X C "QUIT"

static void shows(int line, const char *text, const char *want) {
    const char *got = port_hint_text(text);

    if (strcmp(got, want) != 0) {
        fprintf(stderr, "%s:%d: \"%s\", not \"%s\"\n", __FILE__, line, got, want);
        failures++;
    }
}
#define SHOWS(text, want) shows(__LINE__, text, want)

/* the last answer's part `i` is this text and this button */
static void test_part(int i, const char *answer, const char *text, unsigned button) {
    const PortHintPart *parts;
    int count = port_hint_parts(&parts);

    CHECK(i < count && parts[i].button == button && parts[i].to - parts[i].from == strlen(text) &&
          strncmp(answer + parts[i].from, text, strlen(text)) == 0);
}

static void test_parts(void) {
    const PortHintPart *parts;
    const char *answer = port_hint_text(SHOP_LINE);

    CHECK(port_hint_parts(&parts) == 5);
    test_part(0, answer, "[A/D] CHANGE", 0x20);
    test_part(1, answer, "[E] OK", 0x2000);
    test_part(4, answer, "[Tab] QUIT", 0x4000);
    port_hint_text("LOCATION");
    CHECK(port_hint_parts(&parts) == 0);
}

static void named(int line, const char *input, int style, const char *want) {
    char name[24];
    int binding;

    if (!port_controls_binding_parse(input, &binding)) {
        fprintf(stderr, "%s:%d: no input \"%s\"\n", __FILE__, line, input);
        failures++;
        return;
    }
    port_hint_binding_name(binding, style, name, sizeof(name));
    if (strcmp(name, want) != 0) {
        fprintf(stderr, "%s:%d: %s is \"%s\", not \"%s\"\n", __FILE__, line, input, name, want);
        failures++;
    }
}
#define NAMED(input, style, want) named(__LINE__, input, style, want)

static void bind(int action, int slot, const char *input) {
    int binding;

    CHECK(port_controls_binding_parse(input, &binding));
    port_controls_set_binding(action, slot, binding);
}

static void test_style(void) {
    /* no devices, or a pad script: the disc's symbols, the very text */
    CHECK(port_key_hints_style() == KEY_HINTS_SYMBOLS);
    CHECK(strcmp(port_hint_text(SHOP_LINE), SHOP_LINE) == 0);
    port_key_hints_live();
    CHECK(port_key_hints_style() == KEY_HINTS_KEYS); /* (at the start) */
    port_key_hints_used(KEY_HINTS_XBOX);
    CHECK(port_key_hints_style() == KEY_HINTS_XBOX);
    port_key_hints_used(KEY_HINTS_SYMBOLS); /* (no device) */
    CHECK(port_key_hints_style() == KEY_HINTS_XBOX);
    port_key_hints_used(KEY_HINTS_KEYS);
    CHECK(!port_key_hints_force("gamecube"));
}

/* the device last used, by SDL's events: a stick's drift and a nudged mouse are none */
static void test_device(void) {
    SDL_Event event;

    memset(&event, 0, sizeof(event));
    event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    event.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTX;
    event.gaxis.value = 9000;
    port_controls_note_device(&event);
    CHECK(port_key_hints_style() == KEY_HINTS_KEYS);
    event.gaxis.value = -30000;
    port_controls_note_device(&event);
    CHECK(port_key_hints_style() == KEY_HINTS_XBOX);
    memset(&event, 0, sizeof(event));
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.xrel = 3.0f;
    port_controls_note_device(&event);
    CHECK(port_key_hints_style() == KEY_HINTS_XBOX);
    event.motion.xrel = -40.0f;
    port_controls_note_device(&event);
    CHECK(port_key_hints_style() == KEY_HINTS_KEYS);
    memset(&event, 0, sizeof(event));
    event.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    port_controls_note_device(&event);
    CHECK(port_key_hints_style() == KEY_HINTS_XBOX);
    memset(&event, 0, sizeof(event));
    event.type = SDL_EVENT_KEY_DOWN;
    port_controls_note_device(&event);
    CHECK(port_key_hints_style() == KEY_HINTS_KEYS);
}

static void test_names(void) {
    NAMED("key:E", KEY_HINTS_KEYS, "E");
    NAMED("key:Tab", KEY_HINTS_KEYS, "Tab");
    NAMED("key:Left Shift", KEY_HINTS_KEYS, "L.Shift");
    NAMED("key:Backspace", KEY_HINTS_KEYS, "Bksp");
    NAMED("key:Return", KEY_HINTS_KEYS, "Enter");
    NAMED("key:Keypad 5", KEY_HINTS_KEYS, "Num5");
    NAMED("key:Keypad Enter", KEY_HINTS_KEYS, "NumEnt");
    NAMED("key:Left", KEY_HINTS_KEYS, L);
    NAMED("key:#", KEY_HINTS_KEYS, "##");
    NAMED("mouse:left", KEY_HINTS_KEYS, "LMB");
    NAMED("pad:a", KEY_HINTS_XBOX, "A");
    NAMED("pad:a", KEY_HINTS_PLAYSTATION, X);
    NAMED("pad:a", KEY_HINTS_NINTENDO, "B");
    NAMED("trigger:lefttrigger", KEY_HINTS_PLAYSTATION, "L2");
    NAMED("joy:12", KEY_HINTS_XBOX, "B12");
    /* no key's name is long */
    for (int code = 1; code < SDL_SCANCODE_COUNT; code++) {
        char name[24];

        port_hint_binding_name(BINDING_KEY | code, KEY_HINTS_KEYS, name, sizeof(name));
        CHECK(strlen(name) >= 1 && strlen(name) <= 8);
    }
}

static void test_lines(void) {
    port_controls_set(&(PortControls){0});
    PortControls defaults = port_controls_defaults();
    port_controls_set(&defaults);

    SHOWS(O C "OK" SP X C "QUIT", "[E] OK" GAP "[Tab] QUIT");
    SHOWS(SHOP_LINE, "[A/D] CHANGE" GAP "[E] OK" GAP "[Q] GUIDE" GAP "[F] DATA" GAP "[Tab] QUIT");
    test_parts();
    SHOWS(GUIDE_LINE, "[A/D] CHANGE" GAP "[E] OK" GAP "[F] DATA" GAP "[Q/Tab] QUIT");
    /* not a button: the multiplication sign, an arrow in a sentence, a two byte letter whose second is a symbol's */
    SHOWS(X " 12", X " 12");
    SHOWS("A" R "B", "A" R "B");
    CHECK(port_hint_text(NULL) == NULL);

    /* a rebinding shows at once; the second slot when the first is empty */
    bind(ACTION_INTERACT, 0, "key:Left Shift");
    SHOWS(O C "OK", "[L.Shift] OK");
    bind(ACTION_INTERACT, 0, "none");
    bind(ACTION_INTERACT, 1, "key:G");
    SHOWS(O C "OK", "[G] OK");
    /* no key at all: the fixed one */
    bind(ACTION_INTERACT, 1, "none");
    bind(ACTION_STATUS_MENU, 0, "none");
    bind(ACTION_STRAFE_LEFT, 0, "none");
    bind(ACTION_STRAFE_RIGHT, 0, "none");
    SHOWS(O C "OK" SP X C "QUIT", "[Enter] OK" GAP "[Esc] QUIT");
    SHOWS(L R C "CHANGE", "[" L R "] CHANGE");
    /* a key that does another thing in the menus is not named for this one: Escape goes back whatever has it */
    bind(ACTION_INTERACT, 0, "key:Escape");
    SHOWS(O C "OK", "[Enter] OK");
    /* the item guide has no fixed key: without one its hint is left out */
    bind(ACTION_ITEM_GUIDE, 0, "none");
    SHOWS(O C "OK" SP T C "GUIDE" SP S C "DATA", "[Enter] OK" GAP "[F] DATA");
    SHOWS(T X C "QUIT", "[Esc] QUIT");

    /* the title's */
    CHECK(strcmp(port_hint_push_start("PUSH START"), "PUSH [Enter]") == 0);
    bind(ACTION_USE_ITEM, 0, "key:R");
    CHECK(strcmp(port_hint_push_start("PUSH START"), "PUSH [R]") == 0);
    bind(ACTION_USE_ITEM, 0, "none");
    CHECK(strcmp(port_hint_push_start("PUSH START"), "PUSH [Enter]") == 0);

    /* a controller's */
    port_controls_set(&defaults);
    port_key_hints_used(KEY_HINTS_XBOX);
    SHOWS(SHOP_LINE, "[" L R "] CHANGE" GAP "[B] OK" GAP "[Y] GUIDE" GAP "[X] DATA" GAP "[A] QUIT");
    port_key_hints_used(KEY_HINTS_PLAYSTATION);
    SHOWS(O C "OK" SP X C "QUIT", "[" O "] OK" GAP "[" X "] QUIT");
    CHECK(strcmp(port_hint_push_start("PUSH START"), "PUSH [Options]") == 0);
    port_key_hints_used(KEY_HINTS_NINTENDO);
    SHOWS(O C "OK" SP X C "QUIT", "[A] OK" GAP "[B] QUIT");
    port_key_hints_used(KEY_HINTS_KEYS);
}

static void test_narrowing(void) {
    CHECK(port_hint_narrowing(40.0f, 300.0f, 590.0f) == 1.0f);
    CHECK(port_hint_narrowing(40.0f, 590.0f, 590.0f) == 1.0f);
    float narrow = port_hint_narrowing(40.0f, 640.0f, 590.0f);
    CHECK(fabsf(40.0f + 600.0f * narrow - 590.0f) < 0.01f); /* (the spacing does not narrow) */
    CHECK(port_hint_narrowing(40.0f, 4000.0f, 590.0f) == KEY_HINT_NARROWEST);
    CHECK(port_hint_narrowing(40.0f, 40.0f, 10.0f) == 1.0f); /* (no letters) */
}

static void test_pair(void) {
    float x = 238.0f, y = 358.0f;

    /* the symbols' own: they stand clear, where the disc has them */
    CHECK(port_hint_pair(50.0f, 90.0f, 120.0f, 20.0f, 290.0f, &x) == 1.0f && x == 238.0f);
    /* longer: side by side about the same point, the gap between them */
    CHECK(port_hint_pair(80.0f, 130.0f, 120.0f, 20.0f, 290.0f, &x) == 1.0f);
    CHECK(port_hint_pair(130.0f, 80.0f, -120.0f, 20.0f, 290.0f, &y) == 1.0f);
    CHECK(fabsf((y - 65.0f) - (x + 40.0f) - 20.0f) < 0.01f);
    CHECK(fabsf((x - 40.0f) + (y + 65.0f) - 2.0f * 298.0f) < 0.01f);
    /* too long for the box: both narrower, from edge to edge of the room */
    x = 238.0f, y = 358.0f;
    float narrow = port_hint_pair(150.0f, 200.0f, 120.0f, 20.0f, 290.0f, &x);
    CHECK(narrow < 1.0f && port_hint_pair(200.0f, 150.0f, -120.0f, 20.0f, 290.0f, &y) == narrow);
    CHECK(fabsf(x - 75.0f * narrow - (298.0f - 145.0f)) < 0.01f);
    CHECK(fabsf(y + 100.0f * narrow - (298.0f + 145.0f)) < 0.01f);
    /* alone */
    x = 298.0f;
    CHECK(port_hint_pair(100.0f, 0.0f, 0.0f, 20.0f, 290.0f, &x) == 1.0f && x == 298.0f);
}

int main(void) {
    test_style();
    test_device();
    test_names();
    test_lines();
    test_narrowing();
    test_pair();
    CHECK(port_key_hints_force("playstation") && port_key_hints_style() == KEY_HINTS_PLAYSTATION);
    if (failures != 0) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    printf("key_hints: ok\n");
    return 0;
}
