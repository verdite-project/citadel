/* The sound effects' banks (port/include/port/se_bank.h). The layouts are those the game's own Bgm_Play and
   Bgm_FindTrack read (src/game/sound/bgm.c), which use the same Sony formats; the volume and pan arithmetic is
   Bgm_Play's. */
#include <stdlib.h>
#include <string.h>

#include "port/se_bank.h"

#define NONE 0xFFFFFFFFu

/* the sequence file */
#define SQ_CHUNK 0x28          /* offset of the sequence chunk */
#define CHUNK_MAX_INDEX 0x0C   /* (in the sequence chunk, and in the .hd file's chunks) */
#define CHUNK_VOLUME 0x14
#define CHUNK_PAN 0x15
#define CHUNK_TICKS_PER_S 0x16 /* the time base: 1000 in the game's files */
#define CHUNK_SETS 0x20        /* offsets of the sets, from the chunk */
#define SET_MAX_INDEX 0x00
#define SET_VOLUME 0x08
#define SET_PAN 0x09
#define SET_SEQS 0x10 /* offsets of the sequences, from the chunk */
#define SEQ_DATA 0x00 /* offset of the events, from the sequence's record */
#define SEQ_VOLUME 0x04
#define SEQ_PAN 0x05
#define SEQ_SIZE 0x08

/* the header file */
#define HD_SAMPLES 0x30 /* offset of the sample table ("Vagi") */
#define HD_TIMBRES 0x34 /* offset of the timbre chunk ("Setb") */
#define CHUNK_OFFSETS 0x10
#define TIMBRE_SET_MAX_INDEX 0x00
#define TIMBRE_SET_LISTS 0x04 /* offsets of the timbre lists, from the timbre chunk */
#define TIMBRE_FIRST_KEY 0x05 /* (in the list's header) the keys it covers, an entry each */
#define TIMBRE_LAST_KEY 0x06
#define TIMBRE_ENTRIES 0x08
#define TIMBRE_BYTES 0x32
#define TIMBRE_SAMPLE 0x00 /* (in an entry) */
#define TIMBRE_OUTPUTS 0x0D
#define TIMBRE_ATTACK_DECAY 0x0E
#define TIMBRE_SUSTAIN_RELEASE 0x10
/* TIMBRE_OUTPUTS: which reverb sends are on, and which of the SPU2's two halves may play the note (none: either). Only
   the second half's effect unit is ever set, so a note of the first half is dry whatever it sends. */
#define OUTPUT_REVERB_L 0x04
#define OUTPUT_REVERB_R 0x08
#define OUTPUT_HALVES 0x30
#define OUTPUT_SECOND_HALF 0x20
#define SAMPLE_DATA 0x00 /* in the .bd data */
#define SAMPLE_RATE 0x04

#define STATUS_NOTE_ON 0x90
#define STATUS_END 0xFF
#define FULL_VOLUME 0x3FFF
#define MAX_VOLUME_SQUARED INT64_C(16129) /* 127 x 127: the set's and sequence's volumes, both full */

static int read_u8(SeBankFile file, uint32_t at, uint8_t *out) {
    if (at >= file.size) {
        return 0;
    }
    *out = file.bytes[at];
    return 1;
}

static int read_u16(SeBankFile file, uint32_t at, uint16_t *out) {
    if (file.size < 2 || at > file.size - 2) {
        return 0;
    }
    *out = (uint16_t)(file.bytes[at] | file.bytes[at + 1] << 8);
    return 1;
}

static int read_u32(SeBankFile file, uint32_t at, uint32_t *out) {
    if (file.size < 4 || at > file.size - 4) {
        return 0;
    }
    *out = (uint32_t)file.bytes[at] | (uint32_t)file.bytes[at + 1] << 8 | (uint32_t)file.bytes[at + 2] << 16 |
           (uint32_t)file.bytes[at + 3] << 24;
    return 1;
}

/* Entry `index` of an offset table at `table` (indexes 0 to the max_index at max_at), added to `base`: the place it
   names, or NONE. */
