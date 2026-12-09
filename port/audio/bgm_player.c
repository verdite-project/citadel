/* The areas' music (port/include/port/bgm_player.h). Each port keeps its own copy of its track, as the IOP's buffer
   did (the game reuses its EE buffer for the next port's track), decodes it as an SPU voice would and resamples it to
   48 kHz by linear interpolation. */
#include <string.h>

#include "port/game_speed.h"
#include "port/audio_out.h"
#include "port/bgm_player.h"
#include "port/savestate.h"
#include "port/spu_adpcm.h"

#define FULL_VOLUME 0x3FFF
#define VBLANK_HZ_X100 5994
#define FADE_VBLANKS 60 /* the fade before a stop: about a second */
#define LEAD_FRAMES (AUDIO_OUT_RATE_HZ / 10)
#define FRAC_ONE 65536u

typedef struct {
    uint8_t track[BGM_PLAYER_TRACK_BYTES];
    size_t bytes;
    uint32_t rate_hz;
    int volume_l, volume_r;
    int playing;
    SpuAdpcmReader reader;
    int16_t s0, s1; /* the samples either side of the play position */
    uint32_t frac;  /* how far from s0 to s1, in 65536ths */
} Port;

static Port ports[BGM_PLAYER_PORTS];
static BgmStatus status = BGM_STATUS_IDLE;
static int master_l = FULL_VOLUME, master_r = FULL_VOLUME;
static int fade_left; /* vblanks of fade left, while fading out */
static uint32_t vblank_remainder;

static int clamp(int value, int low, int high) {
    return value < low ? low : value > high ? high : value;
}

int bgm_player_set_track(int port, const uint8_t *data, size_t bytes, uint32_t rate_hz, int volume_l, int volume_r) {
    Port *p;

    if (port < 0 || port >= BGM_PLAYER_PORTS || bytes > BGM_PLAYER_TRACK_BYTES || data == NULL || rate_hz == 0) {
        return 0;
    }
    p = &ports[port];
    memcpy(p->track, data, bytes);
    p->bytes = bytes;
    p->rate_hz = rate_hz;
    p->volume_l = clamp(volume_l, 0, FULL_VOLUME);
    p->volume_r = clamp(volume_r, 0, FULL_VOLUME);
    p->playing = 0;
    return 1;
}

void bgm_player_prepare(void) {
    status = BGM_STATUS_READY;
}

void bgm_player_start(void) {
    int any = 0;

    for (int i = 0; i < BGM_PLAYER_PORTS; i++) {
        Port *p = &ports[i];

        if (p->bytes == 0) {
            continue;
        }
        spu_adpcm_reader_start(&p->reader, p->track, p->bytes, 0);
        p->frac = 0;
        p->playing = spu_adpcm_reader_take(&p->reader, &p->s0) && spu_adpcm_reader_take(&p->reader, &p->s1);
        any |= p->playing;
    }
    fade_left = 0;
    status = any ? BGM_STATUS_PLAYING : BGM_STATUS_FINISHED;
}

void bgm_player_stop(void) {
    for (int i = 0; i < BGM_PLAYER_PORTS; i++) {
        ports[i].playing = 0;
        ports[i].bytes = 0;
    }
    fade_left = 0;
    status = BGM_STATUS_IDLE;
}

void bgm_player_fade_out(void) {
    if (status != BGM_STATUS_PLAYING) {
        bgm_player_stop();
    } else if (fade_left == 0) {
        fade_left = FADE_VBLANKS;
    }
}

void bgm_player_set_volume(int volume_l, int volume_r) {
    master_l = clamp(volume_l, 0, FULL_VOLUME);
    master_r = clamp(volume_r, 0, FULL_VOLUME);
}

BgmStatus bgm_player_status(void) {
    return status;
}

/* Mixes `frames` frames of a port into mix at the given gains (in 2^-28ths); stops the port when its track ends. */
static void mix_port(Port *p, size_t frames, int64_t gain_l, int64_t gain_r, int32_t *mix) {
    uint32_t step = (uint32_t)((uint64_t)p->rate_hz * FRAC_ONE / AUDIO_OUT_RATE_HZ);

    for (size_t i = 0; i < frames && p->playing; i++) {
        int32_t sample = p->s0 + (int32_t)(((int64_t)(p->s1 - p->s0) * p->frac) >> 16);

        mix[2 * i] += (int32_t)(sample * gain_l >> 28);
        mix[2 * i + 1] += (int32_t)(sample * gain_r >> 28);
        p->frac += step;
        while (p->frac >= FRAC_ONE && p->playing) {
            p->frac -= FRAC_ONE;
            p->s0 = p->s1;
            p->playing = spu_adpcm_reader_take(&p->reader, &p->s1);
        }
    }
}

void bgm_player_vblank(void) {
    enum { MAX_FRAMES = AUDIO_OUT_RATE_HZ / 50 + 1 };
    static int32_t mix[2 * MAX_FRAMES];
    static int16_t out[2 * MAX_FRAMES];
    /* (the host's share of a vblank: at a game speed the sound keeps its own, port/include/port/game_speed.h) */
    size_t frames = port_game_speed_audio_frames(AUDIO_OUT_RATE_HZ, VBLANK_HZ_X100, port_game_speed_now_q(),
                                                 &vblank_remainder);
    /* the fade, in 2^-14ths */
    int64_t fade = (int64_t)(fade_left > 0 ? fade_left : FADE_VBLANKS) * (1 << 14) / FADE_VBLANKS;
    int any = 0;

    if (status != BGM_STATUS_PLAYING) {
        return;
    }
    memset(mix, 0, frames * 2 * sizeof(mix[0]));
    for (int i = 0; i < BGM_PLAYER_PORTS; i++) {
        Port *p = &ports[i];
        /* port volume x master volume x the fade, as a fraction in 2^-28ths */
        int64_t gain_l = (int64_t)p->volume_l * master_l * fade / FULL_VOLUME / FULL_VOLUME * (1 << 14);
        int64_t gain_r = (int64_t)p->volume_r * master_r * fade / FULL_VOLUME / FULL_VOLUME * (1 << 14);

        if (p->playing) {
            mix_port(p, frames, gain_l, gain_r, mix);
            any |= p->playing;
        }
    }
    if (fade_left > 0) {
        fade_left--;
        if (fade_left == 0) {
            bgm_player_stop();
            return;
        }
    }
    if (!any) {
        status = BGM_STATUS_FINISHED;
    }
    if (!port_audio_out_is_open() || port_audio_out_queued_frames(AUDIO_LINE_AREA_MUSIC) > LEAD_FRAMES) {
        return;
    }
    if (port_audio_out_queued_frames(AUDIO_LINE_AREA_MUSIC) == 0) {
        memset(out, 0, frames * 2 * sizeof(out[0])); /* a vblank of silence first, as the effects line */
        port_audio_out_put(AUDIO_LINE_AREA_MUSIC, out, frames);
    }
    for (size_t i = 0; i < frames * 2; i++) {
        out[i] = (int16_t)clamp(mix[i], -32768, 32767);
    }
    port_audio_out_put(AUDIO_LINE_AREA_MUSIC, out, frames);
}

/* (a save state, port_sound_state) the tracks and where each plays */
void bgm_player_state(PortStateIo *io) {
    PORT_STATE(io, ports);
    PORT_STATE(io, status);
    PORT_STATE(io, master_l);
    PORT_STATE(io, master_r);
    PORT_STATE(io, fade_left);
    PORT_STATE(io, vblank_remainder);
}
