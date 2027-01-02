/* The effects' room (port/audio/reverb.c): silent when off, a tail that starts after the first echo's delay and dies
   away to nothing, its level, its sides, and the same sound however the frames are cut up. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/reverb.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

#define FRAMES ((size_t)48000 * 6)
#define BURST 480 /* frames of noise sent, 10 ms */

static Reverb reverb;
static int32_t sent[2 * FRAMES], out[2 * FRAMES], cut[2 * FRAMES];

static void send_noise(int left, int right) {
    uint32_t seed = 1;

    memset(sent, 0, sizeof(sent));
    memset(out, 0, sizeof(out));
    for (size_t i = 0; i < BURST; i++) {
        int32_t noise;

        seed = seed * 1103515245u + 12345u;
        noise = (int32_t)(seed >> 16 & 0x3FFF) - 0x2000;
        sent[2 * i] = left ? noise : 0;
        sent[2 * i + 1] = right ? noise : 0;
    }
}

static double energy(const int32_t *frames, size_t from, size_t to, int side) {
    double sum = 0;

    for (size_t i = from; i < to; i++) {
        sum += (double)frames[2 * i + side] * frames[2 * i + side];
    }
    return sqrt(sum / (double)(to - from));
}

static void test_off(void) {
    send_noise(1, 1);
    out[0] = 7;
    reverb_set(&reverb, REVERB_OFF, 1.0f, 1.0f);
    reverb_mix(&reverb, sent, out, FRAMES);
    CHECK(out[0] == 7 && energy(out, 1, FRAMES, 0) == 0);
    reverb_set(&reverb, REVERB_ROOMS, 1.0f, 1.0f);
    CHECK(reverb.room == REVERB_OFF);
}

static void test_tail(void) {
    send_noise(1, 1);
    reverb_set(&reverb, REVERB_STUDIO_LARGE, 1.0f, 1.0f);
    reverb_mix(&reverb, sent, out, FRAMES);
    CHECK(energy(out, 0, 1700, 0) < 1); /* (the nearest echo: 948 frames at 24 kHz, and the filters) */
    CHECK(energy(out, 1900, 6000, 0) > 50 && energy(out, 1900, 6000, 1) > 50);
    CHECK(energy(out, 24000, 30000, 0) > 1);
    CHECK(energy(out, 24000, 30000, 0) < energy(out, 1900, 6000, 0) / 2);
    CHECK(energy(out, FRAMES - 48000, FRAMES, 0) == 0);

    /* the level halves it; a new room has no tail of the last one */
    memcpy(cut, out, sizeof(cut));
    memset(out, 0, sizeof(out));
    reverb_set(&reverb, REVERB_STUDIO_LARGE, 0.5f, 0.0f);
    reverb_mix(&reverb, sent, out, FRAMES);
    CHECK(fabs(energy(out, 1900, 6000, 0) / energy(cut, 1900, 6000, 0) - 0.5) < 0.01);
    CHECK(energy(out, 0, FRAMES, 1) == 0);
}

/* what is sent on the left comes across to the right, later and softer */
static void test_sides(void) {
    send_noise(1, 0);
    reverb_set(&reverb, REVERB_STUDIO_LARGE, 1.0f, 1.0f);
    reverb_mix(&reverb, sent, out, FRAMES);
    CHECK(energy(out, 1900, 6000, 1) < 1);
    CHECK(energy(out, 8000, 24000, 1) > 1);
    CHECK(energy(out, 0, FRAMES, 1) < energy(out, 0, FRAMES, 0));
}

/* a vblank's frames are 800 or 801: odd cuts change nothing */
static void test_cuts(void) {
    size_t at = 0;

    send_noise(1, 1);
    reverb_set(&reverb, REVERB_STUDIO_LARGE, 1.0f, 1.0f);
    reverb_mix(&reverb, sent, out, FRAMES);
    memset(cut, 0, sizeof(cut));
    reverb_set(&reverb, REVERB_STUDIO_LARGE, 1.0f, 1.0f);
    while (at < FRAMES) {
        const size_t count = FRAMES - at < 801 ? FRAMES - at : 801;

        reverb_mix(&reverb, sent + 2 * at, cut + 2 * at, count);
        at += count;
    }
    CHECK(memcmp(out, cut, sizeof(out)) == 0);
}

/* the loudest sound there can be, for as long as it likes: the room never runs away */
static void test_steady(void) {
    int32_t most = 0;

    for (size_t i = 0; i < 2 * FRAMES; i++) {
        sent[i] = (i / 200) % 2 ? 32767 : -32768;
    }
    memset(out, 0, sizeof(out));
    reverb_set(&reverb, REVERB_STUDIO_LARGE, 1.0f, 1.0f);
    reverb_mix(&reverb, sent, out, FRAMES);
    for (size_t i = 0; i < 2 * FRAMES; i++) {
        most = abs(out[i]) > most ? abs(out[i]) : most;
    }
    CHECK(most > 1000 && most < 32768 * 16);
    CHECK(energy(out, FRAMES - 48000, FRAMES, 0) < energy(out, 48000, 96000, 0) * 1.1);
}

int main(void) {
    test_off();
    test_tail();
    test_sides();
    test_cuts();
    test_steady();
    if (failures != 0) {
        fprintf(stderr, "reverb: %d failed\n", failures);
        return 1;
    }
    printf("reverb: all passed\n");
    return 0;
}
