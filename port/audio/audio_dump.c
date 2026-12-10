/* --audio-dump FILE (port/include/port/audio_dump.h). The model device plays a period every period_frames / 48000
   seconds of its own clock from when it opened. Its periods due are played at the start of each call, before the
   call does anything: the lines change only through these calls, so a period due since the last call sees exactly
   what was queued by then, as a device would. Written beside FILE: each line's own sound (FILE.music.wav and so
   on), to look at one without the others. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/audio_dump.h"
#include "port/platform.h"

#define RING_FRAMES (AUDIO_OUT_RATE_HZ * 4) /* each line's queue at most: past it the oldest are dropped */
#define MAX_PERIOD 4096
#define LISTED_GAPS 12 /* the gaps the log lists one by one */
#define GAP_RESUMED_S 1.0 /* a line short for less than this and then playing again: a gap in its sound */

typedef struct {
    int16_t *ring; /* stereo frames */
    size_t head, count;
    float gain;
    double ratio; /* port_audio_out_set_ratio's: the line read this much faster than the device plays */
    double frac;  /* how far from the line's next frame to the one after, while the ratio is not 1 */
    int bound;   /* 0 while paused (not the menu's line) */
    int playing; /* the last period was full */
    uint64_t short_at;  /* the device frame the line ran short at, while short after playing */
    unsigned gaps;      /* short and then playing again within GAP_RESUMED_S */
    uint64_t gap_frames;
    unsigned overflows; /* frames dropped because the ring was full */
    FILE *file;
    uint32_t file_frames;
} DumpLine;

static const char *const line_names[AUDIO_LINES] = {"music", "effects", "area_music", "menu"};

static struct {
    int on;
    FILE *file;
    uint32_t file_frames;
    unsigned period;
    double frames_per_s; /* the device's clock: AUDIO_OUT_RATE_HZ, skewed */
    double start_s;
    uint64_t played; /* device frames played */
    double last_call_s, longest_wait_s; /* the longest the output went without a call from the game */
    int fed;                            /* (counted from the first frames put) */
    DumpLine lines[AUDIO_LINES];
    unsigned listed;
} dump;

static void put_le(uint8_t *at, uint32_t value, int bytes) {
    for (int i = 0; i < bytes; i++) {
        at[i] = (uint8_t)(value >> (8 * i));
    }
}

