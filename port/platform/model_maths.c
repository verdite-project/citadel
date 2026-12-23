/* VU1's mesh programs as plain float maths (port/include/port/model_maths.h). Each step names the routine of
   port/platform/vu1_mesh.c it stands for; the shader (port/gs/scene/shaders/scn_model.glsl) is this, line for line.
   No state; any thread. */
#include "port/model_maths.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

typedef struct V4 {
    float x, y, z, w;
} V4;

static V4 v4(const float f[4]) {
    V4 v = {f[0], f[1], f[2], f[3]};

    return v;
}

static void store(float out[4], V4 v) {
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
    out[3] = v.w;
}

static V4 add(V4 a, V4 b) {
    V4 v = {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};

    return v;
}

static V4 mul(V4 a, V4 b) {
    V4 v = {a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w};

    return v;
}

static V4 scale(V4 a, float s) {
    V4 v = {a.x * s, a.y * s, a.z * s, a.w * s};

    return v;
}

static V4 max0(V4 a) {
    V4 v = {fmaxf(a.x, 0.0f), fmaxf(a.y, 0.0f), fmaxf(a.z, 0.0f), fmaxf(a.w, 0.0f)};

    return v;
}

/* m times (x, y, z, w): VU layout, m[i] a column */
static V4 times(const PortDrawMatrix m, float x, float y, float z, float w) {
    V4 v = {m[0][0] * x + m[1][0] * y + m[2][0] * z + m[3][0] * w,
            m[0][1] * x + m[1][1] * y + m[2][1] * z + m[3][1] * w,
            m[0][2] * x + m[1][2] * y + m[2][2] * z + m[3][2] * w,
            m[0][3] * x + m[1][3] * y + m[2][3] * z + m[3][3] * w};

    return v;
}

/* a times b (0x035) */
static void matrix_times(PortDrawMatrix out, const PortDrawMatrix a, const PortDrawMatrix b) {
    for (int c = 0; c < 4; c++) {
        store(out[c], times(a, b[c][0], b[c][1], b[c][2], b[c][3]));
    }
}

/* the rigid matrix m turned back: its rotation transposed, its translation turned back by it (0x04B) */
static void rigid_inverse(PortDrawMatrix out, const PortDrawMatrix m) {
    for (int c = 0; c < 3; c++) {
        out[c][0] = m[0][c];
        out[c][1] = m[1][c];
        out[c][2] = m[2][c];
        out[c][3] = 0.0f;
    }
    store(out[3], times(out, -m[3][0], -m[3][1], -m[3][2], 0.0f));
    out[3][3] = m[3][3];
}

/* ---- Once a record: VU1 0x000 ------------------------------------------------------------------------------ */
static uint32_t effects_of(const PortDrawRecord *r) {
    uint32_t effects = 0;

    effects |= r->ripple != 0 ? PORT_MODEL_EFFECT_RIPPLE : 0u;
    effects |= r->screen_st == PORT_SCREEN_ST_FLAT ? PORT_MODEL_EFFECT_SCREEN_ST : 0u;
    effects |= r->screen_st == PORT_SCREEN_ST_WAVED ? PORT_MODEL_EFFECT_SCREEN_ST_WAVED : 0u;
    effects |= r->position_wave != 0 ? PORT_MODEL_EFFECT_POSITION_WAVE : 0u;
    return effects;
}

/* a wave's constants as VU1 uses them (0x5B9, 0x63A): phase, pi, frequency / 512, amount * 512 */
static void wave_constants(float out[4], const float wave[4]) {
    out[0] = wave[0];
    out[1] = wave[1];
    out[2] = wave[2] * (1.0f / 512.0f);
    out[3] = wave[3] * 512.0f;
}

