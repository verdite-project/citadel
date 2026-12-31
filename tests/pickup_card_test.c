/* port/platform/pickup_card.c: an item's rows, the card's fade, and when it is on. */
#include <stdio.h>
#include <string.h>

#include "port/input.h"
#include "port/pickup_card.h"
#include "port/platform.h"

PortOptions port_options;
static int scripted;
static uint64_t vblank;

int port_english(void) {
    return port_options.english;
}

int port_input_scripted(void) {
    return scripted;
}

uint64_t port_script_vblank(void) {
    return vblank;
}

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static int is_row(const PortCardRow *row, const char *name, const char *value) {
    return strcmp(port_pickup_card_name(row->name), name) == 0 && strcmp(row->value, value) == 0;
}

static void test_rows(void) {
    static const PortCardItem weapon = {{0}, {12, 0, 7, 0, 0, 0}, 21, "1.1", 0, -1};
    static const PortCardItem armour = {{5, 0, 0, -2, 0, 0, 0, 3}, {0, 4, 0, 0, 0, 0}, 8, "0.2", 0, -1};
    static const PortCardItem potion = {{0}, {0}, 0, "0.0", 3, -1}, first = {{0}, {0}, 0, "", 0, -1};
    static const PortCardItem ammo = {{0}, {0}, 0, "10.5", 2, 14}, no_loose = {{0}, {0}, 0, "0.0", 2, 0};
    PortCardItem all = {{1, 1, 1, 1, 1, 1, 1, 1}, {1, 1, 1, 1, 1, 1}, 255, "6553.5", 99, 255};
    PortCardRow rows[PICKUP_CARD_ROWS];

    port_options.english = 1;
    CHECK(port_pickup_card_rows(&weapon, rows) == 4);
    CHECK(is_row(&rows[0], "Slash", "12") && is_row(&rows[1], "Pierce", "7"));
    CHECK(is_row(&rows[2], "Durability", "21/21") && is_row(&rows[3], "Weight", "1.1"));
    CHECK(port_pickup_card_rows(&armour, rows) == 6);
    CHECK(is_row(&rows[0], "Stamina", "5") && is_row(&rows[1], "Dexterity", "-2") && is_row(&rows[2], "Mind", "3"));
    CHECK(is_row(&rows[3], "Break", "4") && is_row(&rows[5], "Weight", "0.2"));
    CHECK(port_pickup_card_rows(&potion, rows) == 1 && is_row(&rows[0], "Carried", "3"));
    CHECK(port_pickup_card_rows(&first, rows) == 0);
    CHECK(port_pickup_card_rows(&ammo, rows) == 2);
    CHECK(is_row(&rows[0], "Weight", "10.5") && is_row(&rows[1], "Carried", "2 (+14)"));
    CHECK(port_pickup_card_rows(&no_loose, rows) == 1 && is_row(&rows[0], "Carried", "2 (+0)"));
    CHECK(port_pickup_card_rows(&all, rows) == 17 && rows[16].name == PICKUP_CARD_CARRIED);
    port_options.english = 0;
    CHECK(is_row(&rows[8], "断 Slash", "1") && is_row(&rows[16], "所持数", "99 (+255)"));
}

static void test_fade(void) {
    float last = 0.0f, now = 0.0f;

    CHECK(port_pickup_card_alpha(0, 0) == 0.0f);
    CHECK(port_pickup_card_alpha(1, 0) == 0.0f && port_pickup_card_alpha(5, 0) == 0.0f); /* (still on the floor) */
    for (int reach = 6; reach < 14; reach++) {
        now = port_pickup_card_alpha(reach, 0);
        CHECK(now > last);
        last = now;
    }
    CHECK(now == 1.0f && port_pickup_card_alpha(15, 0) == 1.0f);
    for (int back = 1; back <= 5; back++) {
        now = port_pickup_card_alpha(0, back);
        CHECK(now < last);
        last = now;
    }
    CHECK(now == 0.0f && port_pickup_card_alpha(0, 15) == 0.0f);
    /* answered half way: it goes from there; nothing held any more: gone at once */
    port_pickup_card_alpha(0, 0);
    port_pickup_card_alpha(6, 0);
    last = port_pickup_card_alpha(7, 0);
    CHECK(port_pickup_card_alpha(0, 1) < last);
    port_pickup_card_alpha(15, 0);
    CHECK(port_pickup_card_alpha(0, 0) == 0.0f);
    /* a state loaded with an item held up: it fades in */
    CHECK(port_pickup_card_alpha(15, 0) < 0.5f);
}

static void test_on(void) {
    port_options.pickup_card = 1;
    CHECK(port_pickup_card_on());
    scripted = 1;
    CHECK(!port_pickup_card_on());
    port_options.pickup_card_asked = 1;
    CHECK(port_pickup_card_on());
    port_options.pickup_card = 0;
    CHECK(!port_pickup_card_on());
    CHECK(!port_pickup_card_add_test("800") && !port_pickup_card_add_test("800:0") &&
          !port_pickup_card_add_test("800:5x"));
    CHECK(port_pickup_card_add_test("800:5"));
    vblank = 799;
    CHECK(port_pickup_card_test() == 0);
    vblank = 801;
    CHECK(port_pickup_card_test() == 5 && port_pickup_card_test() == 0);
}

int main(void) {
    test_rows();
    test_fade();
    test_on();
    return failures != 0;
}
