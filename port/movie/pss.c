/* Sony's PSS movie files (port/include/port/pss.h): MPEG-2 program stream packs (ISO 13818-1 2.5.3). */
#include "port/pss.h"

#define PACK_START 0xBA
#define SYSTEM_HEADER 0xBB
#define PROGRAM_END 0xB9
#define PACK_HEADER_BYTES 14
#define PES_HEADER_BYTES 9 /* the start code, stream id, length, two flag bytes, header data length */
#define SUB_ID_BYTES 4

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

/* One PES packet at p, `length` bytes after its first 6. */
static PssResult read_pes(const uint8_t *p, size_t length, PssPacket *out) {
    size_t header;

    if (length < PES_HEADER_BYTES - 6 || (p[6] & 0xC0) != 0x80) {
        return PSS_BAD; /* not an MPEG-2 PES header */
    }
    header = PES_HEADER_BYTES + p[8];
    if (header > length + 6) {
        return PSS_BAD;
    }
    out->stream_id = p[3];
    out->sub_id = 0;
    out->payload = p + header;
    out->size = length + 6 - header;
    if (out->stream_id == PSS_PRIVATE_STREAM) {
        if (out->size < SUB_ID_BYTES) {
            return PSS_BAD;
        }
        out->sub_id = be32(out->payload);
        out->payload += SUB_ID_BYTES;
        out->size -= SUB_ID_BYTES;
    }
    return PSS_PACKET;
}

PssResult pss_next_packet(const uint8_t *bytes, size_t size, size_t *at, PssPacket *out) {
    size_t pos = *at;

    for (;;) {
        const uint8_t *p = bytes + pos;
        size_t left = size - pos;
        size_t length;

        if (left < 4) {
            return PSS_NEED_MORE;
        }
        if (p[0] != 0 || p[1] != 0 || p[2] != 1) {
            return PSS_BAD;
        }
        if (p[3] == PROGRAM_END) {
            *at = pos + 4;
            return PSS_END;
        }
        if (p[3] == PACK_START) {
            if (left < PACK_HEADER_BYTES) {
                return PSS_NEED_MORE;
            }
            if ((p[4] & 0xC0) != 0x40) {
                return PSS_BAD; /* an MPEG-1 pack */
            }
            if (left < PACK_HEADER_BYTES + (size_t)(p[13] & 7)) {
                return PSS_NEED_MORE; /* its stuffing bytes are not all here */
            }
            pos += PACK_HEADER_BYTES + (p[13] & 7);
            continue;
        }
        if (p[3] < SYSTEM_HEADER) {
            return PSS_BAD; /* a video start code: not a program stream's packet */
        }
        if (left < 6) {
            return PSS_NEED_MORE;
        }
        length = ((size_t)p[4] << 8) | p[5];
        if (left < 6 + length) {
            return PSS_NEED_MORE;
        }
        if (p[3] == PSS_VIDEO_STREAM || p[3] == PSS_PRIVATE_STREAM) {
            PssResult result = read_pes(p, length, out);

            if (result == PSS_PACKET) {
                *at = pos + 6 + length;
            }
            return result;
        }
        pos += 6 + length; /* the system header, padding and the streams the movies do not use */
    }
}
