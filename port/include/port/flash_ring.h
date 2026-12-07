/* The flash recorder's ring (port/include/port/flash_recorder.h, F8): how many pictures it keeps, and which slot is
   which. Pure arithmetic, no state of its own: tests/flash_ring_test.c checks it.

   The ring keeps the last pictures shown, each at the size the renderer read it back (640 x 448 in play: 1.1 MB),
   in slots as large as the largest picture seen so far. As many slots as the seconds asked for at the pictures a
   second the window shows, held to FLASH_RING_MOST_BYTES: past that the seconds are cut short, so a large picture
   (paraLLEl-GS's at a high scale) keeps fewer of them. Modelled on Holyland's flash_ring.h, which keeps its pictures
   on the GPU at a fixed height instead. */
#ifndef PORT_FLASH_RING_H
#define PORT_FLASH_RING_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FLASH_RING_MOST_BYTES (256ull << 20)
#define FLASH_RING_MOST_PICTURES 2048u
#define FLASH_RING_FEWEST_PICTURES 2u

/* The slots for the last `seconds` at pictures_hz a second (60 at least), each picture_bytes, in at most most_bytes:
   0 when seconds or picture_bytes is not above 0; else FLASH_RING_FEWEST_PICTURES at least (whatever most_bytes),
   FLASH_RING_MOST_PICTURES at most. */
uint32_t flash_ring_pictures(float seconds, int pictures_hz, uint64_t picture_bytes, uint64_t most_bytes);

/* Which slot holds what: `slots` of them, `count` filled, the newest in `newest` */
typedef struct {
    uint32_t slots;
    uint32_t count;
    uint32_t newest;
} FlashRingOrder;

/* An empty ring of that many slots */
FlashRingOrder flash_ring_order(uint32_t slots);
/* A picture added: its slot (the oldest's, once the ring is full); slots 0 gives 0 and changes nothing */
uint32_t flash_ring_push(FlashRingOrder *order);
/* The slot of the k-th picture kept, the oldest 0; k must be below count */
uint32_t flash_ring_slot(const FlashRingOrder *order, uint32_t k);

#ifdef __cplusplus
}
#endif

#endif
