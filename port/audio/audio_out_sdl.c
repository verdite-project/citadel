/* The sound output on SDL3 (port/include/port/audio_out.h): the default device, with an audio stream bound to it for
   each line (SDL mixes the streams bound to a device). The game's thread feeds them; SDL_PutAudioStreamData is safe
   against SDL's own audio thread. */
#include <SDL3/SDL.h>

#include "port/audio_dump.h"
#include "port/audio_out.h"
#include "port/platform.h"

static SDL_AudioDeviceID device;
static SDL_AudioStream *lines[AUDIO_LINES];
static int paused; /* the lines but the menu's unbound from the device, their queues kept */

#define HELD_LINES AUDIO_LINE_MENU /* the lines a pause stops: those before the menu's */

static void close_all(void) {
    for (int i = 0; i < AUDIO_LINES; i++) {
        SDL_DestroyAudioStream(lines[i]); /* (NULL is ignored) */
        lines[i] = NULL;
    }
    if (device != 0) {
        SDL_CloseAudioDevice(device);
        device = 0;
    }
    paused = 0;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

int port_audio_out_open(void) {
    const SDL_AudioSpec spec = {SDL_AUDIO_S16LE, 2, AUDIO_OUT_RATE_HZ};

    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        port_log("audio: SDL's audio did not start: %s", SDL_GetError());
        return 0;
    }
    device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
    if (device == 0) {
        port_log("audio: no output: %s", SDL_GetError());
        close_all();
        return 0;
    }
    for (int i = 0; i < AUDIO_LINES; i++) {
        lines[i] = SDL_CreateAudioStream(&spec, &spec);
        if (lines[i] == NULL || !SDL_BindAudioStream(device, lines[i])) {
            port_log("audio: a line did not open: %s", SDL_GetError());
            close_all();
            return 0;
        }
    }
    return 1;
}

int port_audio_out_is_open(void) {
    if (port_audio_dump_on()) {
        return 1;
    }
    return device != 0;
}

size_t port_audio_out_queued_frames(AudioLine line) {
    int bytes;

    if (port_audio_dump_on()) {
        return port_audio_dump_queued_frames(line);
    }
    if (device == 0) {
        return 0;
    }
    bytes = SDL_GetAudioStreamQueued(lines[line]);
    return bytes > 0 ? (size_t)bytes / 4 : 0;
}

void port_audio_out_put(AudioLine line, const int16_t *frames, size_t count) {
    if (port_audio_dump_on()) {
        port_audio_dump_put(line, frames, count);
        return;
    }
    if (device != 0 && count != 0 && !SDL_PutAudioStreamData(lines[line], frames, (int)(count * 4))) {
        port_log("audio: %s", SDL_GetError());
    }
}

void port_audio_out_clear(AudioLine line) {
    if (port_audio_dump_on()) {
        port_audio_dump_clear(line);
        return;
    }
    if (device != 0 && !SDL_ClearAudioStream(lines[line])) {
        port_log("audio: %s", SDL_GetError());
    }
}

float port_audio_out_gain(AudioLine line) {
    float gain;

    if (port_audio_dump_on()) {
        return port_audio_dump_gain(line);
    }
    if (device == 0) {
        return 1.0f;
    }
    gain = SDL_GetAudioStreamGain(lines[line]);
    return gain < 0.0f ? 1.0f : gain; /* (-1: SDL could not say) */
}

void port_audio_out_set_gain(AudioLine line, float gain) {
    if (port_audio_dump_on()) {
        port_audio_dump_set_gain(line, gain);
        return;
    }
    if (device != 0 && !SDL_SetAudioStreamGain(lines[line], gain)) {
        port_log("audio: %s", SDL_GetError());
    }
}

void port_audio_out_set_ratio(AudioLine line, double ratio) {
    if (port_audio_dump_on()) {
        port_audio_dump_set_ratio(line, ratio);
        return;
    }
    if (device != 0 && !SDL_SetAudioStreamFrequencyRatio(lines[line], (float)ratio)) {
        port_log("audio: %s", SDL_GetError());
    }
}

/* (the menu's line plays on: the device runs, and the paused lines are taken off it, keeping what they queued) */
void port_audio_out_pause(int pause) {
    if (port_audio_dump_on()) {
        port_audio_dump_pause(pause);
        return;
    }
    if (device == 0 || (pause != 0) == paused) {
        return;
    }
    if (pause) {
        SDL_UnbindAudioStreams(lines, HELD_LINES);
    } else if (!SDL_BindAudioStreams(device, lines, HELD_LINES)) {
        port_log("audio: %s", SDL_GetError());
        return;
    }
    paused = pause != 0;
}
