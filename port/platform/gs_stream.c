/* The GS stream's recording (port/include/port/gs_stream.h). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/gs_stream.h"

#define MAGIC "STAGS001"
#define MAGIC_BYTES 8
#define HEAD_BYTES 12
#define RECORD_MOST (64u * 1024u * 1024u) /* a record's data at most: a GIF packet is far smaller */

struct GsStreamWriter {
    FILE *file;
    int failed;
};

struct GsStreamReader {
    FILE *file;
    uint8_t *data;
    size_t capacity;
};

static void put_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t get_u32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

GsStreamWriter *gs_stream_create(const char *path) {
    GsStreamWriter *w = calloc(1, sizeof(*w));

    if (w == NULL) {
        fprintf(stderr, "[port] gs stream: no memory\n");
        return NULL;
    }
    w->file = fopen(path, "wb");
    if (w->file == NULL) {
        fprintf(stderr, "[port] gs stream: %s cannot be written\n", path);
        free(w);
        return NULL;
    }
    if (fwrite(MAGIC, 1, MAGIC_BYTES, w->file) != MAGIC_BYTES) {
        fprintf(stderr, "[port] gs stream: %s: the write failed\n", path);
        fclose(w->file);
        free(w);
        return NULL;
    }
    return w;
}

static int write_record(GsStreamWriter *w, uint32_t kind, uint32_t a, const void *data, size_t bytes) {
    uint8_t head[HEAD_BYTES];

    if (w->failed || bytes > RECORD_MOST) {
        w->failed = 1;
        return 0;
    }
    put_u32(head, kind);
    put_u32(head + 4, a);
    put_u32(head + 8, (uint32_t)bytes);
    if (fwrite(head, 1, HEAD_BYTES, w->file) != HEAD_BYTES ||
        (bytes != 0 && fwrite(data, 1, bytes, w->file) != bytes)) {
        fprintf(stderr, "[port] gs stream: the write failed; the recording stops here\n");
        w->failed = 1;
        return 0;
    }
    return 1;
}

int gs_stream_gif(GsStreamWriter *w, int path, const void *data, size_t bytes) {
    return write_record(w, GS_STREAM_GIF, (uint32_t)path, data, bytes);
}

int gs_stream_vsync(GsStreamWriter *w, const uint64_t *privileged, int field) {
    return write_record(w, GS_STREAM_VSYNC, (uint32_t)field, privileged, GS_STREAM_PRIVILEGED_BYTES);
}

int gs_stream_close(GsStreamWriter *w) {
    int ok;

    if (w == NULL) {
        return 1;
    }
    ok = !w->failed;
    if (fclose(w->file) != 0) {
        ok = 0;
    }
    free(w);
    return ok;
}

GsStreamReader *gs_stream_open(const char *path) {
    GsStreamReader *r = calloc(1, sizeof(*r));
    char magic[MAGIC_BYTES];

    if (r == NULL) {
        fprintf(stderr, "gs stream: no memory\n");
        return NULL;
    }
    r->file = fopen(path, "rb");
    if (r->file == NULL) {
        fprintf(stderr, "gs stream: %s cannot be read\n", path);
        free(r);
        return NULL;
    }
    if (fread(magic, 1, MAGIC_BYTES, r->file) != MAGIC_BYTES || memcmp(magic, MAGIC, MAGIC_BYTES) != 0) {
        fprintf(stderr, "gs stream: %s is not a GS recording\n", path);
        fclose(r->file);
        free(r);
        return NULL;
    }
    return r;
}

int gs_stream_next(GsStreamReader *r, GsStreamRecord *out) {
    uint8_t head[HEAD_BYTES];
    size_t got = fread(head, 1, HEAD_BYTES, r->file);
    uint32_t bytes;

    if (got == 0) {
        return 0;
    }
    if (got != HEAD_BYTES) {
        return -1;
    }
    out->kind = get_u32(head);
    out->a = get_u32(head + 4);
    bytes = get_u32(head + 8);
    if ((out->kind != GS_STREAM_GIF && out->kind != GS_STREAM_VSYNC) || bytes > RECORD_MOST ||
        (out->kind == GS_STREAM_VSYNC && bytes != GS_STREAM_PRIVILEGED_BYTES)) {
        return -1;
    }
    if (bytes > r->capacity) {
        uint8_t *grown = realloc(r->data, bytes);

        if (grown == NULL) {
            return -1;
        }
        r->data = grown;
        r->capacity = bytes;
    }
    if (bytes != 0 && fread(r->data, 1, bytes, r->file) != bytes) {
        return -1;
    }
    out->data = r->data;
    out->bytes = bytes;
    return 1;
}

void gs_stream_close_reader(GsStreamReader *r) {
    if (r == NULL) {
        return;
    }
    fclose(r->file);
    free(r->data);
    free(r);
}
