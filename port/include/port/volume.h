/* The player's volumes (port/audio/volume.c), as Holyland's (its settings.json "audio": {"volume", "mute"}) with a
   volume for each of the sound output's lines (port/include/port/audio_out.h) under the overall one, and for a few of
   the game's sounds under the effects' one.

   Kept in settings.json's "audio" object (port/platform/settings.c), set by the player menu's Sound section and the
   developer menu's Audio tab alike, so either change is kept. A run that keeps no settings (a test) plays them all
   at 100.

   The volume is a straight fraction of the sound as the game makes it (100: as made, 50: half the amplitude), as the
   developer menu's mixer always was and Holyland's volume is. The output moves to a new volume smoothly, never in
   one jump (port_audio_out_set_volume, port_audio_out_set_master): no click. The game's thread. */
#ifndef PORT_VOLUME_H
#define PORT_VOLUME_H

#include <stddef.h>

#include "port/audio_out.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PORT_VOLUME_MASTER,     /* "volume": over everything the output plays, the menu's sounds and movies too */
    PORT_VOLUME_MUSIC,      /* "music": AUDIO_LINE_MUSIC, the streamed music and the movies' sound */
    PORT_VOLUME_EFFECTS,    /* "effects": AUDIO_LINE_EFFECTS */
    PORT_VOLUME_AREA_MUSIC, /* "area_music": AUDIO_LINE_AREA_MUSIC */
    PORT_VOLUME_MENU,       /* "menu_sounds": AUDIO_LINE_MENU, the player menu's own sounds */
    /* sounds on AUDIO_LINE_EFFECTS, each scaled by itself (port_sound_scale) */
    PORT_VOLUME_FOOTSTEPS, /* "footsteps": the player's (Player_PlayFootstepSe) */
    PORT_VOLUME_HEARTBEAT, /* "heartbeat": at low HP (Player_UpdateStatusSounds) */
    PORT_VOLUME_COUNT
} PortVolume;

#define PORT_VOLUME_LINE(line) (PORT_VOLUME_MUSIC + (int)(line)) /* a line's volume */
#define PORT_VOLUME_MOST 100
#define PORT_VOLUME_STEP 5 /* the menus' step */

typedef struct {
    int percent[PORT_VOLUME_COUNT]; /* 0 to 100 */
    int mute;                       /* "mute": 1, nothing heard, the volumes kept */
} PortVolumes;

/* The volumes now (all 100, not muted, until settings.json's are set) */
extern PortVolumes port_volumes;

/* All 100, not muted */
static inline PortVolumes port_volumes_defaults(void) {
    PortVolumes v = {{100, 100, 100, 100, 100, 100, 100}, 0};
    return v;
}
/* settings.json's key in "audio" for a volume ("" for none) */
static inline const char *port_volume_key(int volume) {
    static const char *const keys[PORT_VOLUME_COUNT] = {"volume",     "music",       "effects",  "area_music",
                                                       "menu_sounds", "footsteps", "heartbeat"};
    return volume >= 0 && volume < PORT_VOLUME_COUNT ? keys[volume] : "";
}

/* The gain of a volume, 0 to 1 */
float port_volume_gain(int percent);
/* The gain over all lines: the overall volume's, 0 when muted */
float port_volume_master_gain(const PortVolumes *volumes);
/* The line's own gain (the overall one is not in it) */
float port_volume_line_gain(const PortVolumes *volumes, AudioLine line);
/* The game's side: the sound just started on `voice` (what Snd_PlaySe returned; below 0, none) plays at its
   PORT_VOLUME_FOOTSTEPS or _HEARTBEAT, over the volume the game gives it (port/audio/sound_driver.c). From its first
   sample: the game's own volume only reaches a sound a frame after it starts, too late for a footstep. */
void port_sound_scale(int voice, int volume);

/* Sets them all (each clamped to 0 to 100), and the output moves to them */
void port_volumes_set(const PortVolumes *volumes);
/* One volume (clamped to 0 to 100), and the output moves to it */
void port_volume_set(int volume, int percent);
void port_volume_set_mute(int mute);

/* ---- The output's side (port/audio/audio_out_sdl.c), pure for the tests ------------------------------------------ */
/* current moved toward target by at most `most` */
float port_volume_step(float current, float target, float most);
/* frames of interleaved float samples scaled by a gain that moves from *current toward target by `per_frame` each
   frame (a ramp, no jump), *current left where it got to */
void port_volume_ramp(float *samples, size_t frames, int channels, float *current, float target, float per_frame);

#ifdef __cplusplus
}
#endif

#endif
