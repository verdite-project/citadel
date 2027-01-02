/* The sound effects' banks (port/audio/se_bank.c), as the game's IOP sound driver reads them: a sequence file (.sq)
   whose sets hold short sequences, and a header file (.hd) whose timbre chunk ("Setb") and sample table ("Vagi")
   lead each note to a sample in the sample data (.bd, in the SPU's memory), its envelope and whether it is heard in the
   room's reverb.

   A sequence's events: a delta time (a MIDI-style variable-length number, in ticks of the chunk's time base), then
   a status byte; 0x9n is a note-on (timbre, key, velocity) on channel n, 0xFF the end. In a sound-effect bank the key
   picks an entry of the timbre's list, not a pitch.

   Every offset and count is read from data the game loaded from the disc: all are bounds-checked against the file's
   size, and a lookup that leaves the file finds nothing. Pure: no I/O. */
#ifndef PORT_SE_BANK_H
#define PORT_SE_BANK_H

#include <stddef.h>
#include <stdint.h>

#include "port/envelope.h"

typedef struct {
    const uint8_t *bytes;
    size_t size;
} SeBankFile;

/* One note a sequence plays: when, which sample, how loud, how it rises and dies away. */
typedef struct {
    uint32_t start_ms;   /* from the sequence's start */
    uint32_t bd_offset;  /* the sample's first byte in the .bd data */
    uint32_t rate_hz;    /* the sample's rate */
    uint16_t volume_l;   /* 0 to 0x3FFF: the sequence file's chunk, set and sequence volumes and pans, with velocity */
    uint16_t volume_r;
    EnvelopeShape envelope;
    uint8_t reverb_l; /* 1: this side is sent to the room too (port/include/port/reverb.h) */
    uint8_t reverb_r;
} SeNote;

#define SE_BANK_MAX_NOTES 8 /* the most notes one sequence gives; the game's have three at most */

/* The notes of sequence `seq` in set `set` of the .sq file, looked up in the .hd file. Returns how many (at most
   max_notes); 0 when the sequence is not there or plays nothing. */
size_t se_bank_notes(SeBankFile sq, SeBankFile hd, uint32_t set, uint32_t seq, SeNote *notes, size_t max_notes);

#endif