PortModelSetup port_model_setup(const PortModelState *state) {
    const PortDrawRecord *r = state->record;
    const PortDrawFog *fog = state->fog;
    PortModelSetup s;
    uint32_t bones = r->bone_count >= 1 && r->bone_count <= PORT_DRAW_BONES ? r->bone_count : 1;

    memset(&s, 0, sizeof(s));
    for (uint32_t b = 0; b < bones; b++) {
        matrix_times(s.screen[b], state->camera[0], r->bones[b]);
        matrix_times(s.clip[b], state->camera[1], r->bones[b]);
        rigid_inverse(s.inverse[b], r->bones[b]);
        /* 0x05F: the directions turned into the bone's space, as rows */
        for (int i = 0; i < 4; i++) {
            const float *d = r->lights.direction[i];
            V4 turned = times(s.inverse[b], d[0], d[1], d[2], 0.0f);

            s.light_rows[b][0][i] = turned.x;
            s.light_rows[b][1][i] = turned.y;
            s.light_rows[b][2][i] = turned.z;
        }
    }
    for (int i = 0; i < 4; i++) {
        s.light_bias[i] = r->lights.direction[i][3] + r->default_light[2]; /* (0x1B9) */
    }
    memcpy(s.view, *state->view, sizeof(s.view));
    memcpy(s.camera, state->camera[0], sizeof(s.camera));
    rigid_inverse(s.wave_back, s.inverse[0]); /* (0x642) */
    memcpy(s.light_colour, r->lights.colour, sizeof(s.light_colour));
    memcpy(s.ambient, r->lights.ambient, sizeof(s.ambient));
    memcpy(s.default_light, r->default_light, sizeof(s.default_light));
    memcpy(s.extra_colour, r->lights.extra_colour, sizeof(s.extra_colour));
    s.point_light_count = r->point_light_count <= PORT_DRAW_POINT_LIGHTS ? r->point_light_count : 0;
    for (uint32_t i = 0; i < s.point_light_count; i++) {
        const PortDrawPointLight *p = &state->point_lights[i];

        /* 0x082: in the first bone's space, its falloff kept; 0x1DE: its colour's w and the default light's z */
        store(s.point_position[i], times(s.inverse[0], p->position[0], p->position[1], p->position[2], 1.0f));
        s.point_position[i][3] = p->position[3];
        memcpy(s.point_colour[i], p->colour, sizeof(s.point_colour[i]));
        s.point_colour[i][3] = p->colour[3] + r->default_light[2];
    }
    /* 0x000-0x015: the fog's most (z), where it starts (y), its scale z / (y - x), the least (w) */
    s.fog[0] = fog->params[2];
    s.fog[1] = fog->params[1];
    s.fog[2] = fog->params[2] / (fog->params[1] - fog->params[0]);
    s.fog[3] = fog->params[3];
    if (r->morph_count != 0 && r->morph_count + 1 <= PORT_DRAW_MORPH_WEIGHTS) {
        memcpy(s.morph_weights, r->morph_weights, (r->morph_count + 1) * sizeof(float));
    }
    wave_constants(s.ripple, state->waves->ripple);
    wave_constants(s.position_wave, state->waves->position);
    s.bone_count = bones;
    s.clip_test = (r->flags & PORT_DRAW_CLIP_TEST) != 0;
    s.vertex_format = (uint32_t)r->vertex_format;
    s.morph_count = r->morph_count;
    s.morph_qwords = r->morph_mode;
    s.effects = effects_of(r);
    return s;
}

PortModelMaterial port_model_material(const PortDrawBatch *batch, const int32_t effect_colour[4]) {
    PortModelMaterial m;

    for (int row = 0; row < 3; row++) {
        const int32_t *from = row == 2 && batch->material_rows < 4 ? effect_colour : batch->material[row];

        for (int f = 0; f < 4; f++) {
            m.rows[row][f] = (float)from[f] / 4096.0f; /* (0x11D-0x11F: ITOF12) */
        }
    }
    return m;
}

/* ---- Each vertex ------------------------------------------------------------------------------------------- */
/* A vertex as the program has it in memory before its transform */
typedef struct Vertex {
    V4 position, normal, st, colour;
    uint32_t bone, flags;
} Vertex;

