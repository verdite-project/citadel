/* The effects mixer's menu sounds (port/audio/se_player.c: se_player_start_menu, se_player_menu_mix), on a small
   made-up bank (the layout of se_bank_test's): a menu sound mixed onto the menu's own line at its volumes, the game's
   slots and line untouched, the oldest of the menu's slots given up, a sound that ends, and starts that find nothing.
   And the game's sounds: a stopped one dying away by its envelope with its slot free, and the room's reverb. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/audio_out.h"
#include "port/iop.h"
#include "port/platform.h"
#include "port/se_player.h"

static int failures;

#define MENU_MARGIN (AUDIO_OUT_RATE_HZ * 70 / 1000) /* se_player.c's MENU_TARGET_FRAMES */

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

/* ---- Stand-ins: the IOP's memory, and an output that keeps what each line was given ---- */
static uint8_t iop_ram[IOP_RAM_SIZE];
uint8_t *port_iop_ram(void) { return iop_ram; }

static size_t put_frames[AUDIO_LINES];
static int32_t put_left, put_right; /* the largest sample each side, over every put on the menu's line */
static int32_t put_effect;         /* the same on the effects' line, left */
static int32_t put_last;           /* the largest left sample of the last put there */

int port_audio_out_open(void) { return 1; }
int port_audio_out_is_open(void) { return 1; }
size_t port_audio_out_queued_frames(AudioLine line) {
    (void)line;
    return 0;
}
void port_audio_out_put(AudioLine line, const int16_t *frames, size_t count) {
    put_frames[line] += count;
    put_last = line == AUDIO_LINE_EFFECTS ? 0 : put_last;
    for (size_t i = 0; line == AUDIO_LINE_EFFECTS && i < count; i++) {
        put_last = frames[2 * i] > put_last ? frames[2 * i] : put_last;
        put_effect = frames[2 * i] > put_effect ? frames[2 * i] : put_effect;
    }
    for (size_t i = 0; line == AUDIO_LINE_MENU && i < count; i++) {
        put_left = frames[2 * i] > put_left ? frames[2 * i] : put_left;
        put_right = frames[2 * i + 1] > put_right ? frames[2 * i + 1] : put_right;
    }
}
void port_audio_out_clear(AudioLine line) { (void)line; }
float port_audio_out_gain(AudioLine line) {
    (void)line;
    return 1.0f;
}
void port_audio_out_set_gain(AudioLine line, float gain) {
    (void)line;
    (void)gain;
}
void port_audio_out_set_ratio(AudioLine line, double ratio) {
    (void)line;
    (void)ratio;
}
void port_audio_out_pause(int paused) { (void)paused; }
void port_log(const char *format, ...) { (void)format; }

/* ---- The bank ---- */
#define SQ_IOP 0x1000u
#define HD_IOP 0x2000u
#define BD_IOP 0x3000u

static void put16(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v) {
    put16(p, v);
    put16(p + 2, v >> 16);
}

/* Set 0, sequence 0: key 0 at full velocity, at once, then the end */
static void make_sq(uint8_t *sq) {
    static const uint8_t events[] = {0x00, 0x90, 0x00, 0x00, 0x7F, 0x00, 0xFF};

    put32(sq + 0x28, 0x30);
    put32(sq + 0x30 + 0x0C, 1);
    sq[0x30 + 0x14] = 127;
    sq[0x30 + 0x15] = 64;
    put16(sq + 0x30 + 0x16, 1000);
    put32(sq + 0x30 + 0x20, 0x40); /* set 0, at 0x70 */
    put32(sq + 0x70, 1);
    sq[0x70 + 8] = 127;
    sq[0x70 + 9] = 64;
    put32(sq + 0x70 + 0x10, 0x60); /* sequence 0, at 0x90 */
    put32(sq + 0x90, 0x20);        /* its events at 0xB0 */
    sq[0x90 + 4] = 127;
    sq[0x90 + 5] = 64;
    put32(sq + 0x90 + 8, sizeof(events));
    memcpy(sq + 0xB0, events, sizeof(events));
}

