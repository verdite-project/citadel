/* port/audio/volume.c: the player's volumes as gains, what the output is told, and the ramp over the mix */
#include <math.h>
#include <stdio.h>

#include "port/volume.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

/* the output (port/audio/audio_out_sdl.c's), as told */
static float told_line[AUDIO_LINES] = {-1, -1, -1, -1};
static float told_master = -1;

void port_audio_out_set_volume(AudioLine line, float gain) {
    told_line[line] = gain;
}

void port_audio_out_set_master(float gain) {
    told_master = gain;
}

static int near(float a, float b) {
    return fabsf(a - b) < 1e-6f;
}

static void gains(void) {
    PortVolumes v = port_volumes_defaults();

    CHECK(port_volumes.mute == 0); /* (the start's: all 100) */
    for (int i = 0; i < PORT_VOLUME_COUNT; i++) {
        CHECK(port_volumes.percent[i] == 100 && v.percent[i] == 100);
        CHECK(port_volume_key(i)[0] != 0);
    }
    CHECK(port_volume_key(PORT_VOLUME_COUNT)[0] == 0 && port_volume_key(-1)[0] == 0);
    CHECK(near(port_volume_master_gain(&v), 1.0f));
    for (int line = 0; line < AUDIO_LINES; line++) {
        CHECK(near(port_volume_line_gain(&v, (AudioLine)line), 1.0f));
    }
    CHECK(near(port_volume_gain(50), 0.5f) && near(port_volume_gain(0), 0.0f));
    CHECK(near(port_volume_gain(150), 1.0f) && near(port_volume_gain(-5), 0.0f)); /* (clamped) */

    /* the master is not in a line's own gain (the output applies it over the mix) */
    v.percent[PORT_VOLUME_MASTER] = 40;
    v.percent[PORT_VOLUME_EFFECTS] = 75;
    CHECK(near(port_volume_master_gain(&v), 0.4f));
    CHECK(near(port_volume_line_gain(&v, AUDIO_LINE_EFFECTS), 0.75f));
    CHECK(near(port_volume_line_gain(&v, AUDIO_LINE_MUSIC), 1.0f));
    v.mute = 1;
    CHECK(near(port_volume_master_gain(&v), 0.0f));
    CHECK(near(port_volume_line_gain(&v, AUDIO_LINE_EFFECTS), 0.75f)); /* (kept for the unmute) */
}

static void output_told(void) {
    PortVolumes v = port_volumes_defaults();

    v.percent[PORT_VOLUME_MASTER] = 80;
    v.percent[PORT_VOLUME_MUSIC] = 120; /* (clamped) */
    v.percent[PORT_VOLUME_AREA_MUSIC] = 30;
    v.percent[PORT_VOLUME_MENU] = -1;
    port_volumes_set(&v);
    CHECK(port_volumes.percent[PORT_VOLUME_MUSIC] == 100 && port_volumes.percent[PORT_VOLUME_MENU] == 0);
    CHECK(near(told_master, 0.8f));
    CHECK(near(told_line[AUDIO_LINE_MUSIC], 1.0f) && near(told_line[AUDIO_LINE_EFFECTS], 1.0f) &&
          near(told_line[AUDIO_LINE_AREA_MUSIC], 0.3f) && near(told_line[AUDIO_LINE_MENU], 0.0f));
    port_volume_set(PORT_VOLUME_EFFECTS, 55);
    CHECK(port_volumes.percent[PORT_VOLUME_EFFECTS] == 55 && near(told_line[AUDIO_LINE_EFFECTS], 0.55f));
    port_volume_set(PORT_VOLUME_COUNT, 10); /* (none: nothing changes) */
    CHECK(port_volumes.percent[PORT_VOLUME_MASTER] == 80);
    port_volume_set_mute(1);
    CHECK(port_volumes.mute == 1 && near(told_master, 0.0f));
    port_volume_set_mute(0);
    CHECK(near(told_master, 0.8f));
}

#define FRAMES 1024

/* the master scales the whole mix; a change ramps, no frame's gain more than a step from the one before */
static void ramp(void) {
    static float mix[FRAMES * 2];
    float current;

    CHECK(near(port_volume_step(0.0f, 1.0f, 0.25f), 0.25f) && near(port_volume_step(1.0f, 0.0f, 0.25f), 0.75f));
    CHECK(near(port_volume_step(0.5f, 0.6f, 0.25f), 0.6f) && near(port_volume_step(0.5f, 0.5f, 0.25f), 0.5f));

    /* at 1, as made */
    for (int i = 0; i < FRAMES * 2; i++) {
        mix[i] = (i & 1) ? -0.5f : 0.25f;
    }
    current = 1.0f;
    port_volume_ramp(mix, FRAMES, 2, &current, 1.0f, 1.0f / 480);
    CHECK(near(mix[0], 0.25f) && near(mix[FRAMES * 2 - 1], -0.5f) && current == 1.0f);

    /* held at a half: every sample halved */
    current = 0.5f;
    port_volume_ramp(mix, FRAMES, 2, &current, 0.5f, 1.0f / 480);
    CHECK(near(mix[0], 0.125f) && near(mix[1], -0.25f) && near(mix[FRAMES * 2 - 1], -0.25f));

    /* 1 to 0 over 480 frames (10 ms at 48 kHz): down a little each frame, both sides alike, silent after */
    for (int i = 0; i < FRAMES * 2; i++) {
        mix[i] = 1.0f;
    }
    current = 1.0f;
    port_volume_ramp(mix, FRAMES, 2, &current, 0.0f, 1.0f / 480);
    CHECK(current == 0.0f);
    CHECK(mix[0] < 1.0f && mix[0] > 0.99f && mix[0] == mix[1]);
    for (int f = 1; f < FRAMES; f++) {
        CHECK(mix[f * 2] <= mix[f * 2 - 2] && mix[f * 2 - 2] - mix[f * 2] <= 1.0f / 480 + 1e-6f);
    }
    CHECK(mix[478 * 2] > 0.0f && near(mix[479 * 2], 0.0f) && mix[(FRAMES - 1) * 2] == 0.0f);

    /* a ramp cut by the period's end goes on from where it got to */
    for (int i = 0; i < FRAMES * 2; i++) {
        mix[i] = 1.0f;
    }
    current = 0.0f;
    port_volume_ramp(mix, 240, 2, &current, 1.0f, 1.0f / 480);
    CHECK(near(current, 0.5f) && near(mix[239 * 2], 0.5f));
    port_volume_ramp(mix + 240 * 2, 240, 2, &current, 1.0f, 1.0f / 480);
    CHECK(near(current, 1.0f) && near(mix[240 * 2], 0.5f + 1.0f / 480));
}

int main(void) {
    gains();
    output_told();
    ramp();
    if (failures != 0) {
        fprintf(stderr, "volume_test: %d failed\n", failures);
        return 1;
    }
    printf("volume_test: all passed\n");
    return 0;
}
