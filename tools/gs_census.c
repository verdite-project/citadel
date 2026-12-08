/* gs_census: what the frames of a GS recording (port/include/port/gs_stream.h) hold, counted through the native
   renderer's front end (port/gs/native/gs_front.h): the targets drawn into and how, the textures read (and which
   were drawn into first), the blends, tests and depth, uploads, copies and CLUT loads. For designing and checking
   the scene renderer.

   gs_census FILE [FIRST_VSYNC [LAST_VSYNC]]: counts from vsync record FIRST (0) to LAST (the end); each line is a
   kind of thing, its count over the range and its count a frame (a frame: the vsyncs that had draws). */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gs_front.h"
#include "port/gs_stream.h"

#define TALLY_MOST 4096
#define TARGETS_MOST 64

typedef struct {
    char key[160];
    unsigned long long count, pixels;
} Tally;

typedef struct {
    Tally tallies[TALLY_MOST];
    int used;
} Tallies;

/* targets drawn into this frame: base block, width, format */
typedef struct {
    uint32_t fbp, fbw, psm;
} Target;

typedef struct {
    Tallies t;
    Target drawn[TARGETS_MOST];
    int drawn_count;
    int counting;
    unsigned long long frames, prims_this_frame;
} Census;

static uint32_t field(uint64_t v, int lo, int bits) {
    return (uint32_t)((v >> lo) & ((1ull << bits) - 1));
}

