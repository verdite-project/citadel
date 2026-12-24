/* Where a quick load is taken (port/platform/quick_load_rules.c): anywhere, and never cutting a memory card save
   short. */
#include <stdio.h>
#include <string.h>

#include "port/quick_load_rules.h"

static int failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static PortQuickLoadView view_of(PortStartPoint start, int exact_tried) {
    PortQuickLoadView view;

    memset(&view, 0, sizeof(view));
    view.start = start;
    view.exact_tried = exact_tried;
    return view;
}

/* An exact state is loaded at once wherever the game is, start point or not */
static void test_exact_anywhere(void) {
    PortQuickLoadView view = view_of(PORT_START_READY, 0);

    CHECK(port_quick_load_step(&view) == PORT_QUICK_LOAD_EXACT);
    view.movie = 1;
    CHECK(port_quick_load_step(&view) == PORT_QUICK_LOAD_EXACT);
    view.declined = 1;
    CHECK(port_quick_load_step(&view) == PORT_QUICK_LOAD_EXACT);
    view.start = PORT_START_NONE;
    CHECK(port_quick_load_step(&view) == PORT_QUICK_LOAD_EXACT);
}

/* The save image: the game's to take where it can; from the start point where it cannot */
static void test_image(void) {
    PortQuickLoadView view = view_of(PORT_START_READY, 1);

    CHECK(port_quick_load_step(&view) == PORT_QUICK_LOAD_ASK_GAME);
    view.unseen_vblanks = PORT_QUICK_UNSEEN_VBLANKS - 1;
    CHECK(port_quick_load_step(&view) == PORT_QUICK_LOAD_ASK_GAME);
    view.unseen_vblanks = PORT_QUICK_UNSEEN_VBLANKS; /* a loop of the game's own: a loading screen, the staff roll */
    CHECK(port_quick_load_step(&view) == PORT_QUICK_LOAD_FROM_START);
    view.unseen_vblanks = 0;
    view.declined = 1; /* a menu, an event, the death screen */
    CHECK(port_quick_load_step(&view) == PORT_QUICK_LOAD_FROM_START);
    view.declined = 0;
    view.movie = 1;
    CHECK(port_quick_load_step(&view) == PORT_QUICK_LOAD_FROM_START);
}

/* Without a start point the image waits for the game, never dropped */
static void test_no_start_point(void) {
    PortQuickLoadView view = view_of(PORT_START_NONE, 1);

    view.declined = 1;
    view.movie = 1;
    view.unseen_vblanks = 100000;
    CHECK(port_quick_load_step(&view) == PORT_QUICK_LOAD_ASK_GAME);
}

/* A memory card save holds every load back, then it goes on by itself; so does the program's start */
static void test_holds(void) {
    for (int exact_tried = 0; exact_tried < 2; exact_tried++) {
        PortQuickLoadView view = view_of(PORT_START_READY, exact_tried);

        view.declined = 1;
        view.card_writing = 1;
        view.unseen_vblanks = 1000;
        CHECK(port_quick_load_step(&view) == PORT_QUICK_LOAD_HOLD_CARD);
        view.start = PORT_START_COMING;
        CHECK(port_quick_load_step(&view) == PORT_QUICK_LOAD_HOLD_CARD);
        view.card_writing = 0;
        CHECK(port_quick_load_step(&view) == PORT_QUICK_LOAD_HOLD_START);
        view.start = PORT_START_READY;
        CHECK(port_quick_load_step(&view) == (exact_tried ? PORT_QUICK_LOAD_FROM_START : PORT_QUICK_LOAD_EXACT));
    }
}

int main(void) {
    test_exact_anywhere();
    test_image();
    test_no_start_point();
    test_holds();
    if (failures == 0) {
        printf("quick_load_rules: ok\n");
    }
    return failures != 0;
}
