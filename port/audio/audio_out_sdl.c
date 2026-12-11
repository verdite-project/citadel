/* The sound output on SDL3 (port/include/port/audio_out.h): the default device, with an audio stream bound to it for
   each line (SDL mixes the streams bound to a device). The game's thread feeds them; SDL_PutAudioStreamData is safe
   against SDL's own audio thread. */
#include <SDL3/SDL.h>

#include "port/audio_dump.h"
#include "port/audio_out.h"
#include "port/platform.h"
#include "port/volume.h"

static SDL_AudioDeviceID device;
static SDL_AudioStream *lines[AUDIO_LINES];
static int paused; /* the lines but the menu's unbound from the device, their queues kept */

/* The player's volumes (port_audio_out_set_volume, _set_master): the targets, set by the game's thread in 1/65536ths,
   and where the output has got to, SDL's audio thread's (the mix's postmix callback) */
#define GAIN_ONE 65536
#define LINE_FULL_SWING_S 0.5f   /* a line's gain moves from 0 to 1 in this, a step each device period */
#define MASTER_FULL_SWING_S 0.01f /* the overall gain from 0 to 1, sample by sample */
static SDL_AtomicInt line_target[AUDIO_LINES] = {{GAIN_ONE}, {GAIN_ONE}, {GAIN_ONE}, {GAIN_ONE}};
static SDL_AtomicInt master_target = {GAIN_ONE};
static float line_now[AUDIO_LINES];
static float master_now = 1.0f;

#define HELD_LINES AUDIO_LINE_MENU /* the lines a pause stops: those before the menu's */

static void close_all(void) {
    if (device != 0) {
        SDL_SetAudioPostmixCallback(device, NULL, NULL); /* (none runs after this) */
    }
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

static float target_gain(SDL_AtomicInt *target) {
    return (float)SDL_GetAtomicInt(target) / GAIN_ONE;
}

/* (SDL's audio thread, the device locked) Each line's gain a step nearer its volume for the next period, and the
   overall volume ramped over this period's mix */
static void SDLCALL mix_volumes(void *userdata, const SDL_AudioSpec *spec, float *buffer, int bytes) {
    const size_t frames = spec->channels > 0 ? (size_t)bytes / sizeof(float) / (size_t)spec->channels : 0;
    const float rate = spec->freq > 0 ? (float)spec->freq : (float)AUDIO_OUT_RATE_HZ;
    const float line_most = (float)frames / (rate * LINE_FULL_SWING_S);

    (void)userdata;
    for (int i = 0; i < AUDIO_LINES; i++) {
        float next = port_volume_step(line_now[i], target_gain(&line_target[i]), line_most);

        if (next != line_now[i] && SDL_SetAudioStreamGain(lines[i], next)) {
            line_now[i] = next;
        }
    }
    port_volume_ramp(buffer, frames, spec->channels, &master_now, target_gain(&master_target),
                     1.0f / (rate * MASTER_FULL_SWING_S));
}

/* (open) the lines at their volumes from the start, then the callback that moves them */
static void start_volumes(void) {
    for (int i = 0; i < AUDIO_LINES; i++) {
        line_now[i] = target_gain(&line_target[i]);
        if (!SDL_SetAudioStreamGain(lines[i], line_now[i])) {
            port_log("audio: %s", SDL_GetError());
        }
    }
    master_now = target_gain(&master_target);
    if (!SDL_SetAudioPostmixCallback(device, mix_volumes, NULL)) {
        port_log("audio: the volumes will not change: %s", SDL_GetError());
    }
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
    start_volumes();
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

static int gain_fixed(float gain) {
    return gain <= 0.0f ? 0 : gain >= 1.0f ? GAIN_ONE : (int)(gain * GAIN_ONE + 0.5f);
}

void port_audio_out_set_volume(AudioLine line, float gain) {
    if ((int)line >= 0 && line < AUDIO_LINES) {
        SDL_SetAtomicInt(&line_target[line], gain_fixed(gain));
    }
}

void port_audio_out_set_master(float gain) {
    SDL_SetAtomicInt(&master_target, gain_fixed(gain));
}
