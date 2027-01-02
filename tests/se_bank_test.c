/* The sound effects' banks (port/audio/se_bank.c) and the SPU's ADPCM (port/audio/spu_adpcm.c), on small made-up
   files: notes found through the sequence, timbre and sample tables, lookups that leave a file finding nothing, and
   blocks decoded. */
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "port/se_bank.h"
#include "port/spu_adpcm.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static void put16(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v) {
    put16(p, v);
    put16(p + 2, v >> 16);
}

static uint8_t sq[0x100], hd[0x300];

/* Set 0 has two sequences: the first plays key 1 at once and key 2 500 ticks (of 1000 a second) later, with a
   controller event and the end; the second plays a note on channel 2, which the bank has no timbres for. Set 1 is
   missing. */
static void make_sq(void) {
    static const uint8_t first[] = {0x00, 0x90, 0x00, 0x01, 0x7F, 0x83, 0x74, 0x90, 0x00, 0x02, 0x40,
                                    0x00, 0xB0, 0x00, 0x00, 0x07, 0x10, 0x00, 0xFF};
    static const uint8_t second[] = {0x00, 0x92, 0x00, 0x00, 0x7F, 0x00, 0xFF};

    memset(sq, 0, sizeof(sq));
    put32(sq + 0x28, 0x30); /* the chunk */
    put32(sq + 0x30 + 0x0C, 1);
    sq[0x30 + 0x14] = 127;
    sq[0x30 + 0x15] = 64;
    put16(sq + 0x30 + 0x16, 1000);
    put32(sq + 0x30 + 0x20, 0x40);        /* set 0, at 0x70 */
    put32(sq + 0x30 + 0x24, 0xFFFFFFFFu); /* set 1 */
    put32(sq + 0x70, 1);
    sq[0x70 + 8] = 127;
    sq[0x70 + 9] = 64;
    put32(sq + 0x70 + 0x10, 0x60); /* sequence 0, at 0x90 */
    put32(sq + 0x70 + 0x14, 0x70); /* sequence 1, at 0xA0 */
    put32(sq + 0x90, 0x20);        /* its events at 0xB0 */
    sq[0x90 + 4] = 127;
    sq[0x90 + 5] = 64;
    put32(sq + 0x90 + 8, sizeof(first));
    memcpy(sq + 0xB0, first, sizeof(first));
    put32(sq + 0xA0, 0x30); /* its events at 0xD0 */
    sq[0xA0 + 4] = 127;
    sq[0xA0 + 5] = 64;
    put32(sq + 0xA0 + 8, sizeof(second));
    memcpy(sq + 0xD0, second, sizeof(second));
}

/* Three samples; channel 0's one timbre covers keys 0 to 2, key k playing sample k. Key 1 sends both sides to the
   reverb, key 2 as well but on the SPU2's first half, where there is none. */
static void make_hd(void) {
    memset(hd, 0, sizeof(hd));
    put32(hd + 0x30, 0x50);  /* the sample table */
    put32(hd + 0x34, 0x100); /* the timbre chunk */
    put32(hd + 0x50 + 0x0C, 2);
    for (uint32_t i = 0; i < 3; i++) {
        static const uint32_t rates[3] = {16000, 22050, 44100};

        put32(hd + 0x50 + 0x10 + 4 * i, 0x20 + 8 * i);
        put32(hd + 0x70 + 8 * i, 0x100 * i);
        put16(hd + 0x70 + 8 * i + 4, rates[i]);
    }
    put32(hd + 0x100 + 0x0C, 0);
    put32(hd + 0x100 + 0x10, 0x14); /* channel 0's set, at 0x114 */
    put32(hd + 0x114, 0);
    put32(hd + 0x114 + 4, 0x1C); /* timbre 0's list, at 0x11C */
    hd[0x11C + 5] = 0;
    hd[0x11C + 6] = 2;
    for (int k = 0; k < 3; k++) {
        static const uint8_t outputs[3] = {0x23, 0x2F, 0x1F};
        uint8_t *entry = hd + 0x11C + 8 + (ptrdiff_t)0x32 * k;

        put16(entry, (uint32_t)k);
        entry[0x0D] = outputs[k];
        put16(entry + 0x0E, 0x80FF);
        put16(entry + 0x10, 0x5FC0 + (uint32_t)k);
    }
}

