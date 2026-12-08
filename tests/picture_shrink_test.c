/* port/platform/picture_shrink.c */
#include <stdio.h>

#include "port/picture_shrink.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

int main(void) {
    /* a 4x2 picture to 2x1: each 2x2 block averaged, per channel, rounded */
    const uint32_t in[8] = {0x00000000u, 0x00000004u, 0xFF0000FFu, 0xFF0000FFu,
                            0x00000001u, 0x00000002u, 0x00FF00FFu, 0x00FF00FDu};
    uint32_t out[8] = {0};

    CHECK(picture_shrink(in, 4, 2, 2, out));
    CHECK(out[0] == 0x00000002u);                              /* (0 + 4 + 1 + 2) / 4 = 1.75: 2 */
    CHECK(out[1] == ((0x80u << 24) | (0x80u << 16) | 0xFFu)); /* R (255 * 3 + 253) / 4 = 254.5: 255; B and A 127.5: 128 */
    CHECK(picture_shrink(in, 4, 2, 1, out));                   /* (k 1: as it is) */
    CHECK(out[0] == 0 && out[1] == 4 && out[7] == 0x00FF00FDu);
    CHECK(!picture_shrink(in, 4, 2, 3, out));
    CHECK(!picture_shrink(in, 4, 2, 0, out));
    if (failures != 0) {
        fprintf(stderr, "picture_shrink_test: %d failed\n", failures);
        return 1;
    }
    printf("picture_shrink_test: all passed\n");
    return 0;
}
