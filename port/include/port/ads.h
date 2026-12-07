/* Sony's ADS streams (port/audio/ads.c): the "SShd" header and its 16-bit PCM data, interleaved by channel in blocks,
   as the game's streamed music (\TARGET\STA_*.ADX on the disc, despite the name) is. Pure: no I/O. */
#ifndef PORT_ADS_H
#define PORT_ADS_H

#include <stddef.h>
#include <stdint.h>

#define ADS_HEADER_BYTES 0x800 /* the data starts at the second sector */
#define ADS_MAX_INTERLEAVE 0x1000

typedef struct {
    uint32_t rate_hz;
    uint32_t interleave_bytes; /* of one channel, in each block pair */
    uint32_t data_bytes;
} AdsHeader;

/* Reads the header from the file's first bytes. Returns 1 for the kind this port plays (PCM16, 2 channels, an
   interleave of whole samples up to ADS_MAX_INTERLEAVE), 0 for anything else. */
int ads_parse_header(const uint8_t *bytes, size_t size, AdsHeader *out);

/* One block pair (interleave_bytes of left samples, then as many of right) as stereo frames, left first; returns the
   frames written (interleave_bytes / 2). */
size_t ads_deinterleave(const uint8_t *pair, uint32_t interleave_bytes, int16_t *frames);

#endif
