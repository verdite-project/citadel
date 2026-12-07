/* The sound the PC plays (port/audio/audio_out_sdl.c; audio_out_none.c without SDL3): 48 kHz stereo 16-bit frames,
   queued by the game's thread. */
#ifndef PORT_AUDIO_OUT_H
#define PORT_AUDIO_OUT_H

#include <stddef.h>
#include <stdint.h>

#define AUDIO_OUT_RATE_HZ 48000

/* Opens the default output; 0 when there is none (it says why). */
int port_audio_out_open(void);
/* 1 while it is open. */
int port_audio_out_is_open(void);
/* The frames queued and not played yet. */
size_t port_audio_out_queued_frames(void);
/* Queues frames (left then right). */
void port_audio_out_put(const int16_t *frames, size_t count);
/* Drops the frames queued and not played yet. */
void port_audio_out_clear(void);

#endif
