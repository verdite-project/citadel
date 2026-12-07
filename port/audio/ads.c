/* Sony's ADS streams (port/include/port/ads.h). The header, all little-endian: 0x00 "SShd", 0x04 its size (0x18), 0x08
   the kind (1: PCM16), 0x0C the rate, 0x10 the channels, 0x14 the interleave, 0x18 and 0x1C the loop start and end
   (-1: none); 0x20 "SSbd", 0x24 the data's size. */
#include <string.h>

#include "port/ads.h"

#define ADS_KIND_PCM16 1

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int ads_parse_header(const uint8_t *bytes, size_t size, AdsHeader *out) {
    uint32_t interleave;

    if (size < 0x28 || memcmp(bytes, "SShd", 4) != 0 || memcmp(bytes + 0x20, "SSbd", 4) != 0) {
        return 0;
    }
    if (le32(bytes + 0x08) != ADS_KIND_PCM16 || le32(bytes + 0x10) != 2) {
        return 0;
    }
    interleave = le32(bytes + 0x14);
    if (interleave == 0 || interleave > ADS_MAX_INTERLEAVE || interleave % 2 != 0) {
        return 0;
    }
    out->rate_hz = le32(bytes + 0x0C);
    out->interleave_bytes = interleave;
    out->data_bytes = le32(bytes + 0x24);
    return out->rate_hz != 0;
}

size_t ads_deinterleave(const uint8_t *pair, uint32_t interleave_bytes, int16_t *frames) {
    size_t count = interleave_bytes / 2;

    for (size_t i = 0; i < count; i++) {
        const uint8_t *left = pair + i * 2, *right = pair + interleave_bytes + i * 2;

        frames[i * 2] = (int16_t)(uint16_t)(left[0] | (left[1] << 8));
        frames[i * 2 + 1] = (int16_t)(uint16_t)(right[0] | (right[1] << 8));
    }
    return count;
}
