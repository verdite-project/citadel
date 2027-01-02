/* The sound effects' room (port/include/port/reverb.h). At 24 kHz, each frame:

     - what is sent goes into two lines a side, each darkened by a one-pole filter with what the walls gave back: one
       hears its own side again, the other the far side;
     - four taps of those lines are the early echoes;
     - two all-pass filters in a row smear the echoes into a tail.

   The rate is halved on the way in and doubled on the way out by one half-band filter. */
#include <math.h>
#include <string.h>

#include "port/reverb.h"

#define SENT_GAIN (-1.0f) /* the unit takes what it is sent upside down */
#define SILENT 1e-6f       /* (of a 16-bit sample) below this a tail is over: no denormal numbers to drag through */

/* Delays in 24 kHz frames, [side] */
typedef struct {
    int wall[2];     /* until a side's own wall gives it back */
    int far_wall[2]; /* until the other side's sound comes across */
    int echo[4][2];  /* the taps: two of each side's own line, two of its line from the far side */
    int diffuser[2];
    float echo_gain[4];
    float brightness; /* of the one-pole filter: 1 passes everything */
    float wall_gain;
    float diffuser_gain[2];
} Room;

/* (psx-spx, "SPU Reverb Examples": the delays are the distances between its addresses, the gains its volumes over
   32768) */
static const Room rooms[REVERB_ROOMS] = {
    [REVERB_STUDIO_LARGE] =
        {
            .wall = {2696, 2552},
            .far_wall = {2864, 3004},
            .echo = {{968, 1136}, {2184, 1940}, {948, 1252}, {1960, 2140}},
            .diffuser = {908, 676},
            .echo_gain = {0.62280f, -0.52441f, 0.53955f, -0.50830f},
            .brightness = 0.87012f,
            .wall_gain = -0.69922f,
            .diffuser_gain = {0.67578f, 0.64648f},
        },
};

/* The half-band filter: its middle tap is a half, every other one 0, and these are the rest, outwards on both sides
   (a sinc under a Blackman window, scaled to pass a steady level unchanged) */
#define FILTER_TAPS 10
#define FILTER_MIDDLE 19 /* frames behind the newest, at 48 kHz */
static const float half_band[FILTER_TAPS] = {0.3150831f,  -0.0968156f, 0.0492427f,  -0.0272806f, 0.0149289f,
                                             -0.0076881f, 0.0035742f,  -0.0014099f, 0.0004029f,  -0.0000375f};

static float delayed(const float *line, uint32_t frames, uint32_t now, int delay) {
    return line[(now - (uint32_t)delay) & (frames - 1)];
}

static void keep(float *line, uint32_t frames, uint32_t now, float value) {
    line[now & (frames - 1)] = fabsf(value) < SILENT ? 0.0f : value;
}

void reverb_set(Reverb *reverb, ReverbRoom room, float level_l, float level_r) {
    memset(reverb, 0, sizeof(*reverb));
    reverb->room = (unsigned)room < REVERB_ROOMS ? room : REVERB_OFF;
    reverb->level[0] = level_l;
    reverb->level[1] = level_r;
}

/* What was sent, at 24 kHz, as of 48 kHz frame `now` */
static float halve_rate(const ReverbSide *side, uint32_t now) {
    float sum = 0.5f * delayed(side->sent, REVERB_FILTER_FRAMES, now, FILTER_MIDDLE);

    for (int i = 0; i < FILTER_TAPS; i++) {
        sum += half_band[i] * (delayed(side->sent, REVERB_FILTER_FRAMES, now, FILTER_MIDDLE - 1 - 2 * i) +
                               delayed(side->sent, REVERB_FILTER_FRAMES, now, FILTER_MIDDLE + 1 + 2 * i));
    }
    return sum;
}

/* The middle between two of the room's frames, `newest` the last there is */
static float between(const ReverbSide *side, uint32_t newest) {
    float sum = 0.0f;

    for (int i = 0; i < FILTER_TAPS; i++) {
        sum += 2.0f * half_band[i] *
               (delayed(side->returned, REVERB_FILTER_FRAMES, newest, FILTER_TAPS - 1 - i) +
                delayed(side->returned, REVERB_FILTER_FRAMES, newest, FILTER_TAPS + i));
    }
    return sum;
}

/* What reaches a wall line: the sound sent and what came back, without the top the walls take */
static void reflect(const Room *room, float *line, uint32_t now, float sent, float back) {
    const float before = delayed(line, REVERB_WALL_FRAMES, now, 1);

    keep(line, REVERB_WALL_FRAMES, now, before + room->brightness * (sent + room->wall_gain * back - before));
}

static float early_echoes(const Room *room, const ReverbSide *side, int s, uint32_t now) {
    return room->echo_gain[0] * delayed(side->same, REVERB_WALL_FRAMES, now, room->echo[0][s]) +
           room->echo_gain[1] * delayed(side->same, REVERB_WALL_FRAMES, now, room->echo[1][s]) +
           room->echo_gain[2] * delayed(side->cross, REVERB_WALL_FRAMES, now, room->echo[2][s]) +
           room->echo_gain[3] * delayed(side->cross, REVERB_WALL_FRAMES, now, room->echo[3][s]);
}

/* One all-pass filter */
static float diffuse(float *line, uint32_t now, int delay, float gain, float in) {
    const float back = delayed(line, REVERB_DIFFUSER_FRAMES, now, delay);
    const float kept = in - gain * back;

    keep(line, REVERB_DIFFUSER_FRAMES, now, kept);
    return back + gain * kept;
}

/* One frame of the room, at 24 kHz */
static void ring(const Room *room, ReverbSide sides[2], uint32_t now, const float sent[2]) {
    for (int s = 0; s < 2; s++) {
        reflect(room, sides[s].same, now, sent[s],
                delayed(sides[s].same, REVERB_WALL_FRAMES, now, room->wall[s]));
        reflect(room, sides[s].cross, now, sent[s],
                delayed(sides[1 - s].cross, REVERB_WALL_FRAMES, now, room->far_wall[s]));
    }
    for (int s = 0; s < 2; s++) {
        float heard = early_echoes(room, &sides[s], s, now);

        for (int i = 0; i < 2; i++) {
            heard = diffuse(sides[s].diffuser[i], now, room->diffuser[i], room->diffuser_gain[i], heard);
        }
        keep(sides[s].returned, REVERB_FILTER_FRAMES, now, heard);
    }
}

void reverb_mix(Reverb *reverb, const int32_t *send, int32_t *out, size_t frames) {
    const Room *room = &rooms[reverb->room];

    if (reverb->room == REVERB_OFF) {
        return;
    }
    for (size_t i = 0; i < frames; i++) {
        const uint32_t now = reverb->frame++;
        const int whole = (now & 1) != 0; /* a 24 kHz frame is due */

        for (int s = 0; s < 2; s++) {
            keep(reverb->sides[s].sent, REVERB_FILTER_FRAMES, now, SENT_GAIN * (float)send[2 * i + s]);
        }
        if (whole) {
            const float sent[2] = {halve_rate(&reverb->sides[0], now), halve_rate(&reverb->sides[1], now)};

            ring(room, reverb->sides, now / 2, sent);
        }
        for (int s = 0; s < 2; s++) {
            const ReverbSide *side = &reverb->sides[s];
            const float heard = whole ? between(side, now / 2)
                                      : delayed(side->returned, REVERB_FILTER_FRAMES, now / 2, FILTER_TAPS);

            out[2 * i + s] += (int32_t)lrintf(heard * reverb->level[s]);
        }
    }
}
