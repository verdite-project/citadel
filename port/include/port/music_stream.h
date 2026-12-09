/* The game's streamed music (port/audio/music_stream.c): an ADS file on the disc (port/include/port/ads.h) played
   through the sound output, as the IOP sound driver's stream channel plays it. Game thread only. */
#ifndef PORT_MUSIC_STREAM_H
#define PORT_MUSIC_STREAM_H

#include <stdint.h>

/* Starts the file whose first sector is lsn; 0 when it is not an ADS stream this port plays (it says why). */
int music_stream_open(uint32_t lsn);
/* Plays it again from the start when it ends. */
void music_stream_set_loop(int loop);
/* The SPU's volume for each side: 0 silent, 0x3FFF full. */
void music_stream_set_volume(int left, int right);
/* Stops and forgets the file. */
void music_stream_close(void);
/* Once a vblank: keeps the output a little ahead of the speakers. */
void music_stream_vblank(void);

struct PortStateIo;
/* (a save state, port/platform/savestate.c) */
void music_stream_state(struct PortStateIo *io);
#endif
