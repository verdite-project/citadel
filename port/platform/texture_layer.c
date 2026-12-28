/* A texture animation's layer (port/include/port/texture_layer.h). Rows of bytes, four a pixel (R G B A), in simple
   loops: no branch in one, so that the compiler makes vectors of them. */
#include <string.h>

#include "port/texture_layer.h"

#define ROW_BYTES (4 * PORT_TEXTURE_LAYER_MOST)
#define ALPHA 0xFF000000u

/* The source's texels for each pixel across, the same on every row */
typedef struct {
    uint16_t left[PORT_TEXTURE_LAYER_MOST];
    uint16_t right[PORT_TEXTURE_LAYER_MOST];
    uint8_t part[ROW_BYTES]; /* sixteenths towards the right one, a byte each of the pixel's */
} Columns;

static int power_of_two(uint32_t size) {
    return size != 0 && size <= PORT_TEXTURE_LAYER_MOST && (size & (size - 1)) == 0;
}

int port_texture_layer_valid(const PortTextureLayer *layer, const PortTextureRect *rect, uint32_t width,
                             uint32_t height) {
    const PortModelTexture *source = layer->source;

    if (source == NULL || source->rgba == NULL || !power_of_two(source->width) || !power_of_two(source->height) ||
        ((source->tex0 >> 35) & 3u) != 0) {
        return 0;
    }
    if (layer->a > 2 || layer->b > 2 || layer->c > 2 || layer->d > 2) {
        return 0;
    }
    return width <= PORT_TEXTURE_LAYER_MOST && height <= PORT_TEXTURE_LAYER_MOST && rect->x0 >= 0 && rect->y0 >= 0 &&
           rect->x1 > rect->x0 && rect->y1 > rect->y0 && (uint32_t)rect->x1 <= width && (uint32_t)rect->y1 <= height;
}

/* The texture coordinate of pixel `at` of `count`, in sixteenths */
static int along(int from, int to, int at, int count, int linear) {
    return (from & 0x3FFF) - (linear ? 8 : 0) + at * ((to & 0x3FFF) - (from & 0x3FFF)) / count;
}

static void place_columns(Columns *columns, const PortTextureRect *rect, uint32_t source_width, int linear) {
    const int count = rect->x1 - rect->x0;

    for (int x = 0; x < count; x++) {
        const int u = along(rect->u0, rect->u1, x, count, linear);

        columns->left[x] = (uint16_t)((uint32_t)(u >> 4) & (source_width - 1));
        columns->right[x] = (uint16_t)((uint32_t)((u >> 4) + 1) & (source_width - 1));
        memset(&columns->part[4 * (size_t)x], u & 15, 4);
    }
}

static void gather(uint32_t *restrict out, const uint32_t *restrict row, const uint16_t *restrict at, int pixels) {
    for (int x = 0; x < pixels; x++) {
        out[x] = row[at[x]];
    }
}

/* Between two pixels, `part` sixteenths of the way: sixteen times the value */
static void across(uint16_t *restrict out, const uint8_t *restrict left, const uint8_t *restrict right,
                   const uint8_t *restrict part, int bytes) {
    for (int i = 0; i < bytes; i++) {
        out[i] = (uint16_t)(left[i] * (16 - part[i]) + right[i] * part[i]);
    }
}

static void down(uint8_t *restrict out, const uint16_t *restrict above, const uint16_t *restrict below, int part,
                 int bytes) {
    const uint16_t of_below = (uint16_t)part;
    const uint16_t of_above = (uint16_t)(16 - part);

    for (int i = 0; i < bytes; i++) {
        out[i] = (uint8_t)((uint16_t)(above[i] * of_above + below[i] * of_below) >> 8);
    }
}

static void read_nearest(uint32_t *out, const uint32_t *row, const Columns *columns, int pixels) {
    gather(out, row, columns->left, pixels);
}

static void read_bilinear(uint32_t *out, const uint32_t *row, const uint32_t *next, const Columns *columns, int part,
                          int pixels) {
    uint32_t left[PORT_TEXTURE_LAYER_MOST], right[PORT_TEXTURE_LAYER_MOST];
    uint16_t above[ROW_BYTES], below[ROW_BYTES];

    gather(left, row, columns->left, pixels);
    gather(right, row, columns->right, pixels);
    across(above, (const uint8_t *)left, (const uint8_t *)right, columns->part, 4 * pixels);
    gather(left, next, columns->left, pixels);
    gather(right, next, columns->right, pixels);
    across(below, (const uint8_t *)left, (const uint8_t *)right, columns->part, 4 * pixels);
    down((uint8_t *)out, above, below, part, 4 * pixels);
}