/* One sample at the bank's start, 48 kHz; channel 0's one timbre covers key 0 */
static void make_hd(uint8_t *hd) {
    put32(hd + 0x30, 0x50);  /* the sample table */
    put32(hd + 0x34, 0x100); /* the timbre chunk */
    put32(hd + 0x50 + 0x0C, 0);
    put32(hd + 0x50 + 0x10, 0x20);
    put32(hd + 0x70, 0);
    put16(hd + 0x70 + 4, 48000);
    put32(hd + 0x100 + 0x0C, 0);
    put32(hd + 0x100 + 0x10, 0x14); /* channel 0's set, at 0x114 */
    put32(hd + 0x114, 0);
    put32(hd + 0x114 + 4, 0x1C); /* timbre 0's list, at 0x11C */
    hd[0x11C + 5] = 0;
    hd[0x11C + 6] = 0;
    put16(hd + 0x11C + 8, 0);
    hd[0x11C + 8 + 0x0D] = 0x2F; /* heard, and sent to the room */
    put16(hd + 0x11C + 8 + 0x0E, 0x80FF);
    put16(hd + 0x11C + 8 + 0x10, 0x5FCB); /* let go: 85 ms */
}

/* Four ADPCM blocks of a loud square (shift 0, no filter: each nibble times 4096), the last one ending */
static void make_bd(uint8_t *bd) {
    for (int b = 0; b < 4; b++) {
        uint8_t *block = bd + (ptrdiff_t)16 * b;

        block[0] = 0x00;
        block[1] = b == 3 ? 0x01 : 0x00;
        memset(block + 2, 0x77, 14);
    }
}

static void load_bank(void) {
    memset(iop_ram, 0, sizeof(iop_ram));
    make_sq(iop_ram + SQ_IOP);
    make_hd(iop_ram + HD_IOP);
    make_bd(iop_ram + BD_IOP);
    CHECK(se_player_load_samples(BD_IOP, 0, 64) == 64);
    se_player_set_samples(0, 0, HD_IOP);
    se_player_set_sequences(0, SQ_IOP);
}

static void test_menu(void) {
    CHECK(se_player_start_menu(0, 0, 0, 0x3FFF, 0x3FFF) == 0); /* (no bank yet) */
    load_bank();
    CHECK(se_player_start_menu(0, 0, 1, 0x3FFF, 0x3FFF) == 0); /* (no such sequence) */
    CHECK(se_player_start_menu(SE_PLAYER_CHANNELS, 0, 0, 0x3FFF, 0x3FFF) == 0);
    CHECK(se_player_start_menu(-1, 0, 0, 0x3FFF, 0x3FFF) == 0);

    CHECK(se_player_start_menu(0, 0, 0, 0x3FFF, 0) == 1); /* left only */
    se_player_menu_mix();
    CHECK(put_frames[AUDIO_LINE_MENU] == MENU_MARGIN); /* (the line is empty here: topped up to its margin) */
    CHECK(put_left > 1000 && put_right == 0);
    CHECK(put_frames[AUDIO_LINE_EFFECTS] == 0 && se_player_playing(0) == 0); /* the game's slots see nothing */

    se_player_vblank(); /* in play the vblank mixes the menu's sounds too; the sound (56 samples) has ended */
    size_t frames = put_frames[AUDIO_LINE_MENU];
    se_player_menu_mix();
    CHECK(put_frames[AUDIO_LINE_MENU] == frames); /* ended: nothing more */

    for (int i = 0; i < SE_PLAYER_MENU_SLOTS + 2; i++) {           /* more than the slots: the oldest give theirs up */
        CHECK(se_player_start_menu(0, 0, 0, 0x7FFF, 0x2000) == 1); /* (volumes clamped) */
    }
    put_right = 0;
    se_player_menu_mix();
    CHECK(put_frames[AUDIO_LINE_MENU] == frames + MENU_MARGIN && put_right > 0);
}

