/* The player's volumes (port/include/port/volume.h). */
#include "port/volume.h"

_Static_assert(PORT_VOLUME_LINE(AUDIO_LINE_MUSIC) == PORT_VOLUME_MUSIC &&
                   PORT_VOLUME_LINE(AUDIO_LINE_EFFECTS) == PORT_VOLUME_EFFECTS &&
                   PORT_VOLUME_LINE(AUDIO_LINE_AREA_MUSIC) == PORT_VOLUME_AREA_MUSIC &&
                   PORT_VOLUME_LINE(AUDIO_LINE_MENU) == PORT_VOLUME_MENU && PORT_VOLUME_FOOTSTEPS == 1 + AUDIO_LINES,
               "a volume for each line, in the lines' order, then the sounds'");

PortVolumes port_volumes = {{100, 100, 100, 100, 100, 100, 100}, 0};

static int clamp_percent(int percent) {
    return percent < 0 ? 0 : percent > PORT_VOLUME_MOST ? PORT_VOLUME_MOST : percent;
}

float port_volume_gain(int percent) {
    return (float)clamp_percent(percent) / (float)PORT_VOLUME_MOST;
}

float port_volume_master_gain(const PortVolumes *volumes) {
    return volumes->mute ? 0.0f : port_volume_gain(volumes->percent[PORT_VOLUME_MASTER]);
}

float port_volume_line_gain(const PortVolumes *volumes, AudioLine line) {
    return port_volume_gain(volumes->percent[PORT_VOLUME_LINE(line)]);
}

/* the output told where to go (it gets there smoothly) */
static void apply(void) {
    for (int line = 0; line < AUDIO_LINES; line++) {
        port_audio_out_set_volume((AudioLine)line, port_volume_line_gain(&port_volumes, (AudioLine)line));
    }
    port_audio_out_set_master(port_volume_master_gain(&port_volumes));
}

void port_volumes_set(const PortVolumes *volumes) {
    for (int i = 0; i < PORT_VOLUME_COUNT; i++) {
        port_volumes.percent[i] = clamp_percent(volumes->percent[i]);
    }
    port_volumes.mute = volumes->mute != 0;
    apply();
}

void port_volume_set(int volume, int percent) {
    if (volume >= 0 && volume < PORT_VOLUME_COUNT) {
        port_volumes.percent[volume] = clamp_percent(percent);
        apply();
    }
}

void port_volume_set_mute(int mute) {
    port_volumes.mute = mute != 0;
    apply();
}

float port_volume_step(float current, float target, float most) {
    if (target > current + most) {
        return current + most;
    }
    if (target < current - most) {
        return current - most;
    }
    return target;
}

void port_volume_ramp(float *samples, size_t frames, int channels, float *current, float target, float per_frame) {
    float gain = *current;
    size_t i = 0;

    for (; i < frames && gain != target; i++) {
        gain = port_volume_step(gain, target, per_frame);
        for (int c = 0; c < channels; c++) {
            samples[i * (size_t)channels + (size_t)c] *= gain;
        }
    }
    if (gain != 1.0f) { /* (the rest at the target) */
        for (size_t s = i * (size_t)channels; s < frames * (size_t)channels; s++) {
            samples[s] *= gain;
        }
    }
    *current = gain;
}
