/* Keeping a line of the sound output fed (port/audio/audio_feed.c), as Zeptar's (port/audio/rate.h there).

   The effects and the areas' music are mixed on the game's clock, a vblank's frames at each vblank, and the vblanks
   are paced to the wall clock; the device plays by its own crystal and takes its frames a period at a time (10 ms or
   more). Fed with only a vblank or two queued, as until 2026-12-09, a vblank a little late (the window's present
   waiting for the screen, a busy frame) or a device period longer than a vblank ran the queue dry for part of a
   period, and the device played silence there: a click. And however close the two clocks are they are never equal,
   so a queue kept at a fixed size slowly fills (and a vblank was dropped) or empties.

   So each such line is fed all the time, silence included (as the SPU's output never stops), with AUDIO_FEED_TARGET_MS
   queued ahead, and the device plays the line at a ratio that holds the queue there: a small change of playback speed
   (at most AUDIO_FEED_MAX_ADJUST, inaudible), never a drop or a gap while the game keeps time. Only when the queue has
   run dry (the game stopped for longer than the margin) is silence put first, the margin whole again; only when it is
   far ahead (vblanks run back to back after a hitch, or --fast) is a vblank's sound dropped. */
#ifndef PORT_AUDIO_FEED_H
#define PORT_AUDIO_FEED_H

#include <stddef.h>
#include <stdint.h>

#include "port/audio_out.h"

#define AUDIO_FEED_TARGET_MS 50 /* the queue a line is held at */
#define AUDIO_FEED_DROP_MS 100  /* past this a vblank's frames are dropped */
#define AUDIO_FEED_MAX_ADJUST 0.005 /* the most the playback speed is changed */
#define AUDIO_FEED_TARGET_FRAMES ((size_t)AUDIO_OUT_RATE_HZ * AUDIO_FEED_TARGET_MS / 1000)
#define AUDIO_FEED_DROP_FRAMES ((size_t)AUDIO_OUT_RATE_HZ * AUDIO_FEED_DROP_MS / 1000)

typedef struct {
    int started;    /* 0 until the first frames are queued */
    double average; /* the queue (frames) as measured before each put, smoothed */
    unsigned restarts, drops; /* the times it ran dry (after the start) and the vblanks dropped */
} AudioFeed;

/* What to do with a vblank's frames: `silence` frames of silence first, or drop them; the playback ratio to set
   (1: the nominal rate; above it the device plays faster). */
typedef struct {
    size_t silence;
    int drop;
    double ratio;
} AudioFeedStep;

/* Pure: the step for frames about to be queued, `queued` the frames the device has not played yet. */
AudioFeedStep audio_feed_step(AudioFeed *feed, size_t queued);

/* The step taken on the line: its queue read, the silence and the frames put (or dropped), its ratio set. */
void audio_feed_put(AudioFeed *feed, AudioLine line, const int16_t *frames, size_t count);

/* Forgets the line's state (its queue cleared, a save state loaded): the next put starts it again. */
void audio_feed_reset(AudioFeed *feed);

#endif