static uint32_t table_entry(SeBankFile file, uint32_t max_at, uint32_t table, uint32_t index, uint32_t base) {
    uint32_t max_index, offset;

    if (table >= file.size || !read_u32(file, max_at, &max_index) || index > max_index || index > (file.size - table) / 4 ||
        !read_u32(file, table + index * 4, &offset) || offset == NONE || offset >= file.size - base) {
        return NONE;
    }
    return base + offset;
}

/* Bgm_Play's volume and pan: the side away from the pan scaled down, in 64ths. */
static void pan_volume(int volume, int pan, int *left, int *right) {
    *left = *right = volume;
    if (pan >= 0) {
        if (pan < 0x41) {
            *left = volume * pan >> 6;
        } else {
            *right = volume * (0x7F - pan) >> 6;
        }
    } else if (pan >= -0x40) {
        *left = volume * pan >> 6;
    } else {
        *right = volume * (-0x7F - pan) >> 6;
    }
}

/* A MIDI-style variable-length number at *at (4 bytes at most); moves *at past it. */
static int read_delta(SeBankFile file, uint32_t end, uint32_t *at, uint32_t *out) {
    uint32_t value = 0;

    for (int i = 0; i < 4; i++) {
        uint8_t byte;

        if (*at >= end || !read_u8(file, *at, &byte)) {
            return 0;
        }
        *at += 1;
        value = value << 7 | (byte & 0x7F);
        if ((byte & 0x80) == 0) {
            *out = value;
            return 1;
        }
    }
    return 0;
}

/* The bytes a controller event takes, its status byte included (Bgm_Play's table, by the event's fourth byte); 0
   for one it does not know. */
static uint32_t controller_bytes(uint8_t kind) {
    switch (kind) {
    case 7:
    case 12:
    case 13:
    case 16:
    case 17:
        return 5;
    case 14:
    case 15:
        return 6;
    case 18:
    case 32:
    case 33:
    case 34:
        return 4;
    default:
        return 0;
    }
}

/* What the timbre's entry at `entry` says of a note apart from its sample */
static int read_timbre(SeBankFile hd, uint32_t entry, SeNote *note) {
    uint8_t outputs;
    int heard;

    if (!read_u8(hd, entry + TIMBRE_OUTPUTS, &outputs) ||
        !read_u16(hd, entry + TIMBRE_ATTACK_DECAY, &note->envelope.attack_decay) ||
        !read_u16(hd, entry + TIMBRE_SUSTAIN_RELEASE, &note->envelope.sustain_release)) {
        return 0;
    }
    heard = (outputs & OUTPUT_HALVES) == 0 || (outputs & OUTPUT_SECOND_HALF) != 0;
    note->reverb_l = heard && (outputs & OUTPUT_REVERB_L) != 0;
    note->reverb_r = heard && (outputs & OUTPUT_REVERB_R) != 0;
    return 1;
}

/* The sample a note plays: channel n's timbre set in the .hd file, the timbre's list, the key's entry, the sample. */
static int find_sample(SeBankFile hd, uint32_t channel, uint32_t timbre, uint32_t key, SeNote *note) {
    uint32_t timbres, samples, set, list, entry, sample;
    uint8_t first, last;
    uint16_t index, rate;

    if (!read_u32(hd, HD_TIMBRES, &timbres) || !read_u32(hd, HD_SAMPLES, &samples) || timbres >= hd.size ||
        samples >= hd.size) {
        return 0;
    }
    set = table_entry(hd, timbres + CHUNK_MAX_INDEX, timbres + CHUNK_OFFSETS, channel, timbres);
    if (set == NONE) {
        return 0;
    }
    list = table_entry(hd, set + TIMBRE_SET_MAX_INDEX, set + TIMBRE_SET_LISTS, timbre, timbres);
    if (list == NONE || !read_u8(hd, list + TIMBRE_FIRST_KEY, &first) ||
        !read_u8(hd, list + TIMBRE_LAST_KEY, &last) || key < first || key > last) {
        return 0;
    }
    entry = list + TIMBRE_ENTRIES + (key - first) * TIMBRE_BYTES;
    if (!read_u16(hd, entry + TIMBRE_SAMPLE, &index) || !read_timbre(hd, entry, note)) {
        return 0;
    }
    sample = table_entry(hd, samples + CHUNK_MAX_INDEX, samples + CHUNK_OFFSETS, index, samples);
    if (sample == NONE || !read_u32(hd, sample + SAMPLE_DATA, &note->bd_offset) ||
        !read_u16(hd, sample + SAMPLE_RATE, &rate) || rate == 0) {
        return 0;
    }
    note->rate_hz = rate;
    return 1;
}

