/* The pick-up card (port/include/port/pickup_card.h; docs/EXTENDED_STATS.md, "The pick-up card") */
#include "port/pickup_card.h"

#include <stdio.h>
#include <string.h>

#include "port/input.h"
#include "port/language.h"
#include "port/platform.h"

#define REACH_FROM 5 /* of the hand's 15 game frames: the item is on its way up */
#define REACH_FULL 13
#define FADE_OUT 0.2f /* a game frame's part of the fade, once answered */
#define MAX_TESTS 8

static float alpha;
static struct {
    long long vblank;
    int item;
} tests[MAX_TESTS];
static int test_count;

static void add_row(PortCardRow *rows, int *count, int name, const char *value) {
    if (*count < PICKUP_CARD_ROWS) {
        rows[*count].name = name;
        snprintf(rows[*count].value, sizeof(rows[*count].value), "%s", value);
        ++*count;
    }
}

int port_pickup_card_rows(const PortCardItem *item, PortCardRow rows[PICKUP_CARD_ROWS]) {
    char value[PICKUP_CARD_VALUE];
    int count = 0;

    for (int i = 0; i < 8; i++) {
        if (item->stats[i] != 0) {
            snprintf(value, sizeof(value), "%d", item->stats[i]);
            add_row(rows, &count, STAT_TIP_STAMINA + i, value);
        }
    }
    for (int i = 0; i < 6; i++) {
        if (item->values[i] != 0) {
            snprintf(value, sizeof(value), "%d", item->values[i]);
            add_row(rows, &count, STAT_TIP_SLASH + i, value);
        }
    }
    if (item->max_durability > 0) { /* (an item picked up is whole: Inventory_Give) */
        snprintf(value, sizeof(value), "%d/%d", item->max_durability, item->max_durability);
        add_row(rows, &count, STAT_TIP_DURABILITY, value);
    }
    if (item->weight[0] != 0 && strcmp(item->weight, "0.0") != 0) {
        add_row(rows, &count, STAT_TIP_WEIGHT, item->weight);
    }
    if (item->rounds > 0 || (item->rounds == 0 && item->carried > 0)) {
        snprintf(value, sizeof(value), "%d (+%d)", item->carried, item->rounds);
        add_row(rows, &count, PICKUP_CARD_CARRIED, value);
    } else if (item->carried > 0) {
        snprintf(value, sizeof(value), "%d", item->carried);
        add_row(rows, &count, PICKUP_CARD_CARRIED, value);
    }
    return count;
}

const char *port_pickup_card_name(int name) {
    if (name == PICKUP_CARD_CARRIED) {
        return port_english() ? "Carried" : "所持数";
    }
    return port_stat_tips_name((PortStatTip)name);
}

float port_pickup_card_alpha(int reach, int back) {
    if (back > 0) {
        alpha = alpha > FADE_OUT + 0.01f ? alpha - FADE_OUT : 0.0f;
    } else if (reach > REACH_FROM) {
        const float step = 1.0f / (float)(REACH_FULL - REACH_FROM);

        alpha = alpha + step < 1.0f ? alpha + step : 1.0f;
    } else {
        alpha = 0.0f;
    }
    return alpha;
}

int port_pickup_card_on(void) {
    return port_options.pickup_card && (port_options.pickup_card_asked || !port_input_scripted());
}

int port_pickup_card_add_test(const char *arg) {
    long long vblank;
    int item, end = 0;

    if (test_count >= MAX_TESTS || sscanf(arg, "%lld:%d%n", &vblank, &item, &end) != 2 || arg[end] != 0 || item <= 0) {
        return 0;
    }
    tests[test_count].vblank = vblank;
    tests[test_count++].item = item;
    return 1;
}

int port_pickup_card_test(void) {
    for (int i = 0; i < test_count; i++) {
        if (tests[i].item != 0 && (long long)port_script_vblank() >= tests[i].vblank) {
            int item = tests[i].item;

            tests[i].item = 0;
            return item;
        }
    }
    return 0;
}
