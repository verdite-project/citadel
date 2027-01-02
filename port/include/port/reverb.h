/* The room the sound effects ring in (port/audio/reverb.c): what they send to it comes back as its early echoes and
   its tail, added to them. A network of delay lines after the PS2's own effect unit (psx-spx, "SPU Reverb Formula"),
   with that unit's delays and gains for the room, in floating point and with memory of its own: no registers and no
   sound memory. It runs at 24 kHz as the PS2's does, half the sound output's 48 kHz.

   Every map of the game names the same room, REVERB_STUDIO_LARGE, each at its own level. Another is a new row of
   reverb.c's table.

   One thread at a time. The struct is the caller's (a save state keeps it whole); its fields are reverb.c's. */
#ifndef PORT_REVERB_H
#define PORT_REVERB_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    REVERB_OFF,
    REVERB_STUDIO_LARGE,
    REVERB_ROOMS,
} ReverbRoom;

#define REVERB_WALL_FRAMES 4096 /* (24 kHz frames, powers of two: each more than its longest delay) */
#define REVERB_DIFFUSER_FRAMES 1024
#define REVERB_FILTER_FRAMES 64

/* One side's delay lines */
typedef struct {
    float same[REVERB_WALL_FRAMES];  /* what came back off this side's wall */
    float cross[REVERB_WALL_FRAMES]; /* and off the other side's */
    float diffuser[2][REVERB_DIFFUSER_FRAMES];
    float sent[REVERB_FILTER_FRAMES];     /* the last frames sent (48 kHz), to halve their rate */
    float returned[REVERB_FILTER_FRAMES]; /* the last frames out (24 kHz), to double theirs */
} ReverbSide;

typedef struct {
    ReverbRoom room;
    float level[2];
    uint32_t frame; /* frames mixed, at 48 kHz */
    ReverbSide sides[2];
} Reverb;

/* The room and how loud it is heard on each side (0 to 1), its tail silenced. A room out of range is REVERB_OFF. */
void reverb_set(Reverb *reverb, ReverbRoom room, float level_l, float level_r);

/* Sends `frames` frames at 48 kHz (left and right in turn) to the room, and adds what comes back to `out`. */
void reverb_mix(Reverb *reverb, const int32_t *send, int32_t *out, size_t frames);

#endif
