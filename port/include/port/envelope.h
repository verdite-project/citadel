/* A note's loudness from its start to its end, as the sound bank's two envelope words describe it (port/audio/
   envelope.c): it rises (attack), falls to the level it holds (decay), goes on from there as long as the note lasts
   (sustain), and dies away once the note is let go (release). Each part has a speed of its own, straight or curved.

   The words' layout is the PlayStation's (psx-spx, "SPU ADSR"), the curves worked out here a frame at a time at
   48 kHz. Pure: no I/O. */
#ifndef PORT_ENVELOPE_H
#define PORT_ENVELOPE_H

#include <stdint.h>

#define ENVELOPE_FULL 0x7FFF

/* The two words of a timbre */
typedef struct {
    uint16_t attack_decay;    /* 15 the attack curved, 14-8 its speed, 7-4 the decay's speed, 3-0 the level held */
    uint16_t sustain_release; /* 15 the sustain curved, 14 falling, 12-6 its speed, 5 the release curved, 4-0 its speed */
} EnvelopeShape;

typedef enum { ENVELOPE_ATTACK, ENVELOPE_DECAY, ENVELOPE_SUSTAIN, ENVELOPE_RELEASE, ENVELOPE_OVER } EnvelopePart;

typedef struct {
    EnvelopeShape shape;
    EnvelopePart part;
    int32_t level;  /* 0 to ENVELOPE_FULL */
    uint32_t waited; /* frames since the level last moved */
} Envelope;

/* The start of a note: silent, rising */
void envelope_start(Envelope *envelope, EnvelopeShape shape);

/* The note let go: it dies away from the level it has. Never in less than 128 frames (2.7 ms): the bank's fastest
   release is a cut, which clicks. */
void envelope_release(Envelope *envelope);

/* The level of the next frame (at 48 kHz), 0 to ENVELOPE_FULL; 0 once it is over */
int32_t envelope_next(Envelope *envelope);

/* 1 once the release has reached silence */
int envelope_is_over(const Envelope *envelope);

#endif
