/* port/platform/texture_layer.c against the same drawing worked out a channel at a time as the GS manual has it: layers,
   rectangles and pixels at random, every pixel of the target the same; and what is refused. With a number it times both
   over that many 256 x 256 layers. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "port/texture_layer.h"

static int failures;

static void check(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "texture_layer_test: %s\n", what);
        failures++;
    }
}

static int component(uint32_t rgba, int lane) {
    return (int)((rgba >> (8 * lane)) & 255u);
}

static uint32_t saturate(int v) {
    return v < 0 ? 0 : v > 255 ? 255 : (uint32_t)v;
}

static uint32_t pixel_of(const PortTextureLayer *layer, int u, int v, uint32_t under) {
    const PortModelTexture *s = layer->source;
    const uint32_t mx = s->width - 1, my = s->height - 1;
    const uint32_t col = (uint32_t)(u >> 4) & mx, right = (col + 1) & mx;
    const uint32_t row = ((uint32_t)(v >> 4) & my) * s->width, next = ((uint32_t)((v >> 4) + 1) & my) * s->width;
    const int fx = u & 15, fy = v & 15, tcc = (int)(s->tex0 >> 34) & 1;
    uint32_t colour = 0;

    for (int lane = 3; lane >= 0; lane--) {
        int texel = component(s->rgba[row + col], lane);

        if (layer->linear) {
            const int a = texel * (16 - fx) + component(s->rgba[row + right], lane) * fx;
            const int b = component(s->rgba[next + col], lane) * (16 - fx) + component(s->rgba[next + right], lane) * fx;

            texel = (a * (16 - fy) + b * fy) / 256;
        }
        int f = component(layer->colour, lane);
        if (lane != 3 || tcc) {
            f = (int)saturate(texel * f / 128);
        }
        if (lane != 3 && layer->blend && (!layer->pabe || (colour >> 31))) {
            const int values[] = {f, component(under, lane), 0};
            const int factor[] = {component(colour, 3), component(under, 3), layer->fix};

            f = values[layer->d] + (((values[layer->a] - values[layer->b]) * factor[layer->c]) >> 7);
        }
        colour |= saturate(f) << (8 * lane);
    }
    return colour;
}

static void draw_slowly(const PortTextureLayer *layer, const PortTextureRect *r, uint32_t *target, uint32_t width) {
    const int offset = layer->linear ? 8 : 0;
    const int du = (r->u1 & 0x3FFF) - (r->u0 & 0x3FFF), dv = (r->v1 & 0x3FFF) - (r->v0 & 0x3FFF);

    for (int y = r->y0; y < r->y1; y++) {
        const int v = (r->v0 & 0x3FFF) - offset + (y - r->y0) * dv / (r->y1 - r->y0);

        for (int x = r->x0; x < r->x1; x++) {
            const int u = (r->u0 & 0x3FFF) - offset + (x - r->x0) * du / (r->x1 - r->x0);
            uint32_t *at = &target[(size_t)y * width + (size_t)x];

            *at = pixel_of(layer, u, v, *at);
        }
    }
}

static uint32_t seed = 12345;

static uint32_t some(void) {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static int up_to(int most) {
    return (int)(some() % (uint32_t)(most + 1));
}

#define WIDTH 96
#define HEIGHT 64

static uint32_t texels[256 * 256], fast[256 * 256], slow[256 * 256];

/* Extremes as often as middling values: where a byte would overflow */
static uint32_t some_pixel(void) {
    static const uint32_t extremes[] = {0, 0xFFFFFFFFu, 0x80808080u, 0x7F7F7F7Fu, 0x80FFFFFFu, 0xFF000000u};
    const uint32_t kind = some() % 12;

    return kind < 6 ? extremes[kind] : some();
}

