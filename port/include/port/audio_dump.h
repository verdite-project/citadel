/* --audio-dump FILE: the sound a run plays, written to a WAV file instead of a device (port/audio/audio_dump.c). A
   model of an output device stands in for SDL's: it takes a period of frames from each line at a time on the wall
   clock, as a device does, mixes them, and plays silence where a line had too few: what is written is what a
   player would have heard, with the lines' underruns. It needs no window (a headless run), and the port's audio
   output (port/include/port/audio_out.h) passes to it while it is on. At the end the log says how many periods each
   line ran short. */
#ifndef PORT_AUDIO_DUMP_H
#define PORT_AUDIO_DUMP_H

#include <stddef.h>
#include <stdint.h>

#include "port/audio_out.h"

#define AUDIO_DUMP_PERIOD_FRAMES 480 /* the device's period: 10 ms, WASAPI's shared mode */

/* Opens FILE (NULL: no files, the model and its counts only, for tests); `period_frames` (0: AUDIO_DUMP_PERIOD_FRAMES)
   is how many frames the model takes at a time, `skew_ppm` how much faster (above 0) or slower than the wall clock its
   crystal runs. 0 when FILE could not be made. */
int port_audio_dump_open(const char *path, unsigned period_frames, int skew_ppm);
/* 1 while open: the audio output's calls come here */
int port_audio_dump_on(void);
size_t port_audio_dump_queued_frames(AudioLine line);
void port_audio_dump_put(AudioLine line, const int16_t *frames, size_t count);
void port_audio_dump_clear(AudioLine line);
float port_audio_dump_gain(AudioLine line);
void port_audio_dump_set_gain(AudioLine line, float gain);
void port_audio_dump_set_ratio(AudioLine line, double ratio);
void port_audio_dump_pause(int pause);
/* The line's gaps so far: it ran short of frames and then played again within a second (an underrun). */
unsigned port_audio_dump_gaps(AudioLine line);
/* Plays what is due, finishes the file and logs the underruns (at the exit too). */
void port_audio_dump_close(void);

#endif
