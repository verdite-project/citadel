/* Keeping a line of the sound output fed (port/include/port/audio_feed.h). */
#include <string.h>

#include "port/audio_feed.h"

#define AVERAGE_VBLANKS 32.0 /* the queue's average follows it over about half a second */
#define SILENCE_CHUNK 256
#define DRY_FRAMES 64 /* a queue this short has run dry (what is left is the resampler's, not a period's worth) */

AudioFeedStep audio_feed_step(AudioFeed *feed, size_t queued) {
    AudioFeedStep step = {0, 0, 1.0};
    double error;

    if (!feed->started || queued < DRY_FRAMES) {
        /* the start, or the queue ran dry (a stop longer than the margin): the margin put back whole at once */
        step.silence = AUDIO_FEED_TARGET_FRAMES;
        feed->restarts += feed->started;
        feed->started = 1;
        feed->average = (double)AUDIO_FEED_TARGET_FRAMES;
        return step;
    }
    if (queued > AUDIO_FEED_DROP_FRAMES) {
        /* far ahead of the device (vblanks back to back after a hitch, --fast): only then is anything dropped */
        step.drop = 1;
        feed->drops++;
        feed->average = (double)queued;
        step.ratio = 1.0 + AUDIO_FEED_MAX_ADJUST;
        return step;
    }
    /* the queue seen at each vblank jitters with the device's period (it takes its frames in chunks) and the
       vblank's own timing: its average is what the ratio follows */
    feed->average += ((double)queued - feed->average) / AVERAGE_VBLANKS;
    error = (feed->average - (double)AUDIO_FEED_TARGET_FRAMES) / (double)AUDIO_FEED_TARGET_FRAMES;
    error = error > 1.0 ? 1.0 : error < -1.0 ? -1.0 : error;
    step.ratio = 1.0 + AUDIO_FEED_MAX_ADJUST * error;
    return step;
}

void audio_feed_put(AudioFeed *feed, AudioLine line, const int16_t *frames, size_t count) {
    static const int16_t silence[2 * SILENCE_CHUNK];
    AudioFeedStep step;

    if (!port_audio_out_is_open()) {
        return;
    }
    step = audio_feed_step(feed, port_audio_out_queued_frames(line));
    port_audio_out_set_ratio(line, step.ratio);
    if (step.drop) {
        return;
    }
    for (size_t left = step.silence; left > 0;) {
        size_t n = left < SILENCE_CHUNK ? left : SILENCE_CHUNK;

        port_audio_out_put(line, silence, n);
        left -= n;
    }
    port_audio_out_put(line, frames, count);
}

void audio_feed_reset(AudioFeed *feed) {
    memset(feed, 0, sizeof(*feed));
}