/* the loudest the game's sound gets in its first vblank, at `percent` (below 0: not set), the game's volume not yet set */
static int effect_peak(int percent) {
    int slot = se_player_start(0, 0, 0, 0);

    CHECK(slot != SE_PLAYER_NO_SLOT);
    if (percent >= 0) {
        se_player_set_percent(0, slot, percent);
    }
    put_effect = 0;
    se_player_vblank();
    CHECK(se_player_playing(0) == 0); /* (56 samples: over) */
    return put_effect;
}

/* a sound's own percentage holds from its first sample, and the next sound on the slot starts at 100 */
static void test_percent(void) {
    const int full = effect_peak(-1);

    CHECK(full > 1000);
    CHECK(effect_peak(100) == full);
    CHECK(effect_peak(0) == 0);
    CHECK(abs(effect_peak(50) - full / 2) <= 1);
    CHECK(effect_peak(-1) == full);
    se_player_set_percent(0, SE_PLAYER_NO_SLOT, 0); /* (none: nothing changes) */
}

/* The made-up sound looping (a square that turns over every block, so the room, which passes no steady level, has
   something to ring with) */
static void loop_samples(void) {
    for (int b = 0; b < 4; b++) {
        uint8_t *block = iop_ram + BD_IOP + (ptrdiff_t)16 * b;

        block[1] = b == 0 ? 0x04 : b == 3 ? 0x03 : 0x00;
        memset(block + 2, b % 2 ? 0x99 : 0x77, 14);
    }
    CHECK(se_player_load_samples(BD_IOP, 0, 64) == 64);
}

static int32_t vblank_peak(void) {
    se_player_vblank();
    return put_last;
}

/* a stopped sound: its slot free at once, its note dying away over 85 ms (5.1 vblanks), at the volume it had */
static void test_stop(void) {
    int32_t full, before;
    int slot;

    loop_samples();
    slot = se_player_start(0, 0, 0, 0);
    CHECK(slot == 0);
    vblank_peak();
    full = vblank_peak();
    CHECK(full > 1000 && se_player_playing(0) == 1);
    se_player_stop(0, slot);
    CHECK(se_player_playing(0) == 0);
    se_player_stop(0, slot); /* (again: nothing) */
    before = full + 1;
    for (int v = 0; v < 5; v++) {
        const int32_t peak = vblank_peak();

        CHECK(peak < before && peak > 0);
        before = peak;
    }
    vblank_peak();
    CHECK(vblank_peak() == 0);

    /* new samples over the ones it plays cut it */
    slot = se_player_start(0, 0, 0, 0);
    vblank_peak();
    se_player_stop(0, slot);
    loop_samples();
    CHECK(vblank_peak() == 0);

    /* more stopped sounds than there are places: no harm */
    for (int i = 0; i < 100; i++) {
        slot = se_player_start(0, 0, 0, 0);
        vblank_peak();
        se_player_stop(0, slot);
    }
    CHECK(se_player_playing(0) == 0);
    for (int v = 0; v < 7; v++) {
        vblank_peak();
    }
    CHECK(vblank_peak() == 0);
}

/* in a room the sound rings on after its end, and no more once the room is gone */
static void test_reverb(void) {
    int slot;

    se_player_set_reverb(REVERB_STUDIO_LARGE, 0.3f, 0.3f);
    slot = se_player_start(0, 0, 0, 0);
    vblank_peak();
    se_player_stop(0, slot);
    for (int v = 0; v < 8; v++) {
        vblank_peak();
    }
    CHECK(vblank_peak() > 10);
    se_player_set_reverb(REVERB_OFF, 0.0f, 0.0f);
    CHECK(vblank_peak() == 0);

    /* (the menu's sounds are not in the room) */
    se_player_set_reverb(REVERB_STUDIO_LARGE, 1.0f, 1.0f);
    CHECK(se_player_start_menu(0, 0, 0, 0x3FFF, 0x3FFF) == 1);
    for (int v = 0; v < 6; v++) {
        CHECK(vblank_peak() == 0);
    }
}

int main(void) {
    test_menu();
    test_percent();
    test_stop();
    test_reverb();
    if (failures != 0) {
        fprintf(stderr, "se_player_menu: %d failed\n", failures);
        return 1;
    }
    printf("se_player_menu: all passed\n");
    return 0;
}
