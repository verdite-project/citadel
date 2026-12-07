/* ADS streams (port/audio/ads.c): headers taken and refused, and a block pair de-interleaved. */
#include <stdio.h>
#include <string.h>

#include "port/ads.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* the header of the disc's STA_TI.ADX, with its data size */
static void header(uint8_t *h, uint32_t kind, uint32_t channels, uint32_t interleave) {
    memset(h, 0, 0x28);
    memcpy(h, "SShd", 4);
    put32(h + 0x04, 0x18);
    put32(h + 0x08, kind);
    put32(h + 0x0C, 48000);
    put32(h + 0x10, channels);
    put32(h + 0x14, interleave);
    put32(h + 0x18, 0xFFFFFFFFu);
    put32(h + 0x1C, 0xFFFFFFFFu);
    memcpy(h + 0x20, "SSbd", 4);
    put32(h + 0x24, 0x015C5800u);
}

int main(void) {
    uint8_t h[0x28];
    AdsHeader ads;

    header(h, 1, 2, 0x200);
    CHECK(ads_parse_header(h, sizeof(h), &ads));
    CHECK(ads.rate_hz == 48000 && ads.interleave_bytes == 0x200 && ads.data_bytes == 0x015C5800u);
    CHECK(!ads_parse_header(h, 0x27, &ads));
    header(h, 0x10, 2, 0x200); /* SPU ADPCM: not played */
    CHECK(!ads_parse_header(h, sizeof(h), &ads));
    header(h, 1, 1, 0x200);
    CHECK(!ads_parse_header(h, sizeof(h), &ads));
    header(h, 1, 2, 0);
    CHECK(!ads_parse_header(h, sizeof(h), &ads));
    header(h, 1, 2, 0x201);
    CHECK(!ads_parse_header(h, sizeof(h), &ads));
    header(h, 1, 2, ADS_MAX_INTERLEAVE + 2);
    CHECK(!ads_parse_header(h, sizeof(h), &ads));
    header(h, 1, 2, 0x200);
    h[0] = 'X';
    CHECK(!ads_parse_header(h, sizeof(h), &ads));

    /* 4 bytes a channel: left 1, -2; right 300, -32768 */
    const uint8_t pair[8] = {0x01, 0x00, 0xFE, 0xFF, 0x2C, 0x01, 0x00, 0x80};
    int16_t frames[4];
    CHECK(ads_deinterleave(pair, 4, frames) == 2);
    CHECK(frames[0] == 1 && frames[1] == 300 && frames[2] == -2 && frames[3] == -32768);

    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    puts("ads: ok");
    return 0;
}
