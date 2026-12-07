/* The flash recorder's ring arithmetic (port/include/port/flash_ring.h). */
#include <math.h>

#include "port/flash_ring.h"

uint32_t flash_ring_pictures(float seconds, int pictures_hz, uint64_t picture_bytes, uint64_t most_bytes) {
    double asked;
    uint64_t fit;
    uint32_t pictures;

    if (!(seconds > 0.0f) || picture_bytes == 0) {
        return 0;
    }
    asked = ceil((double)seconds * (double)(pictures_hz < 60 ? 60 : pictures_hz));
    pictures = asked > (double)FLASH_RING_MOST_PICTURES ? FLASH_RING_MOST_PICTURES : (uint32_t)asked;
    fit = most_bytes / picture_bytes;
    if (fit < pictures) {
        pictures = (uint32_t)fit; /* (the seconds cut short) */
    }
    return pictures < FLASH_RING_FEWEST_PICTURES ? FLASH_RING_FEWEST_PICTURES : pictures;
}

FlashRingOrder flash_ring_order(uint32_t slots) {
    FlashRingOrder order = {slots, 0, slots > 0 ? slots - 1 : 0};
    return order;
}

uint32_t flash_ring_push(FlashRingOrder *order) {
    if (order->slots == 0) {
        return 0;
    }
    order->newest = (order->newest + 1) % order->slots;
    if (order->count < order->slots) {
        order->count++;
    }
    return order->newest;
}

uint32_t flash_ring_slot(const FlashRingOrder *order, uint32_t k) {
    /* the oldest is count - 1 behind the newest */
    return (order->newest + order->slots - (order->count - 1 - k) % order->slots) % order->slots;
}
