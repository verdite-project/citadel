/* A model batch's vertices converted once into a plain format (port/include/port/model_vertices.h).

   The block is read as VIF1 would read it into VU1's memory, relative to TOP: NOPs, and UNPACKs to TOPS-relative
   addresses with CL = WL = 1 and no mask (all the game's blocks are one UNPACK V4-16 to TOP + 2, 2026-12-12). Any
   other VIF code, or an unpack past VU1's memory, and the block is not converted (counted). Then the qwords are
   turned to floats as VU1's unpack (0x2A6 / 0x30B) turns them, and the morph targets as its morphs (0x2C0 / 0x325)
   do. One thread: the game's. */
#include "port/model_vertices.h"

#include <stdlib.h>
#include <string.h>

#define VU1_QWORDS 1024
#define FIRST_VERTEX 2       /* the batch's GIF tag and its second qword come first */
#define VERTEX_QWORDS 4
#define SWEEP_EVERY 60       /* frames between looks for conversions to drop */

/* ---- Reading the block ------------------------------------------------------------------------------------- */
typedef struct Image {
    int32_t q[VU1_QWORDS][4]; /* from TOP */
    uint32_t end;              /* qwords written up to */
} Image;

static int32_t element(const uint8_t *bytes, uint32_t index, uint32_t bits, uint32_t is_unsigned) {
    if (bits == 32) {
        int32_t v;

        memcpy(&v, bytes + (size_t)index * 4, 4);
        return v;
    }
    if (bits == 16) {
        uint16_t v;

        memcpy(&v, bytes + (size_t)index * 2, 2);
        return is_unsigned ? (int32_t)v : (int32_t)(int16_t)v;
    }
    return is_unsigned ? (int32_t)bytes[index] : (int32_t)(int8_t)bytes[index];
}

/* An UNPACK's vectors into the image; its data's size in bytes, 0 when it is not one this reads */
static uint32_t unpack(Image *image, uint32_t code, const uint8_t *data, uint32_t data_bytes) {
    uint32_t cmd = (code >> 24) & 0x7F, num = (code >> 16) & 0xFF, address = code & 0x3FF;
    uint32_t vn = (cmd >> 2) & 3, vl = cmd & 3, bits = 32u >> vl, lanes = vn + 1;
    uint32_t is_unsigned = (code >> 14) & 1u;
    uint32_t bytes;

    if (num == 0) {
        num = 256;
    }
    if ((cmd & 0x10) != 0 || vl == 3 || !((code >> 15) & 1)) {
        return 0; /* (masked, V4-5, or not TOPS-relative) */
    }
    bytes = (num * lanes * bits / 8 + 3) & ~3u;
    if (bytes > data_bytes || address + num > VU1_QWORDS) {
        return 0;
    }
    for (uint32_t n = 0; n < num; n++) {
        int32_t *dest = image->q[address + n];

        for (uint32_t f = 0; f < 4; f++) {
            /* (V2 repeats x y; V3's w takes the element after the vector; S fills all four, as VIF1's unpack) */
            uint32_t lane = vn == 0 ? 0 : vn == 1 ? (f & 1) : f;
            uint32_t at = n * lanes + lane;

            dest[f] = at * bits / 8 < data_bytes ? element(data, at, bits, is_unsigned) : 0;
        }
    }
    if (address + num > image->end) {
        image->end = address + num;
    }
    return bytes;
}

/* 1 when the block's VIF codes were all read into the image */
static int read_block(Image *image, const uint8_t *block, uint32_t qwords) {
    uint32_t at = 0, size = qwords * 16;

    image->end = 0;
    while (at + 4 <= size) {
        uint32_t code, cmd, used;

        memcpy(&code, block + at, 4);
        at += 4;
        cmd = (code >> 24) & 0x7F;
        if (cmd == 0x00) {
            continue; /* NOP */
        }
        if (cmd < 0x60) {
            return 0;
        }
        used = unpack(image, code, block + at, size - at);
        if (used == 0) {
            return 0;
        }
        at += used;
    }
    return 1;
}

/* ---- Turning them to floats -------------------------------------------------------------------------------- */
static float itof(int32_t v, int shift) {
    return (float)v / (float)(1 << shift);
}

static float as_float(int32_t bits) {
    float f;

    memcpy(&f, &bits, 4);
    return f;
}

/* qword q's four lanes as floats: as they are (format 0), or ITOF by shift */
static void lanes(float out[4], const int32_t q[4], PortVertexFormat format, int shift) {
    for (int f = 0; f < 4; f++) {
        out[f] = format == PORT_VERTICES_FLOAT ? as_float(q[f]) : itof(q[f], shift);
    }
}

static int position_shift(PortVertexFormat format) {
    return format == PORT_VERTICES_INT_SIXTEENTHS ? 4 : 0;
}

