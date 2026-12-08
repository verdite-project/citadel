/* port/platform/vblank_list.c: --dump-at's lists */
#include <stdio.h>

#include "port/vblank_list.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

int main(void) {
    CHECK(vblank_list_valid("200"));
    CHECK(vblank_list_valid("200,500,990-1010"));
    CHECK(!vblank_list_valid(""));
    CHECK(!vblank_list_valid(NULL));
    CHECK(!vblank_list_valid("200,"));
    CHECK(!vblank_list_valid(",200"));
    CHECK(!vblank_list_valid("20x"));
    CHECK(!vblank_list_valid("10-5"));
    CHECK(!vblank_list_valid("10-"));
    CHECK(!vblank_list_valid("-5"));
    CHECK(!vblank_list_valid("99999999999999999999999"));

    CHECK(vblank_list_has("200,500,990-1010", 200));
    CHECK(vblank_list_has("200,500,990-1010", 500));
    CHECK(vblank_list_has("200,500,990-1010", 990));
    CHECK(vblank_list_has("200,500,990-1010", 1000));
    CHECK(vblank_list_has("200,500,990-1010", 1010));
    CHECK(!vblank_list_has("200,500,990-1010", 1011));
    CHECK(!vblank_list_has("200,500,990-1010", 201));
    CHECK(!vblank_list_has("200,x", 200)); /* (not a list: nothing in it) */
    if (failures != 0) {
        fprintf(stderr, "vblank_list_test: %d failed\n", failures);
        return 1;
    }
    printf("vblank_list_test: all passed\n");
    return 0;
}