static void compare_one(void) {
    const uint32_t size[] = {1, 2, 8, 64, 128};
    PortModelTexture source = {0};
    PortTextureLayer layer = {0};
    PortTextureRect r;

    source.width = size[up_to(4)];
    source.height = size[up_to(4)];
    source.rgba = texels;
    source.tex0 = (uint64_t)up_to(1) << 34;
    layer.source = &source;
    layer.colour = some_pixel();
    layer.blend = (uint8_t)up_to(1);
    layer.a = (uint8_t)up_to(2);
    layer.b = (uint8_t)up_to(2);
    layer.c = (uint8_t)up_to(2);
    layer.d = (uint8_t)up_to(2);
    layer.fix = (uint8_t)some_pixel();
    layer.linear = (uint8_t)up_to(1);
    layer.pabe = (uint8_t)up_to(1);
    r.x0 = up_to(WIDTH - 1);
    r.y0 = up_to(HEIGHT - 1);
    r.x1 = r.x0 + 1 + up_to(WIDTH - 1 - r.x0);
    r.y1 = r.y0 + 1 + up_to(HEIGHT - 1 - r.y0);
    r.u0 = up_to(0x7FFF);
    r.v0 = up_to(0x7FFF);
    r.u1 = up_to(1) ? r.u0 + 16 * (r.x1 - r.x0) : up_to(0x7FFF);
    r.v1 = up_to(1) ? r.v0 + 16 * (r.y1 - r.y0) : up_to(0x7FFF);
    for (int i = 0; i < WIDTH * HEIGHT; i++) {
        fast[i] = slow[i] = some_pixel();
    }
    check(port_texture_layer_valid(&layer, &r, WIDTH, HEIGHT), "a layer within the target refused");
    port_texture_layer_draw(&layer, &r, fast, WIDTH);
    draw_slowly(&layer, &r, slow, WIDTH);
    check(memcmp(fast, slow, sizeof(*fast) * WIDTH * HEIGHT) == 0, "a pixel apart");
}

static void refused(void) {
    PortModelTexture source = {0};
    PortTextureLayer layer = {0};
    const PortTextureRect whole = {0, 0, WIDTH, HEIGHT, 0, 0, 16, 16};
    PortTextureRect r = whole;

    source.width = source.height = 8;
    source.rgba = texels;
    layer.source = &source;
    check(port_texture_layer_valid(&layer, &r, WIDTH, HEIGHT), "the whole target refused");
    r.x1 = WIDTH + 1;
    check(!port_texture_layer_valid(&layer, &r, WIDTH, HEIGHT), "past the target taken");
    r = whole;
    r.y0 = -1;
    check(!port_texture_layer_valid(&layer, &r, WIDTH, HEIGHT), "above the target taken");
    r = whole;
    r.x1 = 0;
    check(!port_texture_layer_valid(&layer, &r, WIDTH, HEIGHT), "an empty rectangle taken");
    layer.c = 3;
    check(!port_texture_layer_valid(&layer, &whole, WIDTH, HEIGHT), "a blend the GS has not taken");
    layer.c = 0;
    source.width = 12;
    check(!port_texture_layer_valid(&layer, &whole, WIDTH, HEIGHT), "a width that cannot repeat taken");
    source.width = 8;
    source.rgba = NULL;
    check(!port_texture_layer_valid(&layer, &whole, WIDTH, HEIGHT), "no pixels taken");
}

static void time_both(int layers) {
    PortModelTexture source = {0};
    PortTextureLayer layer = {0};
    const PortTextureRect r = {0, 0, 256, 256, 40, 24, 40 + 256 * 16, 24 + 256 * 16};

    source.width = source.height = 256;
    source.rgba = texels;
    source.tex0 = 1ull << 34;
    layer = (PortTextureLayer){&source, 0x80706050u, 1, 0, 1, 2, 1, 64, 1, 0};
    for (int slowly = 0; slowly < 2; slowly++) {
        const clock_t start = clock();

        for (int i = 0; i < layers; i++) {
            (slowly ? draw_slowly : port_texture_layer_draw)(&layer, &r, slowly ? slow : fast, 256);
        }
        printf("%s: %.3f ms a layer\n", slowly ? "a channel at a time" : "rows",
               1000.0 * (double)(clock() - start) / CLOCKS_PER_SEC / layers);
    }
}

int main(int argc, char **argv) {
    for (size_t i = 0; i < sizeof(texels) / sizeof(texels[0]); i++) {
        texels[i] = some_pixel();
    }
    if (argc > 1) {
        const int layers = (int)strtol(argv[1], NULL, 10);

        time_both(layers > 0 ? layers : 1);
        return 0;
    }
    for (int i = 0; i < 4000 && failures == 0; i++) {
        compare_one();
    }
    refused();
    if (failures == 0) {
        printf("texture_layer_test: ok\n");
    }
    return failures != 0;
}
