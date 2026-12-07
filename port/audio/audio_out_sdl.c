/* The sound output on SDL3 (port/include/port/audio_out.h): an audio stream on the default device, fed by the game's
   thread (SDL_PutAudioStreamData is safe against SDL's own audio thread). */
#include <SDL3/SDL.h>

#include "port/audio_out.h"
#include "port/platform.h"

static SDL_AudioStream *stream;

int port_audio_out_open(void) {
    const SDL_AudioSpec spec = {SDL_AUDIO_S16LE, 2, AUDIO_OUT_RATE_HZ};

    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        port_log("audio: SDL's audio did not start: %s", SDL_GetError());
        return 0;
    }
    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
    if (stream == NULL) {
        port_log("audio: no output: %s", SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return 0;
    }
    if (!SDL_ResumeAudioStreamDevice(stream)) {
        port_log("audio: the output did not start: %s", SDL_GetError());
    }
    return 1;
}

int port_audio_out_is_open(void) {
    return stream != NULL;
}

size_t port_audio_out_queued_frames(void) {
    int bytes;

    if (stream == NULL) {
        return 0;
    }
    bytes = SDL_GetAudioStreamQueued(stream);
    return bytes > 0 ? (size_t)bytes / 4 : 0;
}

void port_audio_out_put(const int16_t *frames, size_t count) {
    if (stream != NULL && count != 0 && !SDL_PutAudioStreamData(stream, frames, (int)(count * 4))) {
        port_log("audio: %s", SDL_GetError());
    }
}

void port_audio_out_clear(void) {
    if (stream != NULL && !SDL_ClearAudioStream(stream)) {
        port_log("audio: %s", SDL_GetError());
    }
}