static void test_bank(void) {
    SeBankFile sq_file = {sq, sizeof(sq)}, hd_file = {hd, sizeof(hd)};
    SeNote notes[SE_BANK_MAX_NOTES];

    make_sq();
    make_hd();
    CHECK(se_bank_notes(sq_file, hd_file, 0, 0, notes, SE_BANK_MAX_NOTES) == 2);
    CHECK(notes[0].start_ms == 0 && notes[0].bd_offset == 0x100 && notes[0].rate_hz == 22050);
    CHECK(notes[0].volume_l == 0x3FFF && notes[0].volume_r == 0x3FFF);
    CHECK(notes[1].start_ms == 500 && notes[1].bd_offset == 0x200 && notes[1].rate_hz == 44100);
    CHECK(notes[1].volume_l == 0x3FFF * 0x40 / 127 && notes[1].volume_r == notes[1].volume_l);
    CHECK(notes[0].envelope.attack_decay == 0x80FF && notes[0].envelope.sustain_release == 0x5FC1);
    CHECK(notes[1].envelope.sustain_release == 0x5FC2);
    CHECK(notes[0].reverb_l == 1 && notes[0].reverb_r == 1);
    CHECK(notes[1].reverb_l == 0 && notes[1].reverb_r == 0);
    CHECK(se_bank_notes(sq_file, hd_file, 0, 0, notes, 1) == 1);

    CHECK(se_bank_notes(sq_file, hd_file, 0, 1, notes, SE_BANK_MAX_NOTES) == 0); /* no channel 2 */
    CHECK(se_bank_notes(sq_file, hd_file, 1, 0, notes, SE_BANK_MAX_NOTES) == 0); /* no set 1 */
    CHECK(se_bank_notes(sq_file, hd_file, 2, 0, notes, SE_BANK_MAX_NOTES) == 0);
    CHECK(se_bank_notes(sq_file, hd_file, 0, 2, notes, SE_BANK_MAX_NOTES) == 0);
    CHECK(se_bank_notes(sq_file, hd_file, 0, 0xFFFFFFFFu, notes, SE_BANK_MAX_NOTES) == 0);

    /* cut short: the events, the tables */
    sq_file.size = 0xB8;
    CHECK(se_bank_notes(sq_file, hd_file, 0, 0, notes, SE_BANK_MAX_NOTES) == 0);
    sq_file.size = 0x2A;
    CHECK(se_bank_notes(sq_file, hd_file, 0, 0, notes, SE_BANK_MAX_NOTES) == 0);
    sq_file.size = sizeof(sq);
    hd_file.size = 0x11C + 8 + 0x32 + 0x12; /* key 1's sample and envelope are there, key 2's are not */
    CHECK(se_bank_notes(sq_file, hd_file, 0, 0, notes, SE_BANK_MAX_NOTES) == 1);
    hd_file.size--;
    CHECK(se_bank_notes(sq_file, hd_file, 0, 0, notes, SE_BANK_MAX_NOTES) == 0);

    /* offsets that point out of the files */
    hd_file.size = sizeof(hd);
    put32(hd + 0x34, 0xFFFFFF00u);
    CHECK(se_bank_notes(sq_file, hd_file, 0, 0, notes, SE_BANK_MAX_NOTES) == 0);
    make_hd();
    put32(sq + 0x90 + 8, 0x7FFFFFFFu); /* the events' size */
    CHECK(se_bank_notes(sq_file, hd_file, 0, 0, notes, SE_BANK_MAX_NOTES) == 0);
    make_sq();
    put32(sq + 0x30 + 0x0C, 0xFFFFFFFFu); /* a set count past the file */
    CHECK(se_bank_notes(sq_file, hd_file, 0, 0, notes, SE_BANK_MAX_NOTES) == 2);
    CHECK(se_bank_notes(sq_file, hd_file, 0x3FFFFFFFu, 0, notes, SE_BANK_MAX_NOTES) == 0);
}

