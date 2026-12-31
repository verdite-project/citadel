/* port/platform/menu_mouse.c: what is under the pointer in each layout, what a click and a hover do, the wheel's
   queue, and a list held still. */
#include <math.h>
#include <stdio.h>

#include "port/menu_mouse.h"
#include "port/widescreen.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

#define CIRCLE 0x2000u
#define LEFT 0x80u
#define LIST 0 /* a rolling list */
#define SCREEN 20

static int near_to(float a, float b) {
    return fabsf(a - b) < 0.1f;
}

/* two rows, an arrow on the first, a slider, a button; the rows moving or still */
static void draw(int live) {
    static const float row0[4] = {100, 100, 300, 120}, row1[4] = {100, 120, 300, 140};
    static const float arrow[4] = {250, 100, 270, 120}, slider[4] = {100, 200, 200, 220}, help[4] = {400, 400, 500, 420};

    port_menu_mouse_draw_begin(4, 3);
    port_menu_mouse_button(LEFT, 1, PORT_WIDESCREEN_2D, arrow); /* (drawn before its row: still on it) */
    port_menu_mouse_entry(LIST, 0, PORT_WIDESCREEN_2D, row0, live);
    port_menu_mouse_entry(LIST, 1, PORT_WIDESCREEN_2D, row1, live);
    port_menu_mouse_slider(2, PORT_WIDESCREEN_2D, slider);
    port_menu_mouse_button(CIRCLE, 0, PORT_WIDESCREEN_2D, help);
    port_menu_mouse_draw_end();
}

static unsigned frame(void) {
    return port_menu_mouse_frame(SCREEN, 1, 1, 0);
}

static void fresh(void) {
    port_menu_mouse_away();
    port_menu_mouse_enable(0);
    port_menu_mouse_enable(1);
    port_menu_mouse_frame(-1, 0, 0, 0);
    frame();
    draw(1);
}

static int pick(int cursor, int *confirm) {
    return port_menu_mouse_pick(LIST, cursor, confirm);
}

static void test_layout(void) {
    /* 4:3: as the PS2 has it, whatever the part */
    CHECK(near_to(port_menu_mouse_picture_x(4, 3, PORT_WIDESCREEN_MENU_LEFT, 100), 100));
    CHECK(near_to(port_menu_mouse_picture_x(4, 3, PORT_WIDESCREEN_2D, 600), 600));
    /* 16:9: three quarters as wide, in the middle or against a side */
    CHECK(near_to(port_menu_mouse_picture_x(16, 9, PORT_WIDESCREEN_2D, 0), 80));
    CHECK(near_to(port_menu_mouse_picture_x(16, 9, PORT_WIDESCREEN_MENU_CENTRE, 320), 320));
    CHECK(near_to(port_menu_mouse_picture_x(16, 9, PORT_WIDESCREEN_MENU_LEFT, 100), 75));
    CHECK(near_to(port_menu_mouse_picture_x(16, 9, PORT_WIDESCREEN_MENU_RIGHT, 640), 640));
    CHECK(near_to(port_menu_mouse_picture_x(16, 9, PORT_WIDESCREEN_MENU_RIGHT, 400), 460));
    /* 32:9: the sides are 21:9's, not the picture's; the vines go to its edge */
    CHECK(port_menu_mouse_picture_x(32, 9, PORT_WIDESCREEN_MENU_LEFT, 0) > 100);
    CHECK(port_menu_mouse_picture_x(32, 9, PORT_WIDESCREEN_MENU_RIGHT, 640) < 540);
    CHECK(near_to(port_menu_mouse_picture_x(32, 9, PORT_WIDESCREEN_MENU_LEFT_EDGE, 0), 0));
}