/* Times the colour, 128 being one, at most 255 */
static void colour_row(uint8_t *restrict row, const uint8_t *restrict colour, int bytes) {
    for (int i = 0; i < bytes; i++) {
        const uint16_t value = (uint16_t)((uint16_t)(row[i] * colour[i]) >> 7);

        row[i] = (uint8_t)(value > 255 ? 255 : value);
    }
}

/* Each pixel's alpha in all four of its bytes */
static void spread_alpha(uint32_t *restrict out, const uint32_t *restrict pixels, int count) {
    for (int x = 0; x < count; x++) {
        out[x] = (pixels[x] >> 24) * 0x01010101u;
    }
}

/* The GS's ((A - B) * C >> 7) + D, kept within a byte */
static void blend_row(uint8_t *restrict out, const uint8_t *restrict a, const uint8_t *restrict b,
                      const uint8_t *restrict c, const uint8_t *restrict d, int bytes) {
    for (int i = 0; i < bytes; i++) {
        const int value = (((a[i] - b[i]) * c[i]) >> 7) + d[i];

        out[i] = (uint8_t)(value < 0 ? 0 : value > 255 ? 255 : value);
    }
}

/* The blend's rows to choose from by the GS's numbers: 0 the source, 1 the target, 2 nothing (or the fixed factor) */
typedef struct {
    uint32_t blended[PORT_TEXTURE_LAYER_MOST];
    uint32_t factor[PORT_TEXTURE_LAYER_MOST];
    uint32_t nothing[PORT_TEXTURE_LAYER_MOST];
    uint32_t target[PORT_TEXTURE_LAYER_MOST];
} BlendRows;

static void blend_onto(uint32_t *restrict target, const uint32_t *restrict source, const PortTextureLayer *layer,
                       BlendRows *rows, int pixels) {
    const uint32_t *values[3] = {source, rows->target, rows->nothing};

    memcpy(rows->target, target, (size_t)pixels * sizeof(*target));
    if (layer->c == 2) {
        memset(rows->factor, layer->fix, (size_t)pixels * sizeof(*rows->factor));
    } else {
        spread_alpha(rows->factor, values[layer->c], pixels);
    }
    blend_row((uint8_t *)rows->blended, (const uint8_t *)values[layer->a], (const uint8_t *)values[layer->b],
              (const uint8_t *)rows->factor, (const uint8_t *)values[layer->d], 4 * pixels);
    for (int x = 0; x < pixels; x++) {
        /* (with PABE a pixel whose alpha has its top bit clear is not blended; the alpha never is) */
        const uint32_t whole = layer->pabe && !(source[x] >> 31) ? 0xFFFFFFFFu : ALPHA;

        target[x] = (source[x] & whole) | (rows->blended[x] & ~whole);
    }
}

void port_texture_layer_draw(const PortTextureLayer *layer, const PortTextureRect *rect, uint32_t *target,
                             uint32_t width) {
    const PortModelTexture *source = layer->source;
    const int pixels = rect->x1 - rect->x0, lines = rect->y1 - rect->y0;
    const int takes_alpha = (int)(source->tex0 >> 34) & 1;
    Columns columns;
    BlendRows blend;
    uint32_t colours[PORT_TEXTURE_LAYER_MOST], row[PORT_TEXTURE_LAYER_MOST];

    place_columns(&columns, rect, source->width, layer->linear);
    memset(blend.nothing, 0, (size_t)pixels * sizeof(*blend.nothing));
    for (int x = 0; x < pixels; x++) {
        colours[x] = layer->colour;
    }
    for (int y = 0; y < lines; y++) {
        const int v = along(rect->v0, rect->v1, y, lines, layer->linear);
        const uint32_t *above = source->rgba + (size_t)((uint32_t)(v >> 4) & (source->height - 1)) * source->width;
        const uint32_t *below = source->rgba + (size_t)((uint32_t)((v >> 4) + 1) & (source->height - 1)) * source->width;
        uint32_t *out = target + (size_t)(rect->y0 + y) * width + rect->x0;

        if (layer->linear) {
            read_bilinear(row, above, below, &columns, v & 15, pixels);
        } else {
            read_nearest(row, above, &columns, pixels);
        }
        colour_row((uint8_t *)row, (const uint8_t *)colours, 4 * pixels);
        if (!takes_alpha) {
            for (int x = 0; x < pixels; x++) {
                row[x] = (row[x] & ~ALPHA) | (layer->colour & ALPHA);
            }
        }
        if (layer->blend) {
            blend_onto(out, row, layer, &blend, pixels);
        } else {
            memcpy(out, row, (size_t)pixels * sizeof(*out));
        }
    }
}
