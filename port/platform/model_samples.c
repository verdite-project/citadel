/* Made-up model draws in the game's ranges (port/include/port/model_samples.h). No state; any thread. */
#include "port/model_samples.h"

#include <math.h>
#include <string.h>

#define NEAR 50.0f
#define FAR 8000.0f

typedef struct Random {
    uint32_t state;
} Random;

static uint32_t next(Random *r) {
    r->state ^= r->state << 13;
    r->state ^= r->state >> 17;
    r->state ^= r->state << 5;
    return r->state;
}

static float between(Random *r, float lo, float hi) {
    return lo + (hi - lo) * (float)(next(r) & 0xFFFFFF) / (float)0xFFFFFF;
}

static int whole(Random *r, int lo, int hi) {
    return lo + (int)(next(r) % (uint32_t)(hi - lo + 1));
}

/* 1 in n */
static int one_in(Random *r, uint32_t n) {
    return next(r) % n == 0;
}

static void unit_vector(Random *r, float out[3]) {
    float length;

    do {
        out[0] = between(r, -1, 1);
        out[1] = between(r, -1, 1);
        out[2] = between(r, -1, 1);
        length = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
    } while (length < 0.1f || length > 1.0f);
    out[0] /= length;
    out[1] /= length;
    out[2] /= length;
}

/* a rigid matrix: turned about a random axis, moved by up to reach */
static void rigid(Random *r, PortDrawMatrix m, float reach) {
    float axis[3], angle = between(r, -3.14159f, 3.14159f), c = cosf(angle), s = sinf(angle), t = 1.0f - c;
    float x, y, z;

    unit_vector(r, axis);
    x = axis[0];
    y = axis[1];
    z = axis[2];
    /* columns (VU layout) */
    m[0][0] = t * x * x + c, m[0][1] = t * x * y + s * z, m[0][2] = t * x * z - s * y, m[0][3] = 0;
    m[1][0] = t * x * y - s * z, m[1][1] = t * y * y + c, m[1][2] = t * y * z + s * x, m[1][3] = 0;
    m[2][0] = t * x * z + s * y, m[2][1] = t * y * z - s * x, m[2][2] = t * z * z + c, m[2][3] = 0;
    m[3][0] = between(r, -reach, reach), m[3][1] = between(r, -reach, reach), m[3][2] = between(r, -reach, reach);
    m[3][3] = 1;
}

static void times(PortDrawMatrix out, const PortDrawMatrix a, const PortDrawMatrix b) {
    for (int c = 0; c < 4; c++) {
        for (int i = 0; i < 4; i++) {
            out[c][i] = a[0][i] * b[c][0] + a[1][i] * b[c][1] + a[2][i] * b[c][2] + a[3][i] * b[c][3];
        }
    }
}

/* The camera: an eye 600-2500 from the origin looking at it, then to the GS's screen (2048 its middle, depth
   NEAR * 60000 / z) and to the clip test's space (the 640 x 448 screen and NEAR-FAR inside) */
static void camera(Random *r, PortDrawMatrix out[4]) {
    PortDrawMatrix eye, screen, clip;
    float f = between(r, 250, 450);

    rigid(r, eye, 0);
    eye[3][0] = between(r, -150, 150);
    eye[3][1] = between(r, -150, 150);
    eye[3][2] = between(r, 600, 2500); /* (the origin's place in front of the eye) */
    memset(screen, 0, sizeof(screen));
    memset(clip, 0, sizeof(clip));
    screen[0][0] = f;
    screen[1][1] = f;
    screen[2][0] = 2048, screen[2][1] = 2048, screen[2][3] = 1;
    screen[3][2] = NEAR * 60000.0f;
    clip[0][0] = f / 320.0f;
    clip[1][1] = f / 224.0f;
    clip[2][2] = (FAR + NEAR) / (FAR - NEAR), clip[2][3] = 1;
    clip[3][2] = -2.0f * FAR * NEAR / (FAR - NEAR);
    times(out[0], screen, eye);
    times(out[1], clip, eye);
    memcpy(out[2], out[0], sizeof(out[2]));
    memcpy(out[3], out[1], sizeof(out[3]));
}

static void lights(Random *r, PortDrawLights *l, float default_light[4]) {
    for (int i = 0; i < 4; i++) {
        unit_vector(r, l->direction[i]);
        l->direction[i][3] = between(r, -0.3f, 0.3f);
        for (int c = 0; c < 4; c++) {
            l->colour[i][c] = between(r, 0, 120);
        }
    }
    for (int c = 0; c < 4; c++) {
        l->ambient[c] = between(r, 0, 1);
        l->extra_colour[c] = between(r, 0, 2);
    }
    default_light[0] = between(r, 0, 1);
    default_light[1] = between(r, 0, 1);
    default_light[2] = between(r, -0.3f, 0.3f);
    default_light[3] = 0;
}

