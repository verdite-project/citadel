/* A recording of what the GS was given: every GIF packet (path, bytes) and every vblank (the privileged registers
   and the field), in order. `--record-gs FILE` writes one from a run (port/platform/gs.c); tools/gs_replay.c plays
   one into a renderer (to time it, compare renderers or dump pictures without the game) and tools/gs_census.c
   counts what its frames hold.

   The file: the 8 bytes "STAGS001", then records, each a 12-byte head (kind, a, bytes: little-endian u32s) and
   `bytes` of data. GS_STREAM_GIF: a is the path (1 to 3), the data is the packet (whole qwords).
   GS_STREAM_VSYNC: a is the field (0 even, 1 odd), the data the privileged registers PMODE..BGCOLOR (0xF0 bytes,
   a register every 16 bytes, as at 0x12000000). */
#ifndef PORT_GS_STREAM_H
#define PORT_GS_STREAM_H

#include <stddef.h>
#include <stdint.h>

enum { GS_STREAM_GIF = 1, GS_STREAM_VSYNC = 2 };

#define GS_STREAM_PRIVILEGED_BYTES 0xF0u

typedef struct GsStreamWriter GsStreamWriter;
typedef struct GsStreamReader GsStreamReader;

/* NULL when the file cannot be made (it says why on stderr). */
GsStreamWriter *gs_stream_create(const char *path);
/* 0 when the write failed; later calls then do nothing. */
int gs_stream_gif(GsStreamWriter *w, int path, const void *data, size_t bytes);
int gs_stream_vsync(GsStreamWriter *w, const uint64_t *privileged, int field);
/* Flushes and closes; 0 when anything written failed. NULL is ignored. */
int gs_stream_close(GsStreamWriter *w);

typedef struct {
    uint32_t kind;       /* GS_STREAM_GIF or GS_STREAM_VSYNC */
    uint32_t a;          /* the path, or the field */
    const uint8_t *data; /* the reader's, valid until the next read */
    size_t bytes;
} GsStreamRecord;

/* NULL when the file cannot be opened or is not a recording (it says why on stderr). */
GsStreamReader *gs_stream_open(const char *path);
/* 1 and the next record; 0 at the end; -1 when the file is cut short or a record is malformed. */
int gs_stream_next(GsStreamReader *r, GsStreamRecord *out);
void gs_stream_close_reader(GsStreamReader *r);

#endif