static void test_hover(void) {
    int confirm;

    fresh();
    port_menu_mouse_moved(150, 130);
    CHECK(frame() == 0);
    CHECK(pick(0, &confirm) == 1 && !confirm);
    CHECK(pick(1, &confirm) == -1 && !confirm); /* (there) */
    /* still, the pointer leaves the cursor to the keys */
    frame();
    CHECK(pick(0, &confirm) == -1);
    port_menu_mouse_moved(150, 130);
    frame();
    CHECK(pick(0, &confirm) == -1);
    /* a move over a list that rolls is taken once it stands, unless a key came first */
    draw(0);
    port_menu_mouse_moved(150, 110);
    frame();
    CHECK(pick(1, &confirm) == -1);
    draw(1);
    frame();
    CHECK(pick(1, &confirm) == 0);
    draw(0);
    port_menu_mouse_moved(150, 131);
    frame();
    port_menu_mouse_frame(SCREEN, 1, 1, 1);
    draw(1);
    frame();
    CHECK(pick(0, &confirm) == -1);
}

static void test_click(void) {
    int confirm;

    /* down moves, up confirms, once the cursor is there */
    fresh();
    port_menu_mouse_left(1, 150, 130);
    CHECK(frame() == 0);
    CHECK(pick(0, &confirm) == 1 && !confirm);
    CHECK(pick(1, &confirm) == -1 && !confirm);
    port_menu_mouse_left(0, 150, 131);
    frame();
    CHECK(pick(1, &confirm) == -1 && confirm);
    CHECK(pick(1, &confirm) == -1 && !confirm);
    /* both in one frame: the cursor first */
    port_menu_mouse_left(1, 150, 110);
    port_menu_mouse_left(0, 150, 110);
    frame();
    CHECK(pick(1, &confirm) == 0 && !confirm);
    CHECK(pick(0, &confirm) == -1 && confirm);
    /* let go on another entry, or on none */
    port_menu_mouse_left(1, 150, 110);
    frame();
    port_menu_mouse_left(0, 150, 130);
    frame();
    pick(0, &confirm);
    CHECK(!confirm);
    port_menu_mouse_left(1, 20, 20);
    port_menu_mouse_left(0, 20, 20);
    CHECK(frame() == 0);
    CHECK(pick(0, &confirm) == -1 && !confirm);
    /* on a row that moves: nothing */
    draw(0);
    port_menu_mouse_left(1, 150, 130);
    port_menu_mouse_left(0, 150, 130);
    CHECK(frame() == 0);
    CHECK(pick(0, &confirm) == -1 && !confirm);
    /* held from before the menu took input, or from another screen */
    fresh();
    port_menu_mouse_left(1, 150, 130);
    port_menu_mouse_frame(SCREEN, 0, 1, 0);
    port_menu_mouse_left(0, 150, 130);
    frame();
    CHECK(pick(1, &confirm) == -1 && !confirm);
    port_menu_mouse_left(1, 150, 130);
    frame();
    port_menu_mouse_frame(SCREEN + 1, 1, 1, 0);
    port_menu_mouse_left(0, 150, 130);
    port_menu_mouse_frame(SCREEN + 1, 1, 1, 0);
    CHECK(pick(1, &confirm) == -1 && !confirm);
    /* another list's entries are not this one's */
    fresh();
    port_menu_mouse_left(1, 150, 130);
    port_menu_mouse_left(0, 150, 130);
    frame();
    CHECK(port_menu_mouse_pick(5, 0, &confirm) == -1 && !confirm);
    CHECK(port_menu_mouse_click(5) == -1);
    CHECK(port_menu_mouse_click(LIST) == 1 && port_menu_mouse_click(LIST) == -1);
}

static void test_buttons(void) {
    float along;
    int presses = 0;

    /* an arrow presses at once, then again while it is held under the pointer */
    fresh();
    port_menu_mouse_left(1, 260, 110);
    CHECK(frame() == LEFT);
    for (int i = 0; i < 60; i++) {
        presses += frame() == LEFT;
    }
    CHECK(presses >= 8 && presses <= 12);
    port_menu_mouse_moved(10, 10);
    CHECK(frame() == 0 && frame() == 0 && frame() == 0 && frame() == 0);
    port_menu_mouse_left(0, 10, 10);
    CHECK(frame() == 0);
    /* a button where it is let go */
    port_menu_mouse_left(1, 450, 410);
    CHECK(frame() == 0);
    port_menu_mouse_left(0, 450, 410);
    CHECK(frame() == CIRCLE && frame() == 0);
    /* a slider follows the pointer, off it too, until let go */
    CHECK(port_menu_mouse_drag(&along) == -1);
    port_menu_mouse_left(1, 125, 210);
    frame();
    CHECK(port_menu_mouse_drag(&along) == 2 && near_to(along, 0.25f));
    port_menu_mouse_moved(900, 10);
    frame();
    CHECK(port_menu_mouse_drag(&along) == 2 && near_to(along, 1.0f));
    port_menu_mouse_left(0, 900, 10);
    frame();
    CHECK(port_menu_mouse_drag(&along) == -1);
}

