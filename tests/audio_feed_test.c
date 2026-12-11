/* The effects line's feed (port/audio/audio_feed.c) against the model device of --audio-dump (port/audio/audio_dump.c)
   on a made-up clock: a vblank's frames of a steady tone each vblank, the vblanks as a window with VSync on a 60 Hz
   screen gives them (each waits for the refresh after it is due, and a little more), the device taking 10 or 21 ms at
   a time on a crystal up to 300 ppm off. No underrun and no dropped vblank in ten minutes of any of them; a stop
   longer than the margin is one underrun, and the line is back at its margin after it. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "port/audio_dump.h"
#include "port/audio_feed.h"
#include "port/platform.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

#define VBLANK_HZ 59.94
#define SCREEN_HZ 60.0

/* ---- Stand-ins: the clock the model device plays by, the log ---- */
static double now_s;
double port_wall_seconds(void) { return now_s; }
void port_log(const char *fmt, ...) { (void)fmt; }

static uint32_t random_state = 12345;
static double random_ms(double most) {
    random_state = random_state * 1664525u + 1013904223u;
    return most * (double)(random_state >> 8) / (double)(1u << 24) / 1000.0;
}

typedef struct {
    unsigned gaps, drops, restarts;
    size_t queued_most; /* after the first second */
} Result;

/* `seconds` of vblanks; the game stops for `stop_s` at `stop_at_s` (0: never) and then catches up, as the kernel's
   pacing does (vblanks back to back until they are due again) */
static Result run(unsigned period, int ppm, double seconds, double stop_at_s, double stop_s) {
    static int16_t frames[2 * 1024];
    AudioFeed feed;
    Result result = {0, 0, 0, 0};
    uint32_t remainder = 0;
    double phase = 0.0, stopped_until = 0.0;

    memset(&feed, 0, sizeof(feed));
    now_s = 0.0;
    CHECK(port_audio_dump_open(NULL, period, ppm));
    for (long k = 0; k / VBLANK_HZ < seconds; k++) {
        double due = k / VBLANK_HZ;
        /* VSync: the vblank's picture waits for the next refresh, and the frame's work a little more */
        double at = ceil(due * SCREEN_HZ - 1e-9) / SCREEN_HZ + random_ms(3.0);
        size_t count;

        if (stop_at_s > 0.0 && due >= stop_at_s && stopped_until == 0.0) {
            stopped_until = due + stop_s;
        }
        if (at < stopped_until) {
            at = stopped_until;
        }
        if (at > now_s) {
            now_s = at;
        }
        remainder += AUDIO_OUT_RATE_HZ * 100;
        count = remainder / 5994;
        remainder %= 5994;
        for (size_t i = 0; i < count; i++) {
            int16_t s = (int16_t)(8000.0 * sin(phase));

            frames[2 * i] = frames[2 * i + 1] = s;
            phase += 2.0 * 3.14159265358979 * 440.0 / AUDIO_OUT_RATE_HZ;
        }
        audio_feed_put(&feed, AUDIO_LINE_EFFECTS, frames, count);
        if (now_s > 1.0) {
            size_t q = port_audio_out_queued_frames(AUDIO_LINE_EFFECTS);

            result.queued_most = q > result.queued_most ? q : result.queued_most;
        }
    }
    result.gaps = port_audio_dump_gaps(AUDIO_LINE_EFFECTS);
    result.drops = feed.drops;
    result.restarts = feed.restarts;
    port_audio_dump_close();
    return result;
}

int main(void) {
    static const unsigned periods[] = {480, 1024};
    static const int skews[] = {-300, 0, 300};

    for (int p = 0; p < 2; p++) {
        for (int s = 0; s < 3; s++) {
            Result r = run(periods[p], skews[s], 600.0, 0.0, 0.0);

            if (r.gaps != 0 || r.drops != 0 || r.restarts != 0) {
                fprintf(stderr, "period %u, %+d ppm: %u gaps, %u drops, %u restarts\n", periods[p], skews[s], r.gaps,
                        r.drops, r.restarts);
            }
            CHECK(r.gaps == 0 && r.drops == 0 && r.restarts == 0);
            CHECK(r.queued_most < AUDIO_FEED_DROP_FRAMES);
        }
    }
    /* a stop of 120 ms (the margin is 50): one underrun, the vblanks caught up after it over the margin dropped, and
       nothing more (at most the stop's own vblanks dropped) */
    Result r = run(480, 100, 60.0, 10.0, 0.120);
    if (r.gaps != 1 || r.restarts != 1 || r.drops > 7) {
        fprintf(stderr, "a stop: %u gaps, %u drops, %u restarts\n", r.gaps, r.drops, r.restarts);
    }
    CHECK(r.gaps == 1 && r.restarts == 1 && r.drops <= 7);

    if (failures != 0) {
        fprintf(stderr, "audio_feed: %d failed\n", failures);
        return 1;
    }
    printf("audio_feed: all passed\n");
    return 0;
}
