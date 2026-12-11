/* Built without SDL3: no sound output (port/include/port/audio_out.h), but for --audio-dump's file. */
#include "port/audio_dump.h"
#include "port/audio_out.h"

int port_audio_out_open(void) {
    return 0;
}

int port_audio_out_is_open(void) {
    return port_audio_dump_on();
}

size_t port_audio_out_queued_frames(AudioLine line) {
    return port_audio_dump_on() ? port_audio_dump_queued_frames(line) : 0;
}

void port_audio_out_put(AudioLine line, const int16_t *frames, size_t count) {
    if (port_audio_dump_on()) {
        port_audio_dump_put(line, frames, count);
    }
}

void port_audio_out_clear(AudioLine line) {
    if (port_audio_dump_on()) {
        port_audio_dump_clear(line);
    }
}

float port_audio_out_gain(AudioLine line) {
    return port_audio_dump_on() ? port_audio_dump_gain(line) : 1.0f;
}

void port_audio_out_set_gain(AudioLine line, float gain) {
    if (port_audio_dump_on()) {
        port_audio_dump_set_gain(line, gain);
    }
}

void port_audio_out_set_ratio(AudioLine line, double ratio) {
    if (port_audio_dump_on()) {
        port_audio_dump_set_ratio(line, ratio);
    }
}

void port_audio_out_pause(int paused) {
    if (port_audio_dump_on()) {
        port_audio_dump_pause(paused);
    }
}

void port_audio_out_set_volume(AudioLine line, float gain) {
    (void)line;
    (void)gain;
}

void port_audio_out_set_master(float gain) {
    (void)gain;
}