static void fog(Random *r, PortDrawFog *f) {
    if (one_in(r, 4)) {
        /* the game's: a "most" in the hundreds of thousands, every vertex at it (all nearer than params[0]), the
           fixed-point fog its bits. (Short of it, those bits would be the floats' rounding, on VU1 and any GPU
           alike; the game's are not, 2026-12-12.) */
        f->params[0] = 100000;
        f->params[1] = 200000;
        f->params[2] = between(r, 300000, 500000);
        f->params[3] = 0;
        return;
    }
    f->params[0] = between(r, 200, 800);
    f->params[1] = between(r, 1500, 4000);
    f->params[2] = between(r, 0.3f, 0.499f);
    f->params[3] = between(r, 0, 0.05f);
}

static void wave(Random *r, float w[4], float amount) {
    w[0] = between(r, 0, 2);
    w[1] = 3.14159265f;
    w[2] = between(r, 0, 3);
    w[3] = between(r, 0, amount);
}

/* ---- The block ------------------------------------------------------------------------------------------- */
typedef struct Block {
    uint32_t *words;
    uint32_t used; /* lanes: words (V4-32) or halves (V4-16) */
    int floats;    /* V4-32 floats (format 0), else V4-16 */
} Block;

static void put_lane(Block *b, int32_t value) {
    uint32_t word = b->used / 2;

    if (b->floats) {
        b->words[b->used++] = (uint32_t)value;
    } else if (b->used++ % 2 == 0) {
        b->words[word] = (uint16_t)value;
    } else {
        b->words[word] |= (uint32_t)(uint16_t)value << 16;
    }
}

static int32_t float_lane(float f) {
    int32_t bits;

    memcpy(&bits, &f, 4);
    return bits;
}

/* a lane in the format: an integer (format 1 or 2) or the float it stands for (format 0), scaled by unit */
static void put_value(Block *b, float value, float unit) {
    put_lane(b, b->floats ? float_lane(value) : (int32_t)lroundf(value * unit));
}

static void put_vertex(Random *r, Block *b, PortVertexFormat format, uint32_t bones, float reach) {
    float position_unit = format == PORT_VERTICES_INT_SIXTEENTHS ? 16.0f : 1.0f, normal[3];
    uint32_t w = (uint32_t)whole(r, 0, (int)bones - 1) | (one_in(r, 10) ? 0x8000u : 0u);

    for (int i = 0; i < 3; i++) {
        put_value(b, (float)whole(r, (int)-reach, (int)reach), position_unit);
    }
    put_lane(b, (int32_t)(b->floats ? w : (uint32_t)(int32_t)(int16_t)(uint16_t)w));
    unit_vector(r, normal);
    for (int i = 0; i < 3; i++) {
        put_value(b, normal[i], 4096.0f);
    }
    put_value(b, 0, 4096.0f);
    /* S T and the third: floats as VU1 has them after the unpack (raw / 4096 * 512); stored raw for the integers */
    put_value(b, (float)whole(r, 0, 8192) / 8.0f, 8.0f);
    put_value(b, (float)whole(r, 0, 8192) / 8.0f, 8.0f);
    put_value(b, 512.0f, 8.0f);
    put_value(b, 0, 8.0f);
    for (int i = 0; i < 4; i++) {
        put_value(b, (float)whole(r, 0, 8191) / 4096.0f, 4096.0f);
    }
}

/* the x lane of the block's qword q (from TOP + 2) made 0 */
static void zero_x(Block *b, uint32_t q) {
    if (b->floats) {
        b->words[(size_t)q * 4] = 0;
    } else {
        b->words[(size_t)q * 2] &= 0xFFFF0000u;
    }
}