static void test_adpcm(void) {
    uint8_t block[SPU_ADPCM_BLOCK_BYTES] = {0x0C, SPU_ADPCM_END | SPU_ADPCM_REPEAT, 0x21, 0xF0};
    SpuAdpcmHistory history = {0, 0};
    int16_t out[SPU_ADPCM_BLOCK_SAMPLES];

    /* shift 12, no filter: the nibbles themselves */
    CHECK(spu_adpcm_decode(block, &history, out) == (SPU_ADPCM_END | SPU_ADPCM_REPEAT));
    CHECK(out[0] == 1 && out[1] == 2 && out[2] == 0 && out[3] == -1 && out[27] == 0);
    CHECK(history.old == 0 && history.older == 0);

    /* filter 1: 60/64 of the sample before */
    memset(block, 0, sizeof(block));
    block[0] = 0x1C;
    history.old = 64;
    history.older = 0;
    spu_adpcm_decode(block, &history, out);
    CHECK(out[0] == 60 && out[1] == 56);

    /* clamped to 16 bits */
    block[0] = 0x10;
    block[2] = 0x07;
    history.old = 32767;
    spu_adpcm_decode(block, &history, out);
    CHECK(out[0] == 32767);

    /* past the table: filter 5 as 0, shift 13 as 9 */
    block[0] = 0x5D;
    block[2] = 0x01;
    history.old = 1000;
    spu_adpcm_decode(block, &history, out);
    CHECK(out[0] == 4096 >> 9);
}

/* Block i of a made-up sound: shift 12, no filter, every sample i + 1; with the given flags */
static void make_block(uint8_t *block, int i, int flags) {
    memset(block, (i + 1) * 0x11, SPU_ADPCM_BLOCK_BYTES);
    block[0] = 0x0C;
    block[1] = (uint8_t)flags;
}

/* The block each of the next `count` samples came from (its value - 1), or -1 once the sound has ended. */
static int take_blocks(SpuAdpcmReader *reader, int count, int *blocks) {
    int16_t sample;

    for (int i = 0; i < count; i++) {
        blocks[i] = spu_adpcm_reader_take(reader, &sample) ? sample - 1 : -1;
    }
    return count;
}

static void test_reader(void) {
    uint8_t memory[4 * SPU_ADPCM_BLOCK_BYTES];
    int blocks[5 * SPU_ADPCM_BLOCK_SAMPLES];
    SpuAdpcmReader reader;

    /* blocks 1 and 2 repeat: 0 1 2 1 2 ... */
    make_block(memory, 0, 0);
    make_block(memory + 16, 1, SPU_ADPCM_LOOP_START);
    make_block(memory + 32, 2, SPU_ADPCM_END | SPU_ADPCM_REPEAT);
    make_block(memory + 48, 3, 0);
    spu_adpcm_reader_start(&reader, memory, sizeof(memory), 0);
    take_blocks(&reader, 5 * SPU_ADPCM_BLOCK_SAMPLES, blocks);
    CHECK(blocks[0] == 0 && blocks[27] == 0 && blocks[28] == 1 && blocks[56] == 2 && blocks[84] == 1 &&
          blocks[112] == 2);

    /* END alone: two blocks, then nothing */
    make_block(memory + 16, 1, SPU_ADPCM_END);
    spu_adpcm_reader_start(&reader, memory, sizeof(memory), 0);
    take_blocks(&reader, 3 * SPU_ADPCM_BLOCK_SAMPLES, blocks);
    CHECK(blocks[55] == 1 && blocks[56] == -1 && blocks[83] == -1);

    /* no END: up to the memory's end; a start past it ends at once */
    make_block(memory + 16, 1, 0);
    make_block(memory + 32, 2, 0);
    spu_adpcm_reader_start(&reader, memory, sizeof(memory), 32);
    take_blocks(&reader, 3 * SPU_ADPCM_BLOCK_SAMPLES, blocks);
    CHECK(blocks[0] == 2 && blocks[28] == 3 && blocks[56] == -1);
    spu_adpcm_reader_start(&reader, memory, sizeof(memory), sizeof(memory) - 8);
    take_blocks(&reader, 1, blocks);
    CHECK(blocks[0] == -1);
}

int main(void) {
    test_bank();
    test_adpcm();
    test_reader();
    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    puts("se_bank: ok");
    return 0;
}