static void tally(Tallies *t, unsigned long long pixels, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

static void tally(Tallies *t, unsigned long long pixels, const char *fmt, ...) {
    char key[160];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(key, sizeof(key), fmt, ap);
    va_end(ap);
    for (int i = 0; i < t->used; i++) {
        if (strcmp(t->tallies[i].key, key) == 0) {
            t->tallies[i].count++;
            t->tallies[i].pixels += pixels;
            return;
        }
    }
    if (t->used == TALLY_MOST) {
        return;
    }
    memcpy(t->tallies[t->used].key, key, sizeof(key));
    t->tallies[t->used].count = 1;
    t->tallies[t->used].pixels = pixels;
    t->used++;
}

static const char *psm_name(uint32_t psm) {
    switch (psm) {
    case 0x00: return "CT32";
    case 0x01: return "CT24";
    case 0x02: return "CT16";
    case 0x0A: return "CT16S";
    case 0x13: return "T8";
    case 0x14: return "T4";
    case 0x1B: return "T8H";
    case 0x24: return "T4HL";
    case 0x2C: return "T4HH";
    case 0x30: return "Z32";
    case 0x31: return "Z24";
    case 0x32: return "Z16";
    case 0x3A: return "Z16S";
    default: return "?";
    }
}

static unsigned long long prim_pixels(const GsPrim *p) {
    int n = p->type == GS_TRIANGLE ? 3 : p->type == GS_POINT ? 1 : 2;
    int32_t lx = p->v[0].x, hx = lx, ly = p->v[0].y, hy = ly;

    for (int i = 1; i < n; i++) {
        lx = p->v[i].x < lx ? p->v[i].x : lx;
        hx = p->v[i].x > hx ? p->v[i].x : hx;
        ly = p->v[i].y < ly ? p->v[i].y : ly;
        hy = p->v[i].y > hy ? p->v[i].y : hy;
    }
    unsigned long long area = (unsigned long long)((hx - lx) >> 4) * (unsigned long long)((hy - ly) >> 4);
    return p->type == GS_TRIANGLE ? area / 2 : area;
}

static const char *type_name(uint32_t t) {
    switch (t) {
    case GS_POINT: return "point";
    case GS_LINE: return "line";
    case GS_TRIANGLE: return "tri";
    case GS_SPRITE: return "sprite";
    default: return "?";
    }
}

static void census_draw(void *ctx, const GsPrim *p) {
    Census *c = ctx;
    uint64_t frame = p->ctx.frame, zbuf = p->ctx.zbuf, test = p->ctx.test, tex0 = p->ctx.tex0;
    uint32_t fbp = field(frame, 0, 9) * 32, fbw = field(frame, 16, 6), fpsm = field(frame, 24, 6);
    uint32_t fbmsk = field(frame, 32, 32);
    unsigned long long px = prim_pixels(p);
    int ztest = field(test, 16, 1);

    if (!c->counting) {
        return;
    }
    c->prims_this_frame++;
    tally(&c->t, px, "target fbp=%u fbw=%u %s fbmsk=%08x", fbp, fbw, psm_name(fpsm), fbmsk);
    tally(&c->t, px, "prim %s%s%s%s%s%s ctx%d", type_name(p->type), (p->flags & GS_PRIM_TME) ? " tex" : "",
          (p->flags & GS_PRIM_IIP) ? " gouraud" : "", (p->flags & GS_PRIM_FGE) ? " fog" : "",
          (p->flags & GS_PRIM_ABE) ? " blend" : "", (p->flags & GS_PRIM_FST) ? " uv" : (p->flags & GS_PRIM_TME) ? " stq" : "",
          (p->flags & GS_PRIM_CTXT) ? 2 : 1);
    if (ztest) {
        tally(&c->t, px, "depth fbp=%u zbp=%u %s ztst=%u zmsk=%u", fbp, field(zbuf, 0, 9) * 32,
              psm_name(field(zbuf, 24, 4) | 0x30), field(test, 17, 2), field(zbuf, 32, 1));
    } else {
        tally(&c->t, px, "depth off fbp=%u", fbp);
    }
    if (field(test, 0, 1)) {
        tally(&c->t, px, "alpha test atst=%u aref=%u afail=%u", field(test, 1, 3), field(test, 4, 8), field(test, 12, 2));
    }
    if (field(test, 14, 1)) {
        tally(&c->t, px, "DATE datm=%u fbp=%u", field(test, 15, 1), fbp);
    }
    if (p->flags & GS_PRIM_ABE) {
        uint64_t a = p->ctx.alpha;
        tally(&c->t, px, "blend A=%u B=%u C=%u D=%u fix=%u pabe=%u", field(a, 0, 2), field(a, 2, 2), field(a, 4, 2),
              field(a, 6, 2), field(a, 32, 8), field(p->pabe, 0, 1));
    }
    if (field(p->ctx.fba, 0, 1)) {
        tally(&c->t, px, "FBA fbp=%u", fbp);
    }
    if (field(p->dthe, 0, 1) && (fpsm == 0x02 || fpsm == 0x0A)) {
        tally(&c->t, px, "dither fbp=%u", fbp);
    }
    if (!field(p->colclamp, 0, 1)) {
        tally(&c->t, px, "colclamp off");
    }
    if (p->flags & GS_PRIM_TME) {
        uint32_t tbp = field(tex0, 0, 14), tbw = field(tex0, 14, 6), tpsm = field(tex0, 20, 6);
        uint32_t tw = field(tex0, 26, 4), th = field(tex0, 30, 4), tcc = field(tex0, 34, 1), tfx = field(tex0, 35, 2);
        uint32_t cbp = field(tex0, 37, 14), cpsm = field(tex0, 51, 4), csm = field(tex0, 55, 1), csa = field(tex0, 56, 5);
        uint64_t tex1 = p->ctx.tex1, clamp = p->ctx.clamp;
        int from_target = 0;

        for (int i = 0; i < c->drawn_count; i++) {
            /* a texture inside a target drawn this frame (the same base and width, or the base inside its rows) */
            if (tbp >= c->drawn[i].fbp && tbp < c->drawn[i].fbp + c->drawn[i].fbw * 32u * 16u) {
                from_target = 1;
                tally(&c->t, px, "texture FROM TARGET fbp=%u %s -> tbp=%u tbw=%u %s %ux%u (drawing into fbp=%u)",
                      c->drawn[i].fbp, psm_name(c->drawn[i].psm), tbp, tbw, psm_name(tpsm), 1u << tw, 1u << th, fbp);
                break;
            }
        }
        tally(&c->t, px, "texture %s %ux%u tcc=%u tfx=%u%s", psm_name(tpsm), 1u << tw, 1u << th, tcc, tfx,
              from_target ? " (target)" : "");
        if (tpsm == 0x13 || tpsm == 0x14 || tpsm == 0x1B || tpsm == 0x24 || tpsm == 0x2C) {
            tally(&c->t, px, "clut %s csm=%u csa=%u", psm_name(cpsm), csm, csa);
        }
        (void)cbp;
        tally(&c->t, px, "filter mag=%u min=%u mxl=%u lcm=%u k=%d wms=%u wmt=%u", field(tex1, 5, 1), field(tex1, 6, 3),
              field(tex1, 2, 3), field(tex1, 0, 1), (int)(int16_t)(field(tex1, 32, 12) << 4) >> 4, field(clamp, 0, 2),
              field(clamp, 2, 2));
    }
    {
        int known = 0;
        for (int i = 0; i < c->drawn_count; i++) {
            known |= c->drawn[i].fbp == fbp && c->drawn[i].fbw == fbw && c->drawn[i].psm == fpsm;
        }
        if (!known && c->drawn_count < TARGETS_MOST) {
            c->drawn[c->drawn_count].fbp = fbp;
            c->drawn[c->drawn_count].fbw = fbw;
            c->drawn[c->drawn_count].psm = fpsm;
            c->drawn_count++;
        }
    }
}

static void census_upload(void *ctx, const GsUpload *u) {
    Census *c = ctx;

    if (!c->counting || u->first_byte != 0) {
        return;
    }
    tally(&c->t, (unsigned long long)field(u->trxreg, 0, 12) * field(u->trxreg, 32, 12),
          "upload dbp=%u dbw=%u %s %ux%u", field(u->bitbltbuf, 32, 14), field(u->bitbltbuf, 48, 6),
          psm_name(field(u->bitbltbuf, 56, 6)), field(u->trxreg, 0, 12), field(u->trxreg, 32, 12));
}

static void census_copy(void *ctx, uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg) {
    Census *c = ctx;

    if (!c->counting) {
        return;
    }
    tally(&c->t, (unsigned long long)field(trxreg, 0, 12) * field(trxreg, 32, 12),
          "copy sbp=%u %s (%u,%u) -> dbp=%u %s (%u,%u) %ux%u", field(bitbltbuf, 0, 14),
          psm_name(field(bitbltbuf, 24, 6)), field(trxpos, 0, 11), field(trxpos, 16, 11), field(bitbltbuf, 32, 14),
          psm_name(field(bitbltbuf, 56, 6)), field(trxpos, 32, 11), field(trxpos, 48, 11), field(trxreg, 0, 12),
          field(trxreg, 32, 12));
}

static void census_clut(void *ctx, uint64_t tex0, uint64_t texclut) {
    Census *c = ctx;

    if (!c->counting) {
        return;
    }
    tally(&c->t, 0, "clut load cbp=%u %s csm=%u cld=%u", field(tex0, 37, 14), psm_name(field(tex0, 51, 4)),
          field(tex0, 55, 1), field(tex0, 61, 3));
    (void)texclut;
}

static int by_count(const void *a, const void *b) {
    const Tally *x = a, *y = b;
    int k = strncmp(x->key, y->key, 5);

    if (k != 0) {
        return strcmp(x->key, y->key);
    }
    return x->count < y->count ? 1 : x->count > y->count ? -1 : strcmp(x->key, y->key);
}

int main(int argc, char **argv) {
    GsStreamReader *r;
    GsStreamRecord rec;
    GsFront *front;
    static Census c;
    long long first = 0, last = -1, vsync = 0;
    GsBackEnd back = {&c, census_draw, census_upload, census_copy, census_clut};
    int got;

    if (argc < 2) {
        fprintf(stderr, "usage: gs_census FILE [FIRST_VSYNC [LAST_VSYNC]]\n");
        return 2;
    }
    first = argc > 2 ? strtoll(argv[2], NULL, 10) : 0;
    last = argc > 3 ? strtoll(argv[3], NULL, 10) : -1;
    r = gs_stream_open(argv[1]);
    front = gs_front_create(&back);
    if (r == NULL || front == NULL) {
        return 1;
    }
    c.counting = first == 0;
    while ((got = gs_stream_next(r, &rec)) == 1) {
        if (rec.kind == GS_STREAM_GIF) {
            gs_front_gif(front, (int)rec.a, rec.data, rec.bytes);
            continue;
        }
        if (c.counting) {
            uint64_t dispfb1 = 0, dispfb2 = 0, pmode = 0;

            memcpy(&pmode, rec.data, 8);
            memcpy(&dispfb1, rec.data + 7 * 16, 8);
            memcpy(&dispfb2, rec.data + 9 * 16, 8);
            if (c.prims_this_frame != 0) {
                c.frames++;
                tally(&c.t, c.prims_this_frame, "frame (pixels: its primitives)");
            }
            tally(&c.t, 0, "shown pmode=%x dispfb1=%u %s dispfb2=%u %s", field(pmode, 0, 2), field(dispfb1, 0, 9) * 32,
                  psm_name(field(dispfb1, 15, 5)), field(dispfb2, 0, 9) * 32, psm_name(field(dispfb2, 15, 5)));
        }
        c.prims_this_frame = 0;
        c.drawn_count = 0;
        vsync++;
        c.counting = vsync >= first && (last < 0 || vsync <= last);
        if (last >= 0 && vsync > last) {
            break;
        }
    }
    if (got < 0) {
        fprintf(stderr, "gs_census: the recording is cut short or malformed after vsync %lld\n", vsync);
    }
    qsort(c.t.tallies, (size_t)c.t.used, sizeof(Tally), by_count);
    printf("%llu frames with draws over vsyncs %lld to %lld\n", c.frames, first, vsync);
    printf("%10s %10s %14s %12s  %s\n", "count", "a frame", "pixels", "px a frame", "what");
    for (int i = 0; i < c.t.used; i++) {
        const Tally *t = &c.t.tallies[i];
        double f = c.frames ? (double)c.frames : 1.0;

        printf("%10llu %10.1f %14llu %12.0f  %s\n", t->count, (double)t->count / f, t->pixels, (double)t->pixels / f,
               t->key);
    }
    gs_front_destroy(front);
    gs_stream_close_reader(r);
    return 0;
}