static Vertex vertex_of(const PortModelVertex *in) {
    Vertex v;

    v.position = (V4){in->position[0], in->position[1], in->position[2], 1.0f};
    v.normal = (V4){in->normal[0], in->normal[1], in->normal[2], 0.0f};
    v.st = (V4){in->st[0], in->st[1], in->st[2], 0.0f};
    v.colour = v4(in->colour);
    v.bone = in->bone & 3u;
    v.flags = in->flags;
    return v;
}

/* 0x26C / 0x2C0 / 0x325: the vertex's first morph_qwords qwords blended with its targets (x y z) */
static void morph(Vertex *v, const PortModelSetup *s, const PortModelBatchVertices *batch, uint32_t index) {
    uint32_t weights = (s->morph_count & 4u) ? 8u : 4u;
    V4 *qwords[4] = {&v->position, &v->normal, &v->st, &v->colour};

    for (uint32_t j = 0; j < s->morph_qwords && j < 4; j++) {
        V4 *q = qwords[j];
        uint32_t first = (index * s->morph_qwords + j) * s->morph_count;
        float x = q->x * s->morph_weights[0][0], y = q->y * s->morph_weights[0][0], z = q->z * s->morph_weights[0][0];

        for (uint32_t k = 0; k + 1 < weights; k++) {
            float weight = s->morph_weights[(k + 1) / 4][(k + 1) % 4];
            uint32_t t = first + k;

            if (t < batch->target_count) {
                x += batch->morph_targets[t][0] * weight;
                y += batch->morph_targets[t][1] * weight;
                z += batch->morph_targets[t][2] * weight;
            }
        }
        q->x = x;
        q->y = y;
        q->z = z;
    }
}

/* VU1's FTOI of f with `fraction_bits` bits below the point (truncated, saturating), its low 16 bits: what a MTIR
   or the GS's 16-bit fields keep of it */
static uint32_t fixed_low_bits(float f, int fraction_bits) {
    double fixed = ldexp((double)f, fraction_bits);
    int32_t whole = fixed >= 2147483647.0 ? INT32_MAX : fixed <= -2147483648.0 ? INT32_MIN : (int32_t)fixed;

    return (uint32_t)whole & 0xFFFFu;
}

/* 16 bits as the signed number they are */
static int32_t signed_16(uint32_t bits) {
    return bits >= 0x8000u ? (int32_t)bits - 0x10000 : (int32_t)bits;
}

/* sin^2 of the wave at a, times its amount: VU1 takes x = phase + a * frequency in 1/32768ths (FTOI15), keeps the
   low 16 bits, and turns their magnitude less 0x4000 into an angle from -pi/2 to pi/2 (0x5C0-0x5D1): a triangle
   wave of period 2 in x, in VU1's steps of 1/32768 */
static float wave_at(const float wave[4], float a) {
    uint32_t low = fixed_low_bits(a * wave[2] + wave[0], 15);
    uint32_t magnitude = signed_16(low) < 0 ? (0x10000u - low) & 0xFFFFu : low;
    float angle = (float)signed_16((magnitude - 0x4000u) & 0xFFFFu) * (1.0f / 32768.0f);
    float sine = sinf(angle * 3.14159265f);

    return sine * sine * wave[3];
}

/* 0x5ED: S T from a point before the divide, off the screen's middle (0x6C0, 0x720), scaled to the texture */
static void screen_st(Vertex *v, V4 p) {
    float q = 1.0f / p.w;

    v->st.x = (p.x * q - 1728.0f) * 0.8f * p.w;
    v->st.y = (p.y * q - 1824.0f) * (8.0f / 7.0f) * p.w;
    v->st.z = v->st.z * p.w;
}

