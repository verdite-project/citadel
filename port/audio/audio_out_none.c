/* Built without SDL3: no sound output (port/include/port/audio_out.h). */
#include "port/audio_out.h"

int port_audio_out_open(void) {
    return 0;
}

int port_audio_out_is_open(void) {
    return 0;
}

size_t port_audio_out_queued_frames(AudioLine line) {
    (void)line;
    return 0;
}

void port_audio_out_put(AudioLine line, const int16_t *frames, size_t count) {
    (void)line;
    (void)frames;
    (void)count;
}

void port_audio_out_clear(AudioLine line) {
    (void)line;
}

float port_audio_out_gain(AudioLine line) {
    (void)line;
    return 1.0f;
}

void port_audio_out_set_gain(AudioLine line, float gain) {
    (void)line;
    (void)gain;
}

void port_audio_out_pause(int paused) {
    (void)paused;
}

void port_audio_out_set_volume(AudioLine line, float gain) {
    (void)line;
    (void)gain;
}

void port_audio_out_set_master(float gain) {
    (void)gain;
}
