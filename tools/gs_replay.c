/* gs_replay: a GS recording (port/include/port/gs_stream.h, --record-gs) played into a renderer without the game,
   to time it, dump its pictures or compare two renderers.

   gs_replay FILE native|scene|gs [--dump DIR] [--every N] [--from V] [--compare native|scene|gs]
   Pictures are those of the vsync records, each the vblank's own (the renderers wait at each). With --compare, both
   renderers' pictures are dumped and how far they differ is printed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/gs_backend.h"
#include "port/gs_stream.h"
#include "port/png.h"
#include "port/platform.h"

PortOptions port_options; /* Recording playback always uses the original draw path. */

static const PortGsRenderer *by_name(const char *name) {
    if (strcmp(name, "native") == 0) {
        return &port_gs_native;
    }
    if (strcmp(name, "scene") == 0) {
        return &port_gs_scene;
    }
    if (strcmp(name, "gs") == 0) {
        return &port_gs_parallel;
    }
    return NULL;
}

static void dump(const char *dir, long long v, const char *name, const PortGsFrame *f) {
    char path[4096];

    snprintf(path, sizeof(path), "%s/frame_%06lld_%s.png", dir, v, name);
    if (!port_png_write(path, f->rgba, f->width, f->height)) {
        fprintf(stderr, "gs_replay: %s not written\n", path);
    }
}

static void compare(long long v, const PortGsFrame *a, const PortGsFrame *b) {
    uint64_t off = 0, sum = 0, n;

    if (a->width != b->width || a->height != b->height) {
        printf("vsync %lld: %ux%u against %ux%u\n", v, a->width, a->height, b->width, b->height);
        return;
    }
    n = (uint64_t)a->width * a->height;
    for (uint64_t i = 0; i < n; i++) {
        int worst = 0;
        for (int c = 0; c < 3; c++) {
            int d = (int)((a->rgba[i] >> (8 * c)) & 0xFF) - (int)((b->rgba[i] >> (8 * c)) & 0xFF);
            d = d < 0 ? -d : d;
            sum += (uint64_t)d;
            worst = d > worst ? d : worst;
        }
        off += worst > 8;
    }
    printf("vsync %lld: %.2f%% of pixels off by more than 8, mean difference %.2f\n", v,
           n ? 100.0 * (double)off / (double)n : 0.0, n ? (double)sum / (double)(n * 3) : 0.0);
}

int main(int argc, char **argv) {
    const PortGsRenderer *r, *other = NULL;
    const char *dir = NULL;
    long long every = 1, from = 0, v = 0;
    uint32_t scale = 1;
    GsStreamReader *in;
    GsStreamRecord rec;
    PortGsFrame f = {0}, g = {0};
    int got;
    double start;

    r = argc >= 3 ? by_name(argv[2]) : NULL;
    if (r == NULL) {
        fprintf(stderr, "usage: gs_replay FILE native|scene|gs [--dump DIR] [--every N] [--from V] [--compare NAME] "
                        "[--scale 1|2|3]\n");
        return 2;
    }
    for (int i = 3; i + 1 < argc; i += 2) {
        if (strcmp(argv[i], "--dump") == 0) {
            dir = argv[i + 1];
        } else if (strcmp(argv[i], "--every") == 0) {
            every = strtoll(argv[i + 1], NULL, 10);
        } else if (strcmp(argv[i], "--from") == 0) {
            from = strtoll(argv[i + 1], NULL, 10);
        } else if (strcmp(argv[i], "--scale") == 0) {
            scale = (uint32_t)strtoul(argv[i + 1], NULL, 10);
        } else if (strcmp(argv[i], "--compare") == 0 && by_name(argv[i + 1]) != NULL) {
            other = by_name(argv[i + 1]);
        } else {
            fprintf(stderr, "gs_replay: %s?\n", argv[i]);
            return 2;
        }
    }
    in = gs_stream_open(argv[1]);
    f.rgba = malloc((size_t)PORT_GS_FRAME_PIXELS * 4);
    g.rgba = malloc((size_t)PORT_GS_FRAME_PIXELS * 4);
    f.want = g.want = PORT_GS_PIXELS; /* the scene renderer reads a picture back only when asked */
    if (in == NULL || f.rgba == NULL || g.rgba == NULL || !r->open(PORT_GS_PICTURE_SAME_VBLANK, scale, scale) ||
        (other != NULL && !other->open(PORT_GS_PICTURE_SAME_VBLANK, scale, scale))) {
        free(f.rgba);
        free(g.rgba);
        return 1;
    }
    start = port_wall_seconds();
    while ((got = gs_stream_next(in, &rec)) == 1) {
        if (rec.kind == GS_STREAM_GIF) {
            r->gif((int)rec.a, rec.data, rec.bytes);
            if (other != NULL) {
                other->gif((int)rec.a, rec.data, rec.bytes);
            }
            continue;
        }
        int want = v >= from && every > 0 && v % every == 0 && (dir != NULL || other != NULL);
        int a = r->vsync((const uint64_t *)rec.data, (int)rec.a, want ? &f : NULL);
        int b = other != NULL ? other->vsync((const uint64_t *)rec.data, (int)rec.a, want ? &g : NULL) : 0;
        if (want && a && dir != NULL) {
            dump(dir, v, argv[2], &f);
        }
        if (want && a && b) {
            if (dir != NULL) {
                dump(dir, v, other == &port_gs_native ? "native" : other == &port_gs_scene ? "scene" : "gs", &g);
            }
            compare(v, &f, &g);
        }
        v++;
    }
    printf("%lld vsyncs in %.2f s\n", v, port_wall_seconds() - start);
    if (got < 0) {
        fprintf(stderr, "gs_replay: the recording is cut short after vsync %lld\n", v);
    }
    r->close();
    if (other != NULL) {
        other->close();
    }
    gs_stream_close_reader(in);
    free(f.rgba);
    free(g.rgba);
    return 0;
}
