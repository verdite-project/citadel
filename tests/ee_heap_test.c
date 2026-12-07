/* The game's heap (port/platform/ee_heap.c): alignment, first fit, reuse after free, and the sizes
   the game asks for at boot fitting as on the PS2. */
#include <stdio.h>
#include <stdlib.h>

#include "port/ee_heap.h"
#include "port/host.h"

static int failures;
#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
            failures++;                                                \
        }                                                              \
    } while (0)

int main(void) {
    port_memory_init();
    port_address_init();

    /* first fit, aligned, inside the heap's bounds */
    ee_heap_reset();
    {
        void *a = ee_memalign(0x40, 100);
        void *b = ee_malloc(16);
        void *c;

        CHECK(a != NULL && b != NULL);
        CHECK((EE_WORD(a) & 0x3F) == 0);
        CHECK(EE_WORD(a) >= EE_HEAP_START && EE_WORD(b) + 16 <= EE_HEAP_END);
        CHECK(EE_WORD(b) >= EE_WORD(a) + 100);
        ee_free(a);
        c = ee_malloc(64); /* the freed space before b is used again */
        CHECK(c == a);
        ee_free(b);
        ee_free(c);
        ee_free(NULL);
        CHECK(ee_heap_largest_free() == EE_HEAP_END - EE_HEAP_START);
    }

    /* boot: Iop_Reboot's probe of retail's free memory, then Mem_Init's heap and the BGM buffer */
    ee_heap_reset();
    {
        size_t free_size = 0x2000000 - (0x4BE180 + 0x100000 + 0x1000 + 0x1000) - 0x10;
        void *probe = ee_malloc(free_size);
        void *heap;
        void *bgm;

        CHECK(probe != NULL);
        ee_free(probe);
        heap = ee_memalign(0x80, free_size - 0x40000);
        bgm = ee_malloc(0x8040);
        CHECK(heap != NULL && bgm != NULL);
        CHECK(ee_memalign(8, EE_HEAP_END) == NULL);
    }

    /* a bad alignment is refused */
    ee_heap_reset();
    CHECK(ee_memalign(48, 16) == NULL);

    if (failures) {
        fprintf(stderr, "ee_heap_test: %d failed\n", failures);
        return 1;
    }
    puts("ee_heap_test: ok");
    return 0;
}