PortModelSample port_model_sample(uint32_t seed) {
    PortModelSample s;
    PortDrawRecord *rec = &s.record;
    Random r = {seed * 2654435761u + 0x9E3779B9u};
    Block block;
    uint32_t n, extra, unpack_num;
    int inside, morphs;
    float reach = 150;

    memset(&s, 0, sizeof(s));
    (void)next(&r);
    camera(&r, s.camera);
    rigid(&r, s.view, 0);
    fog(&r, &s.fog);
    wave(&r, s.waves.ripple, 0.2f);
    wave(&r, s.waves.position, 0.5f);

    s.batch.pass = one_in(&r, 4) ? PORT_PASS_INSIDE : one_in(&r, 3) ? PORT_PASS_LIGHT_MAP : PORT_PASS_CLIPPED;
    inside = s.batch.pass == PORT_PASS_INSIDE;
    rec->vertex_format = inside ? PORT_VERTICES_INT : (PortVertexFormat)whole(&r, 0, 2);
    rec->bone_count = (uint32_t)whole(&r, 1, PORT_DRAW_BONES);
    for (uint32_t b = 0; b < rec->bone_count; b++) {
        rigid(&r, rec->bones[b], 100);
    }
    rec->flags = one_in(&r, 5) ? 0u : PORT_DRAW_CLIP_TEST;
    morphs = !inside && one_in(&r, 3);
    if (morphs) {
        float rest = 1.0f;

        rec->morph_count = (uint32_t)whole(&r, 1, 7);
        rec->morph_mode = (uint32_t)whole(&r, 1, 3);
        for (uint32_t k = 1; k <= rec->morph_count; k++) {
            rec->morph_weights[k] = between(&r, 0, 0.3f);
            rest -= rec->morph_weights[k];
        }
        rec->morph_weights[0] = rest;
    }
    if (!inside && !morphs) {
        uint32_t effect = (uint32_t)whole(&r, 0, 6);

        rec->ripple = effect == 1 || effect == 5 ? (uint32_t)whole(&r, 1, 3) : 0;
        rec->screen_st = effect == 2 ? PORT_SCREEN_ST_FLAT : effect == 3 ? PORT_SCREEN_ST_WAVED : PORT_SCREEN_ST_NONE;
        rec->position_wave = effect == 4 || effect == 5 || (effect == 2 && one_in(&r, 2)) ? (uint32_t)whole(&r, 1, 3)
                                                                                          : 0;
    }
    lights(&r, &rec->lights, rec->default_light);
    rec->point_light_count = one_in(&r, 2) ? 0u : (uint32_t)whole(&r, 1, one_in(&r, 4) ? PORT_DRAW_POINT_LIGHTS : 4);
    for (uint32_t i = 0; i < rec->point_light_count; i++) {
        PortDrawPointLight *p = &s.point_lights[i];
        float range = between(&r, 100, 600);

        for (int c = 0; c < 3; c++) {
            p->position[c] = between(&r, -300, 300);
            p->colour[c] = between(&r, 0, 150);
        }
        p->position[3] = -1.0f / (range * range);
        p->colour[3] = between(&r, -0.3f, 0.3f);
    }

    /* the batch: n vertices, its morph targets after */
    n = (uint32_t)whole(&r, 3, 31);
    extra = 0;
    if (morphs) {
        uint32_t per_vertex = rec->morph_count * rec->morph_mode;

        /* the block, from TOP + 2, ends before the strip VU1 writes at TOP + 0x82 (VU1 writes it while it still
           reads the targets) */
        while (4 * n + n * per_vertex > 0x80) {
            n--;
        }
        extra = n * per_vertex;
    }
    s.batch.vertex_count = n;
    s.batch.prim = PORT_PRIM_GOURAUD | PORT_PRIM_TEXTURED | PORT_PRIM_FOG;
    s.batch.material_rows = one_in(&r, 6) ? 2u : 4u;
    for (int row = 0; row < 4; row++) {
        for (int c = 0; c < 4; c++) {
            s.batch.material[row][c] = whole(&r, 0, 8192);
        }
    }
    for (int c = 0; c < 4; c++) {
        s.effect_colour[c] = whole(&r, 0, 8192);
    }
    unpack_num = 4 * n + extra;
    block.words = s.block;
    block.floats = rec->vertex_format == PORT_VERTICES_FLOAT;
    s.block[0] = s.block[1] = s.block[2] = 0; /* NOPs, as the game's */
    s.block[3] = (block.floats ? 0x6C008002u : 0x6D008002u) | (unpack_num & 0xFFu) << 16;
    block.words = s.block + 4;
    block.used = 0;
    for (uint32_t v = 0; v < n; v++) {
        put_vertex(&r, &block, rec->vertex_format, rec->bone_count, reach);
    }
    for (uint32_t t = 0; t < extra; t++) {
        uint32_t j = (t / rec->morph_count) % rec->morph_mode;
        float unit = j == 0 ? (rec->vertex_format == PORT_VERTICES_INT_SIXTEENTHS ? 16.0f : 1.0f) : 4096.0f;
        float spread = j == 0 ? reach : 1.0f;

        for (int c = 0; c < 4; c++) {
            put_value(&block, between(&r, -spread, spread), unit);
        }
    }
    if (morphs) {
        /* VU1 reads a batch's effects from what its morphs leave in vf31 (0x0B3 after 0x26C / 0x2C0 / 0x325): the
           last vertex's last blended qword, as bits. With its x 0 (and its targets'), none, as the record says. */
        uint32_t last = 4 * (n - 1) + rec->morph_mode - 1;
        uint32_t first_target = 4 * n + ((n - 1) * rec->morph_mode + rec->morph_mode - 1) * rec->morph_count;

        zero_x(&block, last);
        for (uint32_t k = 0; k < rec->morph_count; k++) {
            zero_x(&block, first_target + k);
        }
    }
    {
        uint32_t data_words = block.floats ? block.used : (block.used + 1) / 2;

        s.batch.vertex_qwords = 1 + (data_words + 3) / 4;
    }
    return s;
}

PortModelState port_model_sample_state(const PortModelSample *sample) {
    PortModelState state;

    state.record = &sample->record;
    state.camera = sample->camera;
    state.view = &sample->view;
    state.fog = &sample->fog;
    state.waves = &sample->waves;
    state.point_lights = sample->point_lights;
    return state;
}

PortModelPass port_model_sample_first_pass(const PortModelSample *sample) {
    return sample->batch.pass == PORT_PASS_INSIDE ? PORT_MODEL_INSIDE : PORT_MODEL_LIT;
}
