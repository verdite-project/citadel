/* The game's streamed music (port/include/port/music_stream.h). It reads the disc a few sectors at a time,
   de-interleaves each block pair and queues the frames, keeping about LEAD_FRAMES queued. */
#include <string.h>

#include "port/ads.h"
#include "port/audio_out.h"
#include "port/music_stream.h"
#include "port/savestate.h"
#include "port/platform.h"

#define SECTOR_BYTES 2048
#define READ_SECTORS 8
#define LEAD_FRAMES (AUDIO_OUT_RATE_HZ * 15 / 100)
#define VOLUME_FULL 0x3FFF
#define CHUNKS_PER_VBLANK                                                                                              \
    16 /* a bound, should the output stop taking frames                                                                \
        */

static struct {
    int open, loop;
    uint32_t first_lsn;  /* of the data, after the header's sector */
    uint32_t data_bytes; /* whole block pairs */
    uint32_t interleave_bytes;
    uint32_t at_bytes; /* the next byte of data to read */
    int volume[2];
} stream;

int music_stream_open(uint32_t lsn) {
    uint8_t header[SECTOR_BYTES];
    AdsHeader ads;

    music_stream_close();
    if (!port_disc_read(lsn, 1, header) || !ads_parse_header(header, sizeof(header), &ads)) {
        port_log("music: the file at sector %u is not a 16-bit stereo ADS stream", lsn);
        return 0;
    }
    if (ads.rate_hz != AUDIO_OUT_RATE_HZ || (READ_SECTORS * SECTOR_BYTES) % (ads.interleave_bytes * 2) != 0) {
        port_log("music: an ADS stream at %u Hz, interleave %u: not played", ads.rate_hz, ads.interleave_bytes);
        return 0;
    }
    stream.open = 1;
    stream.first_lsn = lsn + ADS_HEADER_BYTES / SECTOR_BYTES;
    stream.interleave_bytes = ads.interleave_bytes;
    stream.data_bytes = ads.data_bytes - ads.data_bytes % (ads.interleave_bytes * 2);
    stream.at_bytes = 0;
    port_log("music: the stream at sector %u, %u bytes", lsn, stream.data_bytes);
    return 1;
}

void music_stream_set_loop(int loop) {
    stream.loop = loop;
}

static int clamp_volume(int volume) {
    return volume < 0 ? 0 : volume > VOLUME_FULL ? VOLUME_FULL : volume;
}

void music_stream_set_volume(int left, int right) {
    stream.volume[0] = clamp_volume(left);
    stream.volume[1] = clamp_volume(right);
}

void music_stream_close(void) {
    if (stream.open) {
        port_audio_out_clear(AUDIO_LINE_MUSIC);
    }
    stream.open = 0;
}

static void apply_volume(int16_t *frames, size_t count) {
    for (size_t i = 0; i < count * 2; i++) {
        frames[i] = (int16_t)(frames[i] * stream.volume[i & 1] / VOLUME_FULL);
    }
}

enum chunk { CHUNK_QUEUED, CHUNK_END, CHUNK_FAILED };

/* Reads and queues up to READ_SECTORS of data. */
static enum chunk queue_chunk(void) {
    static uint8_t bytes[READ_SECTORS * SECTOR_BYTES];
    static int16_t frames[READ_SECTORS * SECTOR_BYTES / 2];
    uint32_t left = stream.data_bytes - stream.at_bytes;
    uint32_t chunk = left < sizeof(bytes) ? left : (uint32_t)sizeof(bytes);
    uint32_t pair = stream.interleave_bytes * 2;
    size_t count = 0;

    if (chunk == 0) {
        return CHUNK_END;
    }
    if (!port_disc_read(stream.first_lsn + stream.at_bytes / SECTOR_BYTES, (chunk + SECTOR_BYTES - 1) / SECTOR_BYTES,
                        bytes)) {
        port_log("music: the disc could not be read; the stream stops");
        return CHUNK_FAILED;
    }
    for (uint32_t at = 0; at + pair <= chunk; at += pair) {
        count += ads_deinterleave(bytes + at, stream.interleave_bytes, frames + count * 2);
    }
    apply_volume(frames, count);
    port_audio_out_put(AUDIO_LINE_MUSIC, frames, count);
    stream.at_bytes += chunk;
    return CHUNK_QUEUED;
}

void music_stream_vblank(void) {
    if (!stream.open || !port_audio_out_is_open()) {
        return;
    }
    for (int i = 0; i < CHUNKS_PER_VBLANK && port_audio_out_queued_frames(AUDIO_LINE_MUSIC) < LEAD_FRAMES; i++) {
        enum chunk result = queue_chunk();

        if (result == CHUNK_QUEUED) {
            continue;
        }
        if (result == CHUNK_FAILED || !stream.loop) {
            stream.open = 0;
            return;
        }
        stream.at_bytes = 0;
    }
}

/* (a save state, port_sound_state) the stream open and where it is: it reads on from there */
void music_stream_state(PortStateIo *io) {
    PORT_STATE(io, stream);
}
