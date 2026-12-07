/* The areas' music (port/audio/bgm_player.c), with no sound output: the tracks a port takes and refuses, and the
   status the driver answers as the music is loaded, started, ends, fades and stops. */
#include <stdio.h>
#include <string.h>

#include "port/bgm_player.h"
#include "port/spu_adpcm.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static uint8_t track[BGM_PLAYER_TRACK_BYTES + 16];

/* `blocks` blocks of silence, the last with the given flags; the first flagged as the loop's start */
static void make_track(int blocks, int last_flags) {
    memset(track, 0, sizeof(track));
    track[1] = SPU_ADPCM_LOOP_START;
    track[(blocks - 1) * SPU_ADPCM_BLOCK_BYTES + 1] |= (uint8_t)last_flags;
}

static void run_vblanks(int count) {
    for (int i = 0; i < count; i++) {
        bgm_player_vblank();
    }
}

int main(void) {
    CHECK(bgm_player_status() == BGM_STATUS_IDLE);
    CHECK(!bgm_player_set_track(4, track, 16, 24000, 0x3FFF, 0x3FFF));
    CHECK(!bgm_player_set_track(-1, track, 16, 24000, 0x3FFF, 0x3FFF));
    CHECK(!bgm_player_set_track(0, track, BGM_PLAYER_TRACK_BYTES + 16, 24000, 0x3FFF, 0x3FFF));
    CHECK(!bgm_player_set_track(0, track, 16, 0, 0x3FFF, 0x3FFF));

    /* two blocks (56 samples at 24 kHz) end within the first vblank */
    make_track(2, SPU_ADPCM_END);
    CHECK(bgm_player_set_track(0, track, 2 * SPU_ADPCM_BLOCK_BYTES, 24000, 0, 0x3FFF));
    bgm_player_prepare();
    CHECK(bgm_player_status() == BGM_STATUS_READY);
    bgm_player_start();
    CHECK(bgm_player_status() == BGM_STATUS_PLAYING);
    run_vblanks(1);
    CHECK(bgm_player_status() == BGM_STATUS_FINISHED);
    bgm_player_stop();
    CHECK(bgm_player_status() == BGM_STATUS_IDLE);

    /* a looping track plays on until stopped; a fade takes about a second */
    make_track(4, SPU_ADPCM_END | SPU_ADPCM_REPEAT);
    CHECK(bgm_player_set_track(1, track, 4 * SPU_ADPCM_BLOCK_BYTES, 24000, 0x3FFF, 0));
    bgm_player_prepare();
    bgm_player_start();
    run_vblanks(600);
    CHECK(bgm_player_status() == BGM_STATUS_PLAYING);
    bgm_player_fade_out();
    run_vblanks(30);
    CHECK(bgm_player_status() == BGM_STATUS_PLAYING);
    run_vblanks(31);
    CHECK(bgm_player_status() == BGM_STATUS_IDLE);

    /* stopped, nothing is set: starting finds nothing to play */
    bgm_player_start();
    CHECK(bgm_player_status() == BGM_STATUS_FINISHED);

    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    puts("bgm_player: ok");
    return 0;
}