static uint16_t side_volume(int64_t chunk, int64_t set, int64_t seq, int velocity) {
    int64_t volume = chunk * set * seq / MAX_VOLUME_SQUARED * velocity / 127;

    volume = llabs(volume);
    return (uint16_t)(volume > FULL_VOLUME ? FULL_VOLUME : volume);
}

size_t se_bank_notes(SeBankFile sq, SeBankFile hd, uint32_t set, uint32_t seq, SeNote *notes, size_t max_notes) {
    uint32_t chunk, set_at, seq_at, data, size, end, at, ticks = 0;
    uint16_t ticks_per_s;
    uint8_t byte;
    int chunk_l, chunk_r, set_l, set_r, seq_l, seq_r;
    size_t count = 0;

    if (!read_u32(sq, SQ_CHUNK, &chunk) || chunk >= sq.size) {
        return 0;
    }
    set_at = table_entry(sq, chunk + CHUNK_MAX_INDEX, chunk + CHUNK_SETS, set, chunk);
    if (set_at == NONE) {
        return 0;
    }
    seq_at = table_entry(sq, set_at + SET_MAX_INDEX, set_at + SET_SEQS, seq, chunk);
    if (seq_at == NONE || !read_u32(sq, seq_at + SEQ_DATA, &data) || !read_u32(sq, seq_at + SEQ_SIZE, &size) ||
        data >= sq.size - seq_at || size > sq.size - seq_at - data) {
        return 0;
    }
    if (!read_u16(sq, chunk + CHUNK_TICKS_PER_S, &ticks_per_s) || ticks_per_s == 0) {
        ticks_per_s = 1000;
    }
    {
        uint8_t v[3];
        uint8_t p[3];

        if (!read_u8(sq, chunk + CHUNK_VOLUME, &v[0]) || !read_u8(sq, chunk + CHUNK_PAN, &p[0]) ||
            !read_u8(sq, set_at + SET_VOLUME, &v[1]) || !read_u8(sq, set_at + SET_PAN, &p[1]) ||
            !read_u8(sq, seq_at + SEQ_VOLUME, &v[2]) || !read_u8(sq, seq_at + SEQ_PAN, &p[2])) {
            return 0;
        }
        pan_volume(v[0] * FULL_VOLUME / 127, (int8_t)p[0], &chunk_l, &chunk_r);
        pan_volume(v[1], (int8_t)p[1], &set_l, &set_r);
        pan_volume(v[2], (int8_t)p[2], &seq_l, &seq_r);
    }
    at = seq_at + data;
    end = at + size;
    while (at < end && count < max_notes) {
        uint32_t delta;
        uint8_t status;

        if (!read_delta(sq, end, &at, &delta) || !read_u8(sq, at, &status) || status == STATUS_END) {
            break;
        }
        ticks += delta;
        if ((status & 0xF0) == STATUS_NOTE_ON || (status & 0xF0) == 0x80) {
            uint8_t timbre, key, velocity;
            SeNote *note = &notes[count];

            if (end - at < 4 || !read_u8(sq, at + 1, &timbre) || !read_u8(sq, at + 2, &key) ||
                !read_u8(sq, at + 3, &velocity)) {
                break;
            }
            at += 4;
            if ((status & 0xF0) != STATUS_NOTE_ON || velocity == 0 ||
                !find_sample(hd, status & 0x0F, timbre, key, note)) {
                continue;
            }
            note->start_ms = (uint32_t)((uint64_t)ticks * 1000 / ticks_per_s);
            note->volume_l = side_volume(chunk_l, set_l, seq_l, velocity);
            note->volume_r = side_volume(chunk_r, set_r, seq_r, velocity);
            count++;
            continue;
        }
        if (!read_u8(sq, at + 3, &byte) || controller_bytes(byte) == 0) {
            break;
        }
        at += controller_bytes(byte);
    }
    return count;
}