static PortModelVertex vertex_of(const int32_t q[VERTEX_QWORDS][4], PortVertexFormat format) {
    PortModelVertex v;
    float position[4], st[4];

    memset(&v, 0, sizeof(v));
    lanes(position, q[0], format, position_shift(format));
    memcpy(v.position, position, sizeof(v.position));
    v.bone = (uint32_t)q[0][3] & 3u;
    v.flags = ((uint32_t)q[0][3] & 0x8000u) ? PORT_VERTEX_NO_KICK : 0u;
    {
        float normal[4];

        lanes(normal, q[1], format, 12);
        memcpy(v.normal, normal, sizeof(v.normal));
    }
    lanes(st, q[2], format, 12);
    for (int f = 0; f < 3; f++) {
        v.st[f] = format == PORT_VERTICES_FLOAT ? st[f] : st[f] * 512.0f;
    }
    lanes(v.colour, q[3], format, 12);
    return v;
}

/* ---- What is kept ------------------------------------------------------------------------------------------ */
typedef struct Conversion {
    uint64_t key;
    uint64_t serial;
    uint32_t qwords, count;
    PortVertexFormat format;
    PortModelMorphLayout morph;
    uint64_t last_used;
    PortModelVertex *vertices; /* owned */
    float (*targets)[4];       /* owned */
    uint32_t target_count;
} Conversion;

static Conversion **kept;   /* owned: each conversion, and the array */
static size_t kept_count, kept_capacity;
static uint32_t *slots;     /* owned: open addressing by key, each kept's index + 1 (0: empty) */
static size_t slot_count;   /* a power of two, at least twice kept_count */
static uint64_t frame;
static uint64_t next_serial = 1;
static PortModelVerticesTally tally;

static uint64_t hash_block(const uint8_t *bytes, size_t size) {
    uint64_t h = 0xCBF29CE484222325ull;

    for (size_t at = 0; at + 8 <= size; at += 8) {
        uint64_t w;

        memcpy(&w, bytes + at, 8);
        h = (h ^ w) * 0x100000001B3ull;
        h ^= h >> 29;
    }
    return h ^ (h >> 32);
}

static void forget(Conversion *c) {
    tally.kept_bytes -= (uint64_t)c->count * sizeof(PortModelVertex) + (uint64_t)c->target_count * 16;
    free(c->vertices);
    free(c->targets);
    free(c);
}

static void slot_in(size_t i) {
    size_t at = (size_t)kept[i]->key & (slot_count - 1);

    while (slots[at] != 0) {
        at = (at + 1) & (slot_count - 1);
    }
    slots[at] = (uint32_t)i + 1;
}

/* the index made again for kept_count conversions; 0 when there was no memory for it (the old one stays) */
static int index_again(void) {
    size_t count = 1024;
    uint32_t *made;

    while (count < kept_count * 2 + 2) {
        count *= 2;
    }
    made = calloc(count, sizeof(*made));
    if (made == NULL) {
        return 0;
    }
    free(slots);
    slots = made;
    slot_count = count;
    for (size_t i = 0; i < kept_count; i++) {
        slot_in(i);
    }
    return 1;
}

static Conversion *find(uint64_t key, uint32_t qwords, uint32_t count, PortVertexFormat format,
                        PortModelMorphLayout morph) {
    if (slot_count == 0) {
        return NULL;
    }
    for (size_t at = (size_t)key & (slot_count - 1); slots[at] != 0; at = (at + 1) & (slot_count - 1)) {
        Conversion *c = kept[slots[at] - 1];

        if (c->key == key && c->qwords == qwords && c->count == count && c->format == format &&
            c->morph.count == morph.count && c->morph.qwords == morph.qwords) {
            return c;
        }
    }
    return NULL;
}

/* how many qwords of morph targets the image holds after the vertices */
static uint32_t target_qwords(const Image *image, uint32_t count) {
    uint32_t first = FIRST_VERTEX + VERTEX_QWORDS * count;

    return image->end > first ? image->end - first : 0;
}

/* the targets after the vertices, turned as the qword they blend into */
static void convert_targets(float (*targets)[4], uint32_t n, const Image *image, uint32_t count,
                            PortVertexFormat format, PortModelMorphLayout morph) {
    uint32_t first = FIRST_VERTEX + VERTEX_QWORDS * count;

    for (uint32_t t = 0; t < n; t++) {
        uint32_t j = (t / morph.count) % morph.qwords; /* the qword it blends into */

        lanes(targets[t], image->q[first + t], format, j == 0 ? position_shift(format) : 12);
    }
}

/* the block read into image; 0 when it is not one this converts */
static int read_batch(Image *image, const uint8_t *block, uint32_t qwords, uint32_t count, PortVertexFormat format) {
    memset(image, 0, sizeof(*image));
    return count != 0 && format <= PORT_VERTICES_INT_SIXTEENTHS && read_block(image, block, qwords) &&
           image->end >= FIRST_VERTEX + VERTEX_QWORDS * count;
}

static int has_targets(PortModelMorphLayout morph) {
    return morph.count != 0 && morph.qwords != 0;
}

