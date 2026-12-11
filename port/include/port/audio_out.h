/* The sound the PC plays (port/audio/audio_out_sdl.c; audio_out_none.c without SDL3): 48 kHz stereo 16-bit frames,
   queued by the game's thread on lines the output mixes: each line's queue is its own, so one can be cleared or run
   ahead without touching the other. */
#ifndef PORT_AUDIO_OUT_H
#define PORT_AUDIO_OUT_H

#include <stddef.h>
#include <stdint.h>

#define AUDIO_OUT_RATE_HZ 48000

typedef enum {
    AUDIO_LINE_MUSIC,      /* the streamed music and the movies' sound */
    AUDIO_LINE_EFFECTS,    /* the sound effects (port/audio/se_player.c) */
    AUDIO_LINE_AREA_MUSIC, /* the areas' music (port/audio/bgm_player.c) */
    AUDIO_LINE_MENU,       /* the player menu's sounds (se_player_start_menu): plays on while the rest are paused */
    AUDIO_LINES
} AudioLine;

/* Opens the default output and its lines; 0 when there is none (it says why). */
int port_audio_out_open(void);
/* 1 while it is open. */
int port_audio_out_is_open(void);
/* The frames queued on the line and not played yet. */
size_t port_audio_out_queued_frames(AudioLine line);
/* Queues frames (left then right) on the line. */
void port_audio_out_put(AudioLine line, const int16_t *frames, size_t count);
/* Drops the frames queued on the line and not played yet. */
void port_audio_out_clear(AudioLine line);
/* The line's volume: 1 as the game makes it, 0 silent (the developer menu's mixer). 1 when there is no output. */
float port_audio_out_gain(AudioLine line);
void port_audio_out_set_gain(AudioLine line, float gain);
/* How fast the line plays against its 48 kHz: 1 as it is, above 1 faster (port/include/port/audio_feed.h holds a
   line's queue with it, within half a percent). */
void port_audio_out_set_ratio(AudioLine line, double ratio);
/* 1: the output stops where it is, keeping every line's queue (the game paused), but for AUDIO_LINE_MENU, which plays
   on; 0: it plays on. */
void port_audio_out_pause(int paused);

/* The player's volumes (port/include/port/volume.h): the line's own (0 to 1), which the line's gain (as above) moves
   to a little each device period (a step of the menus' 5% over 25 ms, all the way over half a
   second), and the one over everything played, the menu's line too, applied to the output's mix and ramped sample by
   sample (all the way in 10 ms): neither changes in a jump, so neither clicks. Kept until the output opens. */
void port_audio_out_set_volume(AudioLine line, float gain);
void port_audio_out_set_master(float gain);

#endif
