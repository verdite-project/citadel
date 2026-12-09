/* Extended stats' hits (port/platform/stats.c): the ring keeps the newest 64, oldest first; the hits since a vblank,
   the newest `most` of them; the creature last hit within a time, taken hits passed over; the switch and the panel. */
#include <stdio.h>

#include "port/platform.h"
#include "port/stats.h"

PortOptions port_options;

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static void add(int kind, int amount, uint64_t vblank, unsigned target) {
    PortStatsHit hit = {kind, amount, 100 - amount, 100, 0, vblank, target};
    port_stats_hit_add(&hit);
}

int main(void) {
    PortStatsHit out[PORT_STATS_HITS_KEPT + 8];

    /* empty */
    CHECK(port_stats_hits(out, 8, 0) == 0);
    CHECK(port_stats_target(out, 100, 600) == 0);
    port_stats_hit_add(NULL);
    CHECK(port_stats_hits(out, 8, 0) == 0);

    /* a few: since a vblank, oldest first; the newest `most` */
    add(PORT_STATS_HIT_DEALT, 10, 100, 7);
    add(PORT_STATS_HIT_TAKEN, 4, 110, 0);
    add(PORT_STATS_HIT_DEALT, 12, 120, 7);
    CHECK(port_stats_hits(out, 8, 0) == 3);
    CHECK(out[0].amount == 10 && out[2].amount == 12);
    CHECK(port_stats_hits(out, 8, 110) == 2);
    CHECK(out[0].kind == PORT_STATS_HIT_TAKEN);
    CHECK(port_stats_hits(out, 1, 0) == 1);
    CHECK(out[0].amount == 12);
    CHECK(port_stats_hits(out, 8, 121) == 0);
    CHECK(port_stats_hits(NULL, 8, 0) == 0);
    CHECK(port_stats_hits(out, 0, 0) == 0);

    /* the target: the newest dealt, within the time; a taken hit after it is passed over */
    add(PORT_STATS_HIT_TAKEN, 3, 130, 0);
    CHECK(port_stats_target(out, 140, 600) == 1);
    CHECK(out[0].amount == 12 && out[0].target == 7);
    CHECK(port_stats_target(out, 2000, 600) == 0);
    CHECK(port_stats_target(NULL, 140, 600) == 1);

    /* past the ring's size: the newest 64 kept */
    for (int i = 0; i < 100; i++) {
        add(PORT_STATS_HIT_DEALT, i, 1000 + (uint64_t)i, 9);
    }
    CHECK(port_stats_hits(out, PORT_STATS_HITS_KEPT + 8, 0) == PORT_STATS_HITS_KEPT);
    CHECK(out[0].amount == 36 && out[PORT_STATS_HITS_KEPT - 1].amount == 99);

    /* forgotten */
    port_stats_hits_clear();
    CHECK(port_stats_hits(out, 8, 0) == 0);

    /* the switch and the panel */
    port_stats_toggle_panel();
    CHECK(!port_stats_panel_open()); /* (off: no panel) */
    port_stats_set_on(1);
    port_stats_toggle_panel();
    CHECK(port_stats_panel_open());
    port_stats_set_on(0);
    CHECK(!port_stats_panel_open());
    port_stats_set_on(1);
    CHECK(!port_stats_panel_open()); /* (turned off: closed, and stays so) */

    if (failures != 0) {
        printf("stats: %d failed\n", failures);
        return 1;
    }
    printf("stats: all passed\n");
    return 0;
}