/* 0x0B3-0x0D3: the effects the record asks for */
static void effects(Vertex *v, const PortModelSetup *s) {
    if (s->effects & PORT_MODEL_EFFECT_RIPPLE) {
        float moved = wave_at(s->ripple, v->st.x + v->st.y); /* 0x5B9 */

        v->st.x += moved;
        v->st.y += moved;
    }
    if (s->effects & PORT_MODEL_EFFECT_SCREEN_ST) {
        screen_st(v, times(s->screen[0], v->position.x, v->position.y, v->position.z, 1.0f)); /* 0x5DA */
    } else if (s->effects & PORT_MODEL_EFFECT_SCREEN_ST_WAVED) {
        V4 p = times(s->inverse[0], v->position.x, v->position.y, v->position.z, 1.0f); /* 0x5FB */
        float moved = wave_at(s->ripple, p.x + p.y + p.z);

        screen_st(v, times(s->camera, p.x + moved, p.y + moved, p.z + moved, 1.0f));
    }
    if (s->effects & PORT_MODEL_EFFECT_POSITION_WAVE) {
        V4 p = times(s->inverse[0], v->position.x, v->position.y, v->position.z, 1.0f); /* 0x63A */
        float moved = wave_at(s->position_wave, p.x + p.y + p.z);
        V4 back = times(s->wave_back, p.x + moved, p.y + moved, p.z + moved, 1.0f);

        v->position.x = back.x;
        v->position.y = back.y;
        v->position.z = back.z;
    }
}

/* 0x75D: S T from the normal turned to the view, (n.xy / |n| + 1) / 2 times 512, Q 512 */
static void light_map_st(Vertex *v, const PortModelSetup *s) {
    V4 turned = times(s->inverse[v->bone], v->normal.x, v->normal.y, v->normal.z, 0.0f);
    V4 n = times(s->view, turned.x, turned.y, turned.z, 0.0f);
    float inverse_length = 1.0f / sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);

    v->st.x = (n.x * inverse_length * 0.5f + 0.5f) * 512.0f;
    v->st.y = (n.y * inverse_length * 0.5f + 0.5f) * 512.0f;
    v->st.z = 512.0f;
}

/* 0x1B5: the four lights by the normal (each at least 0), times their colours */
static V4 directional_light(const Vertex *v, const PortModelSetup *s, uint32_t bone) {
    const float (*rows)[4] = s->light_rows[bone];
    V4 intensity = add(add(add(scale(v4(rows[0]), v->normal.x), scale(v4(rows[1]), v->normal.y)),
                           scale(v4(rows[2]), v->normal.z)),
                       v4(s->light_bias));

    intensity = max0(intensity);
    return add(add(add(scale(v4(s->light_colour[0]), intensity.x), scale(v4(s->light_colour[1]), intensity.y)),
                   scale(v4(s->light_colour[2]), intensity.z)),
               scale(v4(s->light_colour[3]), intensity.w));
}

/* 0x1D4: each point light's colour by the normal's turn to it and its falloff (1 + falloff * distance^2)^4, the
   colour's x y z */
static V4 point_light(V4 lit, const Vertex *v, const PortModelSetup *s) {
    for (uint32_t i = 0; i < s->point_light_count; i++) {
        const float *p = s->point_position[i], *c = s->point_colour[i];
        float dx = p[0] - v->position.x, dy = p[1] - v->position.y, dz = p[2] - v->position.z;
        float distance2 = dx * dx + dy * dy + dz * dz;
        float near = fmaxf(1.0f + p[3] * distance2, 0.0f);
        float facing = fmaxf(c[3] + (dx * v->normal.x + dy * v->normal.y + dz * v->normal.z) / sqrtf(distance2), 0.0f);
        float amount = facing * (near * near) * (near * near);

        lit.x += c[0] * amount;
        lit.y += c[1] * amount;
        lit.z += c[2] * amount;
    }
    return lit;
}

/* 0x207: the material's colours and the vertex's, the lit part by the lights, at most 255 */
static V4 colour_of(const Vertex *v, const PortModelSetup *s, const PortModelMaterial *m, V4 lit) {
    V4 a = v4(s->ambient), d = v4(s->default_light), c = v->colour;
    V4 lit_part = add(scale(v4(m->rows[0]), d.x), scale(c, d.y));
    V4 extra_part = mul(v4(s->extra_colour), add(scale(v4(m->rows[1]), a.x), scale(c, a.y)));
    V4 base = add(scale(v4(m->rows[2]), a.z), scale(c, a.w));
    V4 sum = add(base, add(extra_part, mul(lit_part, lit)));
    V4 out = {fminf(sum.x, 255.0f), fminf(sum.y, 255.0f), fminf(sum.z, 255.0f), fminf(sum.w, 255.0f)};

    return out;
}

