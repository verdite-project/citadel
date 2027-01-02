/* A note's envelope (port/audio/envelope.c): the shapes the game's banks have, and the speeds' meaning. */
#include <stdio.h>

#include "port/envelope.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

/* frames until the level is at least `level`, or `most` */
static int frames_to_reach(Envelope *envelope, int32_t level, int most) {
    int frames = 0;

    while (frames < most && envelope_next(envelope) < level) {
        frames++;
    }
    return frames;
}

static int frames_to_end(Envelope *envelope, int most) {
    int frames = 0;

    while (frames < most && !envelope_is_over(envelope)) {
        const int32_t before = envelope->level;

        CHECK(envelope_next(envelope) <= before);
        frames++;
    }
    return frames;
}

/* most of the game's notes: up at once, held, cut when let go */
static void test_plain(void) {
    Envelope envelope;

    envelope_start(&envelope, (EnvelopeShape){0x80FF, 0x5FC0});
    CHECK(envelope_next(&envelope) > 0);
    CHECK(frames_to_reach(&envelope, ENVELOPE_FULL, 100) < 20);
    for (int i = 0; i < 480000; i++) {
        if (envelope_next(&envelope) != ENVELOPE_FULL) {
            CHECK(!"held at full");
            break;
        }
    }
    envelope_release(&envelope);
    CHECK(frames_to_end(&envelope, 100000) == 128); /* (the cut, softened) */
    CHECK(envelope_next(&envelope) == 0);
    envelope_release(&envelope);
    CHECK(envelope_is_over(&envelope)); /* (over stays over) */
}

/* the releases its loops have: 85 ms and 1.4 s, straight */
static void test_releases(void) {
    Envelope envelope;
    int frames;

    envelope_start(&envelope, (EnvelopeShape){0x80FF, 0x5FCB});
    frames_to_reach(&envelope, ENVELOPE_FULL, 100);
    envelope_release(&envelope);
    CHECK(frames_to_end(&envelope, 1000000) == 4096);

    envelope_start(&envelope, (EnvelopeShape){0x80FF, 0x5FCF});
    frames_to_reach(&envelope, ENVELOPE_FULL, 100);
    envelope_release(&envelope);
    frames = frames_to_end(&envelope, 1000000);
    CHECK(frames == 65536);

    /* let go while still rising: from where it is */
    envelope_start(&envelope, (EnvelopeShape){0xAFFF, 0x5FCB});
    frames_to_reach(&envelope, 0x1000, 100000);
    envelope_release(&envelope);
    CHECK(frames_to_end(&envelope, 1000000) < 600);
}

/* a slow curved attack: four times slower over the last quarter */
static void test_attack(void) {
    Envelope envelope;
    int knee, rest;

    envelope_start(&envelope, (EnvelopeShape){0xAFFF, 0x5FCF});
    knee = frames_to_reach(&envelope, 0x6000, 1000000);
    rest = frames_to_reach(&envelope, ENVELOPE_FULL, 1000000);
    CHECK(knee > 4000 && knee < 9000);
    CHECK(rest > knee && rest < 2 * knee);
}

/* a decay to half, then a curved fall that reaches silence */
static void test_decay(void) {
    Envelope envelope;

    envelope_start(&envelope, (EnvelopeShape){0x0057, 0xC000 | 20 << 6});
    frames_to_reach(&envelope, ENVELOPE_FULL, 100);
    CHECK(envelope.part == ENVELOPE_DECAY);
    while (envelope.part == ENVELOPE_DECAY) {
        envelope_next(&envelope);
    }
    CHECK(envelope.level <= 0x4000 && envelope.level > 0x3E00);
    for (int i = 0; i < 48000; i++) {
        envelope_next(&envelope);
    }
    CHECK(envelope.level == 0 && !envelope_is_over(&envelope));
}

int main(void) {
    test_plain();
    test_releases();
    test_attack();
    test_decay();
    if (failures != 0) {
        fprintf(stderr, "envelope: %d failed\n", failures);
        return 1;
    }
    printf("envelope: all passed\n");
    return 0;
}
