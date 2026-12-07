/* EE addresses (port/platform/ee_address.c): game RAM, the scratchpad and the program's globals each
   map to a 32-bit word and back; a pointer outside all three has none. */
#include <stdio.h>
#include <stdlib.h>

#include "port/host.h"

static int failures;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond);               \
            failures++;                                                                            \
        }                                                                                          \
    } while (0)

static int a_global[4] = {1, 2, 3, 4};
static const char a_constant[] = "STAM";

static void test_game_ram(void) {
    EEWord word;

    CHECK(ee_word_try(ee_ram + 0x209700, &word) && word == 0x209700);
    CHECK(EE_PTR(unsigned char *, 0x209700) == ee_ram + 0x209700);
    CHECK(ee_word_try(ee_ram + EE_RAM_SIZE - 1, &word) && word == EE_RAM_SIZE - 1);
    CHECK(EE_RAM_AT(unsigned char *, 0x100) == ee_ram + 0x100);
}

static void test_null(void) {
    EEWord word = 123;

    CHECK(ee_word_try(NULL, &word) && word == 0);
    CHECK(EE_PTR(void *, 0) == NULL);
}

static void test_scratchpad(void) {
    EEWord word;

    CHECK(ee_word_try(ee_scratchpad + 0x40, &word) && word == EE_SCRATCHPAD_ADDRESS + 0x40);
    CHECK(EE_PTR(unsigned char *, EE_SCRATCHPAD_ADDRESS + 0x40) == ee_scratchpad + 0x40);
}

static void test_globals(void) {
    EEWord word;

    CHECK(ee_word_try(&a_global[2], &word));
    CHECK(word >= 0x40000000u);
    CHECK(EE_PTR(int *, word) == &a_global[2]);
    CHECK(ee_word_try(a_constant, &word) && EE_PTR(const char *, word) == a_constant);
    CHECK(ee_word_try(&a_global[2], &word) && ee_bytes_from(word) >= sizeof(a_global) - 2 * sizeof(a_global[0]));
}

static void test_bytes_from(void) {
    CHECK(ee_bytes_from(0) == EE_RAM_SIZE);
    CHECK(ee_bytes_from(EE_RAM_SIZE - 16) == 16);
    CHECK(ee_bytes_from(EE_SCRATCHPAD_ADDRESS + 0x3FF0) == 0x10);
    CHECK(ee_bytes_from(0x3FFFFFF0u) == 0); /* handed out to nothing */
}

static void test_outside(void) {
    EEWord word;
    int on_stack = 0;
    void *heap = malloc(16);

    CHECK(!ee_word_try(&on_stack, &word));
    CHECK(!ee_word_try(heap, &word));
    CHECK(ee_static_ptr_try(0x3FFFFFF0u) == NULL);
    free(heap);
}

int main(void) {
    port_memory_init();
    port_address_init();
    test_game_ram();
    test_null();
    test_scratchpad();
    test_globals();
    test_outside();
    test_bytes_from();
    if (failures) {
        fprintf(stderr, "ee_address_test: %d failed\n", failures);
        return 1;
    }
    puts("ee_address_test: ok");
    return 0;
}