/* The fog in 1/4096ths, as VU1's FTOI12 makes it (truncated, saturating), its low 16 bits: the GS takes F from bits
   3-10 and the carry of bit 14 sets XYZF2's ADC (0x15C-0x174). The game's fog constants run far past F's 8 bits (a
   "most" of 300,000 and more: the whole batch at it), so these bits, not the fog's size, decide whether its
   triangles are drawn and how a light-mapped one fades; kept as the PS2 has them. */
static uint32_t fog_fixed(float fog) {
    return fixed_low_bits(fog, 12);
}

/* 0x231: the light map pass's: white; the alpha as 0x207's without the lights, then by the fog's F / 255 */
static V4 light_map_colour(const Vertex *v, const PortModelSetup *s, const PortModelMaterial *m, float fog) {
    V4 a = v4(s->ambient), d = v4(s->default_light), c = v->colour;
    float lit_part = m->rows[0][3] * d.x + c.w * d.y;
    float extra_part = s->extra_colour[3] * (m->rows[1][3] * a.x + c.w * a.y);
    float base = m->rows[2][3] * a.z + c.w * a.w;
    float alpha = fminf(base + extra_part + lit_part, 255.0f);
    V4 out = {255.0f, 255.0f, 255.0f, alpha * fog / 255.0f};

    return out;
}

void port_model_place(const PortModelSetup *setup, const PortModelMaterial *material, PortModelPass pass,
                      const PortModelBatchVertices *batch, PortModelPlaced *out) {
    for (uint32_t i = 0; i < batch->count; i++) {
        Vertex v = vertex_of(&batch->vertices[i]);
        PortModelPlaced *o = &out[i];
        uint32_t bone;
        V4 screen, clip, colour;
        float fog_w, fog;
        uint32_t fixed;

        if (pass != PORT_MODEL_INSIDE) {
            morph(&v, setup, batch, i);
            effects(&v, setup);
        }
        if (pass == PORT_MODEL_LIGHT_MAPPED) {
            light_map_st(&v, setup);
        }
        /* 0x12B / 0x17C / 0x382: the transform by the vertex's bone (0x372: the first) */
        bone = pass == PORT_MODEL_INSIDE || v.bone >= setup->bone_count ? 0 : v.bone;
        screen = times(setup->screen[bone], v.position.x, v.position.y, v.position.z, 1.0f);
        clip = times(setup->clip[bone], v.position.x, v.position.y, v.position.z, 1.0f);
        /* the fog: by the clip test's w (0x15C), or the screen's without the test (0x19C, 0x390) */
        fog_w = pass != PORT_MODEL_INSIDE && setup->clip_test ? clip.w : screen.w;
        fog = fminf(fmaxf((setup->fog[1] - fog_w) * setup->fog[2], setup->fog[3]), setup->fog[0]);
        fixed = fog_fixed(fog);
        if (pass == PORT_MODEL_LIGHT_MAPPED) {
            colour = light_map_colour(&v, setup, material, (float)((fixed >> 3) & 0xFFu));
        } else {
            colour = colour_of(&v, setup, material, point_light(directional_light(&v, setup, bone), &v, setup));
        }
        store(o->screen, screen);
        store(o->clip, clip);
        o->stq[0] = v.st.x;
        o->stq[1] = v.st.y;
        o->stq[2] = v.st.z;
        o->fog = (float)((fixed >> 3) & 0xFFu);
        store(o->colour, colour);
        /* (0x17C, the transform without the clip test, masks the kick bit with what its matrix loads left in vi04,
           0x64, not 0x8000: VU1 draws every triangle of such a batch. The game always has the test.) */
        o->flags = (v.flags & PORT_VERTEX_NO_KICK) && (pass == PORT_MODEL_INSIDE || setup->clip_test)
                       ? PORT_PLACED_NO_KICK
                       : 0u;
        o->flags |= (fixed & 0x4000u) ? PORT_PLACED_FOGGED_OUT : 0u;
    }
}
