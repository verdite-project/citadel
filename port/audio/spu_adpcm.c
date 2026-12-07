/* Sony's SPU ADPCM (port/include/port/spu_adpcm.h). A block is a header byte (shift in the low nibble, filter in the
   high), a flags byte, and 28 4-bit samples, low nibble first. Each sample is the nibble shifted into the top of 16
   bits and down by `shift`, plus the filter's share of the two before it (coefficients in 64ths). */
#include <string.h>

#include "port/spu_adpcm.h"

static const int filter_pos[5] = {0, 60, 115, 98, 122};
static const int filter_neg[5] = {0, 0, -52, -55, -60};

static int16_t clamp16(int32_t value) {
    if (value > 32767) {
        return 32767;
    }
    if (value < -32768) {
        return -32768;
    }
    return (int16_t)value;
}

int spu_adpcm_decode(const uint8_t block[SPU_ADPCM_BLOCK_BYTES], SpuAdpcmHistory *history,
                     int16_t out[SPU_ADPCM_BLOCK_SAMPLES]) {
    int shift = block[0] & 0x0F, filter = block[0] >> 4;
    int pos, neg;

    if (shift > 12) {
        shift = 9;
    }
    if (filter > 4) {
        filter = 0;
    }
    pos = filter_pos[filter];
    neg = filter_neg[filter];
    for (int i = 0; i < SPU_ADPCM_BLOCK_SAMPLES; i++) {
        int nibble = (block[2 + i / 2] >> ((i & 1) * 4)) & 0x0F;
        int32_t sample = (nibble >= 8 ? nibble - 16 : nibble) * 4096 >> shift;

        sample += (history->old * pos + history->older * neg + 32) >> 6;
        out[i] = clamp16(sample);
        history->older = history->old;
        history->old = out[i];
    }
    return block[1];
}

void spu_adpcm_reader_start(SpuAdpcmReader *reader, const uint8_t *memory, size_t size, size_t start) {
    memset(reader, 0, sizeof(*reader));
    reader->memory = memory;
    reader->size = size;
    reader->block = start;
    reader->loop_start = start;
    reader->next = SPU_ADPCM_BLOCK_SAMPLES; /* the first take decodes the first block */
    reader->flags = -1;
}

/* After a block has been played: where the next one is; 0 when the sound ends there. */
static int next_block(SpuAdpcmReader *reader) {
    if (reader->flags < 0) {
        return 1;
    }
    if ((reader->flags & SPU_ADPCM_END) == 0) {
        reader->block += SPU_ADPCM_BLOCK_BYTES;
        return 1;
    }
    if ((reader->flags & SPU_ADPCM_REPEAT) != 0) {
        reader->block = reader->loop_start;
        return 1;
    }
    return 0;
}

int spu_adpcm_reader_take(SpuAdpcmReader *reader, int16_t *out) {
    if (reader->ended) {
        return 0;
    }
    if (reader->next == SPU_ADPCM_BLOCK_SAMPLES) {
        if (!next_block(reader) || reader->size < SPU_ADPCM_BLOCK_BYTES ||
            reader->block > reader->size - SPU_ADPCM_BLOCK_BYTES) {
            reader->ended = 1;
            return 0;
        }
        reader->flags = spu_adpcm_decode(reader->memory + reader->block, &reader->history, reader->pcm);
        if ((reader->flags & SPU_ADPCM_LOOP_START) != 0) {
            reader->loop_start = reader->block;
        }
        reader->next = 0;
    }
    *out = reader->pcm[reader->next++];
    return 1;
}
