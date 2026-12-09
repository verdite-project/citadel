/* The game's C heap in game RAM (port/include/port/ee_heap.h): the blocks in use, sorted by address;
   free space is the gaps between them. */
#include <string.h>

#include "port/ee_heap.h"
#include "port/host.h"
#include "port/savestate.h"

#define MAX_BLOCKS 64

typedef struct {
    uint32_t start; /* EE address */
    uint32_t size;
} Block;

static Block blocks[MAX_BLOCKS];
static int block_count;

void ee_heap_reset(void) {
    block_count = 0;
}

static uint32_t align_up(uint32_t address, uint32_t align) {
    return (address + align - 1) & ~(align - 1);
}

/* The end of the gap before blocks[i] starts (blocks[i]'s start, or the heap's end after the last). */
static uint32_t gap_end(int i) {
    return i < block_count ? blocks[i].start : EE_HEAP_END;
}

static uint32_t gap_start(int i) {
    return i == 0 ? EE_HEAP_START : blocks[i - 1].start + blocks[i - 1].size;
}

void *ee_memalign(size_t align, size_t size) {
    uint32_t want;
    int i;

    if (align < 8) {
        align = 8;
    }
    if ((align & (align - 1)) != 0 || align > 0x100000 || size > EE_HEAP_END - EE_HEAP_START) {
        return NULL;
    }
    if (block_count == MAX_BLOCKS) {
        PORT_FATAL("the game's heap has more than %d blocks", MAX_BLOCKS);
    }
    want = (uint32_t)(size == 0 ? 1 : size);
    for (i = 0; i <= block_count; i++) {
        uint32_t start = align_up(gap_start(i), (uint32_t)align);

        if (start <= gap_end(i) && gap_end(i) - start >= want) {
            memmove(&blocks[i + 1], &blocks[i], (size_t)(block_count - i) * sizeof(Block));
            blocks[i].start = start;
            blocks[i].size = want;
            block_count++;
            return EE_RAM_AT(void *, start);
        }
    }
    return NULL;
}

void *ee_malloc(size_t size) {
    return ee_memalign(8, size);
}

void ee_free(void *block) {
    uint32_t start;
    int i;

    if (block == NULL) {
        return;
    }
    start = EE_WORD(block);
    for (i = 0; i < block_count; i++) {
        if (blocks[i].start == start) {
            memmove(&blocks[i], &blocks[i + 1], (size_t)(block_count - i - 1) * sizeof(Block));
            block_count--;
            return;
        }
    }
    PORT_FATAL("free of %#x, which the game's heap did not give", start);
}

size_t ee_heap_largest_free(void) {
    size_t largest = 0;
    int i;

    for (i = 0; i <= block_count; i++) {
        size_t gap = gap_end(i) - gap_start(i);

        if (gap > largest) {
            largest = gap;
        }
    }
    return largest;
}

/* (a save state) the blocks in use */
void port_ee_heap_state(PortStateIo *io) {
    PORT_STATE(io, blocks);
    PORT_STATE(io, block_count);
}
