/* The areas' music (port/audio/bgm_player.c): the IOP sound driver's BGM target as the PC plays it. An area's music
   is a sample (SPU ADPCM, looping) on each of up to four ports, usually a left and a right one; the game sets each
   port's track, has the driver load it, then starts all of them together. Mixed at 48 kHz on the game's clock, once a
   vblank, into the sound output's area-music line. Game thread only. */
#ifndef PORT_BGM_PLAYER_H
#define PORT_BGM_PLAYER_H

#include <stddef.h>
#include <stdint.h>

#define BGM_PLAYER_PORTS 4
#define BGM_PLAYER_TRACK_BYTES 0x40000 /* a port's IOP buffer: the most a track can hold */

/* What the driver's status call answers (Bgm_Tick, Bgm_Poll) */
typedef enum {
    BGM_STATUS_IDLE = 0,     /* nothing loaded or playing */
    BGM_STATUS_PLAYING = 2,
    BGM_STATUS_READY = 3,    /* tracks loaded, not started */
    BGM_STATUS_FINISHED = 8, /* the tracks have ended (none of them loops) */
} BgmStatus;

/* A port's track: a copy of its bytes is taken (at most BGM_PLAYER_TRACK_BYTES), played at rate_hz with each side's
   volume (0 to 0x3FFF). Returns 1, or 0 for a port or size out of range. */
int bgm_player_set_track(int port, const uint8_t *data, size_t bytes, uint32_t rate_hz, int volume_l, int volume_r);
/* The tracks set are loaded: READY until started. */
void bgm_player_prepare(void);
/* Starts every port with a track, from its start. */
void bgm_player_start(void);
/* Stops at once, or fading out over about a second; then IDLE, the tracks forgotten. */
void bgm_player_stop(void);
void bgm_player_fade_out(void);
/* The volume over the music, each side 0 to 0x3FFF. */
void bgm_player_set_volume(int volume_l, int volume_r);
BgmStatus bgm_player_status(void);

/* Once a vblank: mixes one vblank of music and queues it. */
void bgm_player_vblank(void);

struct PortStateIo;
/* (a save state, port/platform/savestate.c) */
void bgm_player_state(struct PortStateIo *io);
#endif