static void test_wheel(void) {
    fresh();
    /* every notch, one at a time; turned back, those waiting are dropped */
    CHECK(port_menu_mouse_turned(3, 10000, 1) == 1);
    CHECK(port_menu_mouse_turned(2, 10050, 1) == 1);
    CHECK(port_menu_mouse_wheel() == 1 && port_menu_mouse_wheel() == 1);
    CHECK(port_menu_mouse_turned(-1, 10100, 1) == 1);
    CHECK(port_menu_mouse_wheel() == -1 && port_menu_mouse_wheel() == 0);
    /* in play the notch is play's, and so is the rest of its spin: none of it acts in a menu it opened into */
    CHECK(port_menu_mouse_turned(1, 20000, 0) == 0);
    CHECK(port_menu_mouse_turned(1, 20150, 1) == 1 && port_menu_mouse_turned(1, 20300, 1) == 1);
    CHECK(port_menu_mouse_wheel() == 0);
    CHECK(port_menu_mouse_turned(1, 20600, 1) == 1 && port_menu_mouse_wheel() == 1);
    /* and the menu's spin is no attack once it closes */
    CHECK(port_menu_mouse_turned(1, 20700, 0) == 1 && port_menu_mouse_turned(1, 20800, 0) == 1);
    CHECK(port_menu_mouse_turned(1, 21100, 0) == 0);
    /* waiting as the screen changes: dropped */
    port_menu_mouse_turned(4, 30000, 1);
    port_menu_mouse_frame(SCREEN + 1, 1, 1, 0);
    CHECK(port_menu_mouse_wheel() == 0);
    /* or on a screen that scrolls nothing */
    frame();
    port_menu_mouse_turned(4, 40000, 1);
    for (int i = 0; i < 40; i++) {
        frame();
    }
    CHECK(port_menu_mouse_wheel() == 0);
}

static void test_hold(void) {
    fresh();
    CHECK(port_menu_mouse_centre(LIST, 2) == 2 && port_menu_mouse_held(LIST) == -1);
    port_menu_mouse_hold(LIST, 2, 4, 2);
    CHECK(port_menu_mouse_centre(LIST, 2) == 2 && port_menu_mouse_held(LIST) == 4); /* (not moved yet) */
    CHECK(port_menu_mouse_centre(LIST, 4) == 2);
    CHECK(port_menu_mouse_centre(LIST, 5) == 5 && port_menu_mouse_held(LIST) == -1); /* (a key's) */
    port_menu_mouse_hold(LIST, 2, 4, 2);
    port_menu_mouse_centre(LIST, 4);
    CHECK(port_menu_mouse_centre(LIST, 2) == 2 && port_menu_mouse_held(LIST) == -1);
}

static void test_off(void) {
    int confirm;

    fresh();
    CHECK(port_menu_mouse_takes_left());
    port_menu_mouse_frame(SCREEN, 1, 0, 0); /* a screen with nothing to pick */
    CHECK(!port_menu_mouse_takes_left());
    port_menu_mouse_enable(0);
    port_menu_mouse_moved(150, 130);
    port_menu_mouse_left(1, 150, 130);
    port_menu_mouse_left(0, 150, 130);
    CHECK(frame() == 0 && pick(0, &confirm) == -1 && !confirm);
    CHECK(!port_menu_mouse_takes_left());
    CHECK(port_menu_mouse_turned(1, 50000, 1) == 0 && port_menu_mouse_wheel() == 0);
}

int main(void) {
    test_layout();
    test_hover();
    test_click();
    test_buttons();
    test_wheel();
    test_hold();
    test_off();
    if (failures != 0) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    printf("menu_mouse: ok\n");
    return 0;
}
