/* port/include/port/picture_shrink.h */
#include "port/picture_shrink.h"

#include <stddef.h>

int picture_shrink(const uint32_t *rgba, uint32_t width, uint32_t height, uint32_t k, uint32_t *out) {
    uint32_t ow, oh, n;

    if (k == 0 || width % k != 0 || height % k != 0) {
        return 0;
    }
    ow = width / k;
    oh = height / k;
    n = k * k;
    for (uint32_t y = 0; y < oh; y++) {
        for (uint32_t x = 0; x < ow; x++) {
            uint32_t sum[4] = {0, 0, 0, 0}, pixel = 0;
            for (uint32_t dy = 0; dy < k; dy++) {
                const uint32_t *row = rgba + (size_t)(y * k + dy) * width + (size_t)x * k;
                for (uint32_t dx = 0; dx < k; dx++) {
                    for (int c = 0; c < 4; c++) {
                        sum[c] += (row[dx] >> (8 * c)) & 0xFFu;
                    }
                }
            }
            for (int c = 0; c < 4; c++) {
                pixel |= ((sum[c] + n / 2) / n) << (8 * c);
            }
            out[(size_t)y * ow + x] = pixel;
        }
    }
    return 1;
}