static void wav_header(FILE *file, uint32_t frames) {
    uint8_t h[44];

    memcpy(h, "RIFF", 4);
    put_le(h + 4, 36 + frames * 4, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    put_le(h + 16, 16, 4);
    put_le(h + 20, 1, 2); /* PCM */
    put_le(h + 22, 2, 2);
    put_le(h + 24, AUDIO_OUT_RATE_HZ, 4);
    put_le(h + 28, AUDIO_OUT_RATE_HZ * 4, 4);
    put_le(h + 32, 4, 2);
    put_le(h + 34, 16, 2);
    memcpy(h + 36, "data", 4);
    put_le(h + 40, frames * 4, 4);
    fseek(file, 0, SEEK_SET);
    fwrite(h, 1, sizeof(h), file);
    fseek(file, 0, SEEK_END);
}

static FILE *wav_open(const char *path) {
    FILE *file = fopen(path, "wb");

    if (file != NULL) {
        wav_header(file, 0);
    }
    return file;
}

static void wav_close(FILE *file, uint32_t frames) {
    if (file != NULL) {
        wav_header(file, frames);
        fclose(file);
    }
}

static int16_t clamp16(int32_t value) {
    return (int16_t)(value < -32768 ? -32768 : value > 32767 ? 32767 : value);
}

static double device_seconds(uint64_t frame) {
    return (double)frame / AUDIO_OUT_RATE_HZ;
}

static const int16_t *ring_frame(const DumpLine *line, size_t i) {
    return &line->ring[2 * ((line->head + i) % RING_FRAMES)];
}

/* The line's next frames at its ratio, by linear interpolation as SDL's stream resamples (exactly the frames as they
   are at a ratio of 1): how many it had for. */
static size_t take_frames(DumpLine *line, int16_t *own, size_t frames) {
    size_t i;

    for (i = 0; i < frames; i++) {
        const int16_t *a, *b;

        if (line->count == 0 || (line->frac != 0.0 && line->count < 2)) {
            break;
        }
        a = ring_frame(line, 0);
        b = line->frac != 0.0 ? ring_frame(line, 1) : a;
        own[2 * i] = (int16_t)(a[0] + (b[0] - a[0]) * line->frac);
        own[2 * i + 1] = (int16_t)(a[1] + (b[1] - a[1]) * line->frac);
        line->frac += line->ratio;
        while (line->frac >= 1.0 && line->count > 0) {
            line->frac -= 1.0;
            line->head = (line->head + 1) % RING_FRAMES;
            line->count--;
        }
    }
    return i;
}

/* One period: each bound line's next frames (silence where it has too few), mixed and written. */
static void play_period(void) {
    static int32_t mix[2 * MAX_PERIOD];
    static int16_t own[2 * MAX_PERIOD], out[2 * MAX_PERIOD];
    unsigned period = dump.period;

    memset(mix, 0, sizeof(mix[0]) * 2 * period);
    for (int l = 0; l < AUDIO_LINES; l++) {
        DumpLine *line = &dump.lines[l];
        size_t take;

        memset(own, 0, sizeof(own[0]) * 2 * period);
        take = line->bound ? take_frames(line, own, period) : 0;
        if (line->bound) {
            if (take == period) {
                if (!line->playing && line->short_at != 0 &&
                    device_seconds(dump.played - line->short_at) < GAP_RESUMED_S) {
                    line->gaps++;
                    line->gap_frames += dump.played - line->short_at;
                    if (dump.listed++ < LISTED_GAPS) {
                        port_log("audio dump: the %s line ran dry at %.3f s for %.1f ms", line_names[l],
                                 device_seconds(line->short_at), device_seconds(dump.played - line->short_at) * 1000);
                    }
                }
                line->playing = 1;
                line->short_at = 0;
            } else if (line->playing) {
                line->playing = 0;
                line->short_at = dump.played + take;
            }
        }
        for (size_t i = 0; i < 2 * (size_t)period; i++) {
            mix[i] += (int32_t)(own[i] * line->gain);
        }
        if (line->file != NULL) {
            fwrite(own, 4, period, line->file);
            line->file_frames += period;
        }
    }
    for (size_t i = 0; i < 2 * (size_t)period; i++) {
        out[i] = clamp16(mix[i]);
    }
    if (dump.file != NULL) {
        fwrite(out, 4, period, dump.file);
        dump.file_frames += period;
    }
    dump.played += period;
}

/* the periods due by now */
static void advance(void) {
    double now = port_wall_seconds();
    uint64_t due = (uint64_t)((now - dump.start_s) * dump.frames_per_s);

    if (dump.fed && now - dump.last_call_s > dump.longest_wait_s) {
        dump.longest_wait_s = now - dump.last_call_s;
    }
    dump.last_call_s = now;
    while (dump.played + dump.period <= due) {
        play_period();
    }
}

int port_audio_dump_open(const char *path, unsigned period_frames, int skew_ppm) {
    char name[1024];

    if (dump.on) {
        return 1;
    }
    memset(&dump, 0, sizeof(dump));
    dump.period = period_frames == 0           ? AUDIO_DUMP_PERIOD_FRAMES
                  : period_frames > MAX_PERIOD ? MAX_PERIOD
                                               : period_frames;
    dump.frames_per_s = AUDIO_OUT_RATE_HZ * (1.0 + skew_ppm / 1e6);
    dump.file = path != NULL ? wav_open(path) : NULL;
    if (path != NULL && dump.file == NULL) {
        port_log("audio dump: %s could not be made", path);
        return 0;
    }
    for (int l = 0; l < AUDIO_LINES; l++) {
        DumpLine *line = &dump.lines[l];

        line->ring = calloc((size_t)RING_FRAMES * 2, sizeof(int16_t));
        if (line->ring == NULL) {
            port_log("audio dump: no memory");
            port_audio_dump_close();
            return 0;
        }
        line->gain = 1.0f;
        line->ratio = 1.0;
        line->bound = 1;
        if (path != NULL) {
            snprintf(name, sizeof(name), "%s.%s.wav", path, line_names[l]);
            line->file = wav_open(name);
        }
    }
    dump.on = 1;
    dump.start_s = dump.last_call_s = port_wall_seconds();
    if (atexit(port_audio_dump_close) != 0) {
        port_log("audio dump: no exit handler (the file may be cut short)");
    }
    port_log("audio dump: %s, a period of %u frames, the clock %+d ppm", path != NULL ? path : "(no file)", dump.period,
             skew_ppm);
    return 1;
}

int port_audio_dump_on(void) {
    return dump.on;
}

size_t port_audio_dump_queued_frames(AudioLine line) {
    advance();
    return dump.lines[line].count;
}

void port_audio_dump_put(AudioLine l, const int16_t *frames, size_t count) {
    DumpLine *line = &dump.lines[l];

    advance();
    dump.fed |= count != 0;
    for (size_t i = 0; i < count; i++) {
        size_t at;

        if (line->count == RING_FRAMES) {
            line->head = (line->head + 1) % RING_FRAMES;
            line->count--;
            line->overflows++;
        }
        at = (line->head + line->count) % RING_FRAMES;
        line->ring[2 * at] = frames[2 * i];
        line->ring[2 * at + 1] = frames[2 * i + 1];
        line->count++;
    }
}

void port_audio_dump_clear(AudioLine line) {
    advance();
    dump.lines[line].count = 0;
    dump.lines[line].frac = 0.0;
}

float port_audio_dump_gain(AudioLine line) {
    return dump.lines[line].gain;
}

void port_audio_dump_set_gain(AudioLine line, float gain) {
    advance();
    dump.lines[line].gain = gain;
}

void port_audio_dump_set_ratio(AudioLine line, double ratio) {
    advance();
    dump.lines[line].ratio = ratio > 0.0 ? ratio : 1.0;
}

void port_audio_dump_pause(int pause) {
    advance();
    for (int l = 0; l < AUDIO_LINE_MENU; l++) {
        dump.lines[l].bound = !pause;
    }
}

unsigned port_audio_dump_gaps(AudioLine line) {
    advance();
    return dump.lines[line].gaps;
}

void port_audio_dump_close(void) {
    if (!dump.on) {
        return;
    }
    if (dump.on) {
        advance();
    }
    for (int l = 0; l < AUDIO_LINES; l++) {
        DumpLine *line = &dump.lines[l];

        if (dump.on) {
            port_log("audio dump: the %s line: %u gaps (%.1f ms in all)%s", line_names[l], line->gaps,
                     device_seconds(line->gap_frames) * 1000, line->overflows != 0 ? ", and its queue overflowed" : "");
        }
        wav_close(line->file, line->file_frames);
        free(line->ring);
        line->ring = NULL;
        line->file = NULL;
    }
    wav_close(dump.file, dump.file_frames);
    if (dump.on) {
        port_log("audio dump: %.1f s written; the longest without a call from the game %.1f ms",
                 device_seconds(dump.file_frames), dump.longest_wait_s * 1000);
    }
    dump.file = NULL;
    dump.on = 0;
}