int32_t port_model_vertices_read(const void *block, uint32_t vertex_qwords, uint32_t vertex_count,
                                 PortVertexFormat format, PortModelMorphLayout morph, PortModelVertex *vertices,
                                 float (*targets)[4], uint32_t max_targets) {
    Image *image = malloc(sizeof(*image));
    uint32_t n;

    if (image == NULL) {
        return -1;
    }
    if (!read_batch(image, block, vertex_qwords, vertex_count, format)) {
        free(image);
        return -1;
    }
    for (uint32_t v = 0; v < vertex_count; v++) {
        vertices[v] = vertex_of((const int32_t(*)[4])image->q[FIRST_VERTEX + VERTEX_QWORDS * v], format);
    }
    n = has_targets(morph) ? target_qwords(image, vertex_count) : 0;
    n = n < max_targets ? n : max_targets;
    convert_targets(targets, n, image, vertex_count, format, morph);
    free(image);
    return (int32_t)n;
}

static Conversion *convert(const uint8_t *block, uint32_t qwords, uint32_t count, PortVertexFormat format,
                           PortModelMorphLayout morph, uint64_t key) {
    static Image image; /* (the game's thread alone) */
    Conversion *c;
    uint32_t n;

    if (!read_batch(&image, block, qwords, count, format)) {
        return NULL;
    }
    c = calloc(1, sizeof(*c));
    if (c == NULL) {
        return NULL;
    }
    n = has_targets(morph) ? target_qwords(&image, count) : 0;
    c->vertices = calloc(count, sizeof(*c->vertices));
    c->targets = n != 0 ? calloc(n, sizeof(*c->targets)) : NULL;
    if (c->vertices == NULL || (n != 0 && c->targets == NULL)) {
        free(c->vertices);
        free(c->targets);
        free(c);
        return NULL;
    }
    for (uint32_t v = 0; v < count; v++) {
        c->vertices[v] = vertex_of((const int32_t(*)[4])image.q[FIRST_VERTEX + VERTEX_QWORDS * v], format);
    }
    convert_targets(c->targets, n, &image, count, format, morph);
    c->target_count = n;
    c->key = key;
    c->qwords = qwords;
    c->count = count;
    c->format = format;
    c->morph = morph;
    return c;
}

static int keep(Conversion *c) {
    if ((kept_count + 1) * 2 + 2 > slot_count && !index_again()) {
        return 0;
    }
    if (kept_count == kept_capacity) {
        size_t capacity = kept_capacity ? kept_capacity * 2 : 256;
        Conversion **grown = (Conversion **)realloc((void *)kept, capacity * sizeof(*grown));

        if (grown == NULL) {
            return 0;
        }
        kept = grown;
        kept_capacity = capacity;
    }
    kept[kept_count++] = c;
    slot_in(kept_count - 1);
    tally.kept_bytes += (uint64_t)c->count * sizeof(PortModelVertex) + (uint64_t)c->target_count * 16;
    return 1;
}

PortModelBatchVertices port_model_vertices(const void *vertices, uint32_t vertex_qwords, uint32_t vertex_count,
                                           PortVertexFormat format, PortModelMorphLayout morph) {
    PortModelBatchVertices out;
    uint64_t key = hash_block(vertices, (size_t)vertex_qwords * 16);
    Conversion *c = find(key, vertex_qwords, vertex_count, format, morph);
    int converted_now = 0;

    memset(&out, 0, sizeof(out));
    out.key = key;
    if (c != NULL) {
        tally.found++;
    } else {
        c = convert(vertices, vertex_qwords, vertex_count, format, morph, key);
        if (c == NULL) {
            tally.not_converted++;
            return out;
        }
        if (!keep(c)) {
            forget(c);
            tally.not_converted++;
            return out;
        }
        tally.converted++;
        c->serial = next_serial++;
        converted_now = 1;
    }
    c->last_used = frame;
    out.serial = c->serial;
    out.converted_now = converted_now;
    out.vertices = c->vertices;
    out.count = c->count;
    out.morph_targets = (const float(*)[4])c->targets;
    out.target_count = c->target_count;
    return out;
}

void port_model_vertices_frame(PortModelVerticesDropped dropped, void *ctx) {
    size_t to = 0;

    frame++;
    if (frame % SWEEP_EVERY != 0) {
        return;
    }
    for (size_t i = 0; i < kept_count; i++) {
        if (frame - kept[i]->last_used > PORT_MODEL_VERTICES_KEPT_FRAMES) {
            if (dropped != NULL) {
                dropped(kept[i]->serial, ctx);
            }
            forget(kept[i]);
        } else {
            kept[to++] = kept[i];
        }
    }
    kept_count = to;
    if (!index_again()) {
        /* (no memory for a new index: none, so every batch is converted again and kept anew) */
        free(slots);
        slots = NULL;
        slot_count = 0;
    }
}

PortModelVerticesTally port_model_vertices_tally(void) {
    PortModelVerticesTally t = tally;

    t.kept = kept_count;
    return t;
}

void port_model_vertices_clear(void) {
    for (size_t i = 0; i < kept_count; i++) {
        forget(kept[i]);
    }
    free((void *)kept);
    free(slots);
    kept = NULL;
    slots = NULL;
    kept_count = kept_capacity = slot_count = 0;
    memset(&tally, 0, sizeof(tally));
}
