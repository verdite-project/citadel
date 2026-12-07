/* Sony's PSS movie files (port/movie/pss.c): an MPEG-2 program stream whose packs are split into PES packets,
   video in stream 0xE0 and the sound in private stream 1 (0xBD) behind a 4-byte sub-stream id. Pure: no I/O. */
#ifndef PORT_PSS_H
#define PORT_PSS_H

#include <stddef.h>
#include <stdint.h>

#define PSS_VIDEO_STREAM 0xE0
#define PSS_PRIVATE_STREAM 0xBD
#define PSS_AUDIO_SUB_ID 0xFFA00000u /* the private stream's sound (an ADS stream, port/include/port/ads.h) */

typedef struct {
    uint8_t stream_id;
    uint32_t sub_id; /* the private stream's first 4 payload bytes, big-endian; 0 for the others */
    const uint8_t *payload; /* after the sub-stream id, for a private stream */
    size_t size;
} PssPacket;

typedef enum {
    PSS_PACKET,    /* *out is the next packet */
    PSS_NEED_MORE, /* the bytes from *at hold no whole packet yet: add more and call again */
    PSS_END,       /* the program end code */
    PSS_BAD        /* not a program stream at *at */
} PssResult;

/* Reads the next PES packet from bytes[*at..size), skipping pack and system headers and padding, and moves *at
   past it (not on PSS_NEED_MORE). */
PssResult pss_next_packet(const uint8_t *bytes, size_t size, size_t *at, PssPacket *out);

#endif
