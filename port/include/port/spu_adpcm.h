/* The SPU's sound data (port/audio/spu_adpcm.c): Sony's 4-bit ADPCM, in 16-byte blocks of 28 samples. The sound
   effects' banks (.bd files) hold their samples this way. Pure: no I/O. */
#ifndef PORT_SPU_ADPCM_H
#define PORT_SPU_ADPCM_H

#include <stdint.h>

#define SPU_ADPCM_BLOCK_BYTES 16
#define SPU_ADPCM_BLOCK_SAMPLES 28

/* A block's flags (its second byte) */
#define SPU_ADPCM_END 0x01        /* the last block: the voice ends, or jumps to the loop start */
#define SPU_ADPCM_REPEAT 0x02     /* with END: jump to the loop start instead of ending */
#define SPU_ADPCM_LOOP_START 0x04 /* where a repeat jumps to */

/* The two samples before the next block, which its filter reads. Zero at the start of a sound. */
typedef struct {
    int32_t older, old;
} SpuAdpcmHistory;

/* Decodes one block into 28 samples and moves history on. Returns the block's flags (SPU_ADPCM_*). A filter or shift
   past the SPU's table decodes as the SPU decodes it (filter 5 and up as filter 0, shift 13 and up as 9). */
int spu_adpcm_decode(const uint8_t block[SPU_ADPCM_BLOCK_BYTES], SpuAdpcmHistory *history,
                     int16_t out[SPU_ADPCM_BLOCK_SAMPLES]);

#endif
