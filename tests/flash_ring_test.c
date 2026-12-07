/* The flash recorder's ring arithmetic (port/include/port/flash_ring.h). */
#include <stdio.h>

#include "port/flash_ring.h"

static int failures;

static void expect_u32(const char *what, uint32_t got, uint32_t want) {
    if (got != want) {
        fprintf(stderr, "FAIL %s: got %u, want %u\n", what, got, want);
        failures++;
    }
}

static void test_pictures(void) {
    const uint64_t picture = 640ull * 448 * 4;

    expect_u32("off", flash_ring_pictures(0.0f, 60, picture, FLASH_RING_MOST_BYTES), 0);
    expect_u32("no picture yet", flash_ring_pictures(2.0f, 60, 0, FLASH_RING_MOST_BYTES), 0);
    expect_u32("2 s at 60", flash_ring_pictures(2.0f, 60, picture, FLASH_RING_MOST_BYTES), 120);
    expect_u32("under 60 counts as 60", flash_ring_pictures(1.0f, 30, picture, FLASH_RING_MOST_BYTES), 60);
    expect_u32("a part of a picture rounds up", flash_ring_pictures(0.01f, 60, picture, FLASH_RING_MOST_BYTES), 2);
    /* 30 s of 1.1 MB pictures is 2 GB: held to 256 MB, 234 pictures */
    expect_u32("held to the bytes", flash_ring_pictures(30.0f, 60, picture, FLASH_RING_MOST_BYTES),
               (uint32_t)(FLASH_RING_MOST_BYTES / picture));
    expect_u32("two at least", flash_ring_pictures(2.0f, 60, 2048ull * 2048 * 4, 1u << 20), 2);
    expect_u32("held to the most pictures", flash_ring_pictures(30.0f, 240, 16, FLASH_RING_MOST_BYTES),
               FLASH_RING_MOST_PICTURES);
}

static void test_order(void) {
    FlashRingOrder empty = flash_ring_order(0), order = flash_ring_order(3);
    uint32_t pushed[5];

    expect_u32("no slots: push gives 0", flash_ring_push(&empty), 0);
    expect_u32("no slots: count stays 0", empty.count, 0);
    for (int i = 0; i < 5; i++) {
        pushed[i] = flash_ring_push(&order);
    }
    expect_u32("first slot", pushed[0], 0);
    expect_u32("second slot", pushed[1], 1);
    expect_u32("wraps to the oldest", pushed[3], 0);
    expect_u32("count held to the slots", order.count, 3);
    /* pictures 2, 3, 4 are kept, in slots 2, 0, 1 */
    expect_u32("oldest kept", flash_ring_slot(&order, 0), pushed[2]);
    expect_u32("middle", flash_ring_slot(&order, 1), pushed[3]);
    expect_u32("newest", flash_ring_slot(&order, 2), pushed[4]);

    order = flash_ring_order(4);
    flash_ring_push(&order);
    flash_ring_push(&order);
    expect_u32("part full: oldest", flash_ring_slot(&order, 0), 0);
    expect_u32("part full: newest", flash_ring_slot(&order, 1), 1);
}

int main(void) {
    test_pictures();
    test_order();
    if (failures == 0) {
        printf("flash_ring_test: all passed\n");
    }
    return failures != 0;
}
