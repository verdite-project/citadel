#include "port/ui_record.h"
#include "draw_state.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RECORDS 256u
#define PACKED_QUAD_BYTES (9u * 16u)
#define SPRITES 16u
#define MOST_QWORDS (1u + PORT_UI_MAX_QUADS * 5u)
#define GLYPHS 1024u /* the game's text_glyphs */
#define UI_X0 1728.0f
#define UI_X1 2368.0f
#define UI_Y0 1824.0f

typedef struct UiRecord {
    uint64_t serial;
    uint32_t count, prim, bytes;
    const PortModelTexture *texture;
    PortDrawMaterial surface;
    PortGsUiQuad quads[PORT_UI_MAX_QUADS];
    uint8_t packet[MOST_QWORDS * 16u];
} UiRecord;

static UiRecord records[RECORDS];
static PortGsUiQuad queued[SPRITES];
static uint32_t queued_mask;
static uint64_t serial, last_sent, first_sent, last_reset;
static uint64_t sprite_identity;
static uint64_t row_name, element_name; /* 0: none */
static uint32_t element_pieces;         /* drawn in it so far */
static uint64_t glyph_names[GLYPHS];
static PortUiBlend sprite_blend;
static int sprite_depth_write = 1;
static int sprite_clamp = 1;
static PortUiOutcome outcome;
static int marked;
static const UiRecord *pending;
static int (*render)(const PortGsUi *);

int port_ui_on(void) {
    return render != NULL;
}

void port_ui_sprite_identity(uint64_t id) {
    sprite_identity = id;
}

static uint64_t name_of(uint64_t owner, uint64_t part) {
    uint64_t name = (owner ^ part) * 0x9E3779B97F4A7C15ull;
    name = (name ^ (name >> 32)) * 0xD6E8FEB86659FD93ull;
    name ^= name >> 32;
    return name ? name : 1;
}

static uint64_t piece_name(uint64_t owner, uint64_t part) {
    return (name_of(owner, part) & ((1ull << PORT_UI_NAME_BITS) - 1)) | (owner >> PORT_UI_NAME_BITS << PORT_UI_NAME_BITS);
}

void port_ui_row(uint32_t list, uint32_t row) {
    row_name = list < PORT_UI_LISTS - 1 ? piece_name((uint64_t)(PORT_UI_LIST_NAMES + list) << PORT_UI_NAME_BITS, row) : 0;
}

void port_ui_row_end(void) {
    row_name = 0;
}

void port_ui_element(uint32_t group, int32_t id, uint32_t sprite) {
    const uint64_t element = piece_name((uint64_t)PORT_UI_ELEMENT_NAMES << PORT_UI_NAME_BITS, (uint64_t)group << 32 | (uint32_t)id);
    element_name = piece_name(row_name ? row_name : element, sprite);
    element_pieces = 0;
}

void port_ui_element_end(void) {
    element_name = 0;
}

static uint64_t next_piece(void) {
    return element_name ? piece_name(element_name, ++element_pieces) : 0;
}

void port_ui_glyph_queued(uint32_t index) {
    if (index < GLYPHS) {
        glyph_names[index] = next_piece();
    }
}

void port_ui_glyph_drawn(uint32_t index, uint32_t copy) {
    sprite_identity = index < GLYPHS && glyph_names[index] ? piece_name(glyph_names[index], copy) : 0;
}

PortUiBlend port_ui_set_blend(PortUiBlend blend) {
    PortUiBlend previous = sprite_blend;
    sprite_blend = blend;
    return previous;
}

void port_ui_select_blend(PortUiBlend blend) {
    if (sprite_blend != PORT_UI_BLEND_COMPAT) {
        sprite_blend = blend;
    }
}

int port_ui_set_depth_write(int write) {
    int previous = sprite_depth_write;
    sprite_depth_write = write != 0;
    return previous;
}

int port_ui_set_clamp(int clamp) {
    int previous = sprite_clamp;
    sprite_clamp = clamp != 0;
    return previous;
}

static PortDrawMaterial sprite_material(uint32_t prim, const PortModelTexture *texture, uint64_t tex1) {
    PortDrawMaterial surface = {0};
    uint8_t textured = (prim & 0x10u) != 0;

    if (sprite_blend == PORT_UI_BLEND_COMPAT || (textured && !texture)) {
        return surface;
    }
    surface.valid = 1;
    surface.gouraud = (prim & 8u) != 0;
    surface.textured = textured;
    surface.blend = (prim & 0x40u) != 0;
    surface.uv = (prim & 0x100u) != 0;
    surface.context = (uint8_t)((prim >> 9) & 1u);
    surface.depth_test = 1;
    surface.depth_write = (uint8_t)sprite_depth_write;
    surface.alpha_a = sprite_blend == PORT_UI_BLEND_SHADE ? 2 : 0;
    surface.alpha_b = sprite_blend == PORT_UI_BLEND_ADDITIVE ? 2 : 1;
    surface.alpha_d = 1;
    if (texture) {
        uint32_t lod = (uint32_t)(tex1 >> 32) & 0xfffu;
        uint32_t minify_filter = (uint32_t)(tex1 >> 6) & 7u;
        int minify = (tex1 & 1u) && lod > 0 && lod < 0x800u;
        surface.linear = minify ? (minify_filter == 1 || minify_filter >= 4) : (tex1 & 0x20u) != 0;
        surface.clamp_u = surface.clamp_v = (uint8_t)sprite_clamp;
        surface.texture_alpha = (uint8_t)((texture->tex0 >> 34) & 1u);
        surface.texture_function = (uint8_t)((texture->tex0 >> 35) & 3u);
    }
    return surface;
}

void port_ui_quad(uint32_t index, const float xy[4][2], const float uv[4], uint32_t rgba, int rotated) {
    uint32_t i;
    float u[] = {uv[0] + 0.5f, uv[0] + uv[2] + (rotated ? 0.5f : -0.5f)};
    float v[] = {uv[1] + 0.5f, uv[1] + uv[3] + (rotated ? 0.5f : -0.5f)};

    if (index >= SPRITES) {
        return;
    }
    queued_mask &= ~(1u << index);
    queued[index].identity = sprite_identity ? sprite_identity : next_piece();
    for (i = 0; i < 4; ++i) {
        PortGsUiVertex *dst = &queued[index].v[i];
        dst->x = xy[i][0] + UI_X0;
        dst->y = xy[i][1] + UI_Y0;
        dst->z = 1.0f;
        dst->u = u[i / 2];
        dst->v = v[i % 2];
        dst->rgba = rgba;
        if (!(dst->x >= 0.0f && dst->x < 4096.0f && dst->y >= 0.0f && dst->y < 4096.0f) ||
            !isfinite(dst->u) || !isfinite(dst->v)) {
            return;
        }
    }
    queued[index].triangles = 3;
    queued_mask |= 1u << index;
}

static UiRecord *keep(const PortGsUiQuad *quads, uint32_t count, uint32_t prim, const PortModelTexture *texture,
                      uint32_t bytes) {
    uint32_t i, k;
    UiRecord *record;

    if (!render || count == 0 || count > PORT_UI_MAX_QUADS) {
        return NULL;
    }
    for (i = 0; i < count; ++i) {
        for (k = 0; k < 4; ++k) {
            const PortGsUiVertex *v = &quads[i].v[k];
            if (!(v->x >= 0.0f && v->x < 4096.0f && v->y >= 0.0f && v->y < 4096.0f) ||
                ((prim & 0x10u) && !(v->u >= 0.0f && v->u < 1024.0f && v->v >= 0.0f && v->v < 1024.0f))) {
                return NULL; /* the packet's coordinate wrapping still applies */
            }
        }
    }
    record = &records[serial % RECORDS];
    record->serial = serial++;
    record->count = count;
    record->prim = prim;
    record->bytes = bytes;
    record->texture = texture;
    record->surface = (PortDrawMaterial){0};
    memcpy(record->quads, quads, count * sizeof(quads[0]));
    return record;
}

static uint32_t mark_for(const UiRecord *record) {
    return 0x07000000u | (PORT_UI_MARK_NUM << 16) | (uint32_t)(record->serial & 0xFFFFu);
}

/* Ui_DrawSprite's far-edge half-texel inset can reach -0.5 when a gauge empties. Read the masked
   14-bit value from the game's packed UV for wrapped components. In-range coordinates stay float. */
static float sprite_texel(float texel, const uint8_t *packed) {
    uint32_t encoded;

    if (texel >= 0.0f && texel < 1024.0f) {
        return texel;
    }
    memcpy(&encoded, packed, sizeof(encoded));
    return (float)(encoded & 0x3FFFu) / 16.0f;
}

uint32_t port_ui_flush(uint32_t count, uint32_t prim, const PortModelTexture *texture, const void *tag,
                       const void *packed_quads) {
    return port_ui_flush_material(count, prim, texture, 0, tag, packed_quads);
}

uint32_t port_ui_flush_material(uint32_t count, uint32_t prim, const PortModelTexture *texture, uint64_t tex1,
                                const void *tag, const void *packed_quads) {
    uint32_t mask = queued_mask;
    UiRecord *record;

    queued_mask = 0;
    if (count == 0 || count > SPRITES || mask != (1u << count) - 1) {
        return 0;
    }
    if (prim & 0x10u) {
        const uint8_t *packed = packed_quads;
        for (uint32_t i = 0; i < count; ++i) {
            for (uint32_t k = 0; k < 4; ++k) {
                /* Each sprite has one RGBAQ write, then a UV and an XYZF2 per corner. */
                const uint8_t *uv = packed + i * PACKED_QUAD_BYTES + (1 + 2 * k) * 16;
                PortGsUiVertex *v = &queued[i].v[k];
                v->u = sprite_texel(v->u, uv);
                v->v = sprite_texel(v->v, uv + sizeof(uint32_t));
            }
        }
    }
    record = keep(queued, count, prim, texture, 16 + count * PACKED_QUAD_BYTES);
    if (!record) {
        return 0;
    }
    record->surface = sprite_material(prim, texture, tex1);
    memcpy(record->packet, tag, 16);
    memcpy(record->packet + 16, packed_quads, count * PACKED_QUAD_BYTES);
    return mark_for(record);
}

uint32_t port_ui_batch(const PortGsUiQuad *quads, uint32_t count, uint32_t prim, const PortModelTexture *texture,
                       const void *packet, uint32_t qwords) {
    UiRecord *record;

    if (qwords == 0 || qwords > MOST_QWORDS) {
        return 0;
    }
    record = keep(quads, count, prim, texture, qwords * 16);
    if (!record) {
        return 0;
    }
    memcpy(record->packet, packet, record->bytes);
    return mark_for(record);
}

uint32_t port_ui_batch_material(const PortGsUiQuad *quads, uint32_t count, uint32_t prim,
                                const PortModelTexture *texture, uint64_t tex1, const void *packet, uint32_t qwords) {
    uint32_t mark = port_ui_batch(quads, count, prim, texture, packet, qwords);
    if (mark) {
        records[mark % RECORDS].surface = sprite_material(prim, texture, tex1);
    }
    return mark;
}

void port_ui_frame_sent(void) {
    first_sent = last_sent;
    last_sent = serial;
    pending = NULL;
    marked = 0;
}

void port_ui_mark(uint32_t mark) {
    const UiRecord *record = &records[mark % RECORDS];
    /* Movie_Play can resubmit the previous layer's clear after the movie.
       Its two untextured flat triangles have no borrowed state. Only allow
       such records across sends, still checking every unpacked byte below. */
    int reusable = record->prim == 0x43 && record->count == 1 && !record->texture &&
                   record->quads[0].triangles == 1 && !record->quads[0].identity;
    pending = render && (record->serial & 0xFFFFu) == mark && record->serial < last_sent &&
              record->serial >= (reusable ? last_reset : first_sent) ? record : NULL;
    marked = 1;
}

void port_ui_cancel(void) {
    pending = NULL;
    marked = 0;
}

PortUiOutcome port_ui_outcome(void) {
    return outcome;
}

/* STA_NATIVE_UI_TRACE=1 reports the first GIF tag of packets left to the compatibility path. */
typedef struct UiTrace {
    uint64_t tag, regs, count;
    uint32_t layer, reason;
    size_t bytes;
} UiTrace;

static UiTrace trace[256];
static size_t trace_count;
static uint64_t trace_other;

static void report_ui_trace(void) {
    for (size_t i = 0; i < trace_count; ++i) {
        const UiTrace *p = &trace[i];
        fprintf(stderr, "[port] UI packet: %llu occurrences, reason %u, layer %u, %zu bytes, tag %016llx %016llx\n",
                (unsigned long long)p->count, p->reason, p->layer, p->bytes,
                (unsigned long long)p->tag, (unsigned long long)p->regs);
    }
    if (trace_other) {
        fprintf(stderr, "[port] UI packet: %llu more occurrences with other GIF tags\n", (unsigned long long)trace_other);
    }
}

void port_ui_trace_packet(const void *data, size_t bytes, uint32_t layer) {
    static int enabled = -1;
    uint64_t tag[2];

    if (enabled < 0) {
        enabled = getenv("STA_NATIVE_UI_TRACE") != NULL && atexit(report_ui_trace) == 0;
    }
    if (!enabled || bytes < sizeof(tag)) {
        return;
    }
    memcpy(tag, data, sizeof(tag));
    for (size_t i = 0; i < trace_count; ++i) {
        UiTrace *p = &trace[i];
        if (p->tag == tag[0] && p->regs == tag[1] && p->bytes == bytes && p->layer == layer && p->reason == outcome) {
            ++p->count;
            return;
        }
    }
    if (trace_count < sizeof(trace) / sizeof(trace[0])) {
        trace[trace_count++] = (UiTrace){tag[0], tag[1], 1, layer, outcome, bytes};
    } else {
        ++trace_other;
    }
}

int port_ui_skip_run(uint32_t pc, const uint8_t *data, uint32_t top) {
    const UiRecord *record = pending;
    uint32_t bytes, first;
    PortGsUi draw;

    outcome = marked ? PORT_UI_EXPIRED : PORT_UI_UNRECORDED;
    port_ui_cancel();
    if (pc != 0x786 || !record || !render) {
        return 0;
    }
    bytes = record->bytes;
    top &= 1023u;
    first = (1024u - top) * 16;
    if (first > bytes) {
        first = bytes;
    }
    if (memcmp(record->packet, data + 16 * top, first) != 0 ||
        memcmp(record->packet + first, data, bytes - first) != 0) {
        outcome = PORT_UI_UNPACK;
        return 0;
    }
    draw = (PortGsUi){.quads = record->quads, .count = record->count, .prim = record->prim,
                       .texture = record->texture, .surface = record->surface};
    outcome = (PortUiOutcome)render(&draw);
    return outcome == PORT_UI_RECORDED;
}

void port_ui_set_renderer(int (*draw)(const PortGsUi *)) {
    render = draw;
    port_ui_forget();
}

void port_ui_forget(void) {
    queued_mask = 0;
    last_reset = first_sent = last_sent = serial;
    sprite_identity = row_name = element_name = 0;
    memset(glyph_names, 0, sizeof(glyph_names));
    sprite_blend = PORT_UI_BLEND_COMPAT;
    sprite_depth_write = 1;
    sprite_clamp = 1;
    port_ui_cancel();
}

static void clamp_row(PortGsUiVertex *corner, const PortGsUiVertex *other) {
    float edge = corner->x < UI_X0 ? UI_X0 : UI_X1;

    if (other->x >= UI_X0 && other->x <= UI_X1) {
        float t = (edge - corner->x) / (other->x - corner->x);
        corner->y += (other->y - corner->y) * t;
        corner->u += (other->u - corner->u) * t;
        corner->v += (other->v - corner->v) * t;
    }
    corner->x = edge;
}

void port_ui_widescreen(PortGsUiQuad *quads, uint32_t count, uint32_t prim, PortShape shape, int mark,
                        float inset) {
    const long long numerator = port_shape_squeeze_num(shape), denominator = port_shape_squeeze_den(shape);
    const float center = (UI_X0 + UI_X1) * 0.5f;
    float sum = 0.0f, scale;
    int on_frame = 0;
    const int textured = (prim & 0x10u) != 0;
    const uint32_t type = prim & 7u;
    const int cut = textured && (type == 4u || type == 6u);
    const uint32_t corners = type == 3u ? 3u : 4u;
    uint32_t i, k;
    int side, moved;

    if (count == 0 || denominator <= 0 || numerator == denominator) {
        return;
    }
    if (port_menu_place(shape, mark, &side, &moved)) { /* a menu's part, as squeeze_menu_run (gs_squeeze.c) */
        const float anchor = center + (float)side * (UI_X1 - UI_X0) * 0.5f;

        scale = (float)numerator / (float)denominator;
        for (i = 0; i < count; ++i) {
            on_frame = side == 0;
            for (k = 0; k < corners; ++k) {
                on_frame |= quads[i].v[k].x > UI_X0 && quads[i].v[k].x < UI_X1;
            }
            for (k = 0; k < corners && on_frame; ++k) {
                PortGsUiVertex *dst = &quads[i].v[k];
                if (textured || (dst->x > UI_X0 && dst->x < UI_X1)) {
                    dst->x = anchor + (dst->x - anchor) * scale + (float)moved / 16.0f;
                }
            }
        }
        return;
    }
    for (i = 0; i < count; ++i) {
        for (k = 0; k < corners; ++k) {
            float x = quads[i].v[k].x;
            on_frame |= x > UI_X0 && x < UI_X1;
        }
    }
    if (!on_frame) {
        return;
    }
    for (i = 0; i < count; ++i) {
        PortGsUiQuad original = quads[i];
        for (k = 0; k < corners; ++k) {
            PortGsUiVertex *dst = &quads[i].v[k];
            if (cut && (dst->x < UI_X0 || dst->x > UI_X1)) {
                clamp_row(dst, &original.v[k ^ 2u]);
            }
            sum += dst->x;
        }
    }
    scale = (float)numerator / (float)denominator;
    for (i = 0; i < count; ++i) {
        float anchor = center, offset = 0.0f;
        if (mark == PORT_WIDESCREEN_HUD_SIDES) {
            const int left = type == 6u ? quads[i].v[0].x + quads[i].v[3].x < center * 2.0f
                                        : sum < center * (float)(count * corners);
            anchor = left ? UI_X0 : UI_X1;
            offset = left ? inset : -inset;
        }
        for (k = 0; k < corners; ++k) {
            PortGsUiVertex *dst = &quads[i].v[k];
            if (textured || (dst->x > UI_X0 && dst->x < UI_X1)) {
                dst->x = anchor + (dst->x - anchor) * scale + offset;
            }
        }
    }
}

/* The layer may have been built but not yet submitted at the vblank.
   Keep the packet comparison bytes as well as the floating-point corners.
   Older texture handles may already have expired. */
int port_ui_pending(PendingDrawState *s) {
    PortStateIo *io = s->io;
    PORT_STATE(io, serial);
    PORT_STATE(io, first_sent);
    PORT_STATE(io, last_sent);
    PORT_STATE(io, last_reset);
    PORT_STATE(io, queued);
    PORT_STATE(io, queued_mask);
    PORT_STATE(io, sprite_identity);
    PORT_STATE(io, row_name);
    PORT_STATE(io, element_name);
    PORT_STATE(io, element_pieces);
    PORT_STATE(io, glyph_names);
    PORT_STATE(io, sprite_blend);
    PORT_STATE(io, sprite_depth_write);
    PORT_STATE(io, sprite_clamp);
    if (io->loading) memset(records, 0, sizeof(records));
    uint64_t start = serial > RECORDS ? serial - RECORDS : 0;
    if (start < last_reset) start = last_reset;
    for (uint64_t i = start; i < serial; ++i) {
        UiRecord *r = &records[i % RECORDS];
        uint8_t keep = i >= first_sent || (r->prim == 0x43 && !r->texture && r->count == 1);
        PORT_STATE(io, keep);
        if (!keep) continue;
        if (io->loading) r->serial = i;
        PORT_STATE(io, r->count);
        PORT_STATE(io, r->prim);
        PORT_STATE(io, r->bytes);
        if (r->count > PORT_UI_MAX_QUADS || r->bytes > sizeof(r->packet)) return 0;
        PORT_STATE(io, r->surface);
        port_state_bytes(io, r->quads, r->count * sizeof(r->quads[0]));
        port_state_bytes(io, r->packet, r->bytes);
        if (!s->image(s, &r->texture)) return 0;
    }
    return 1;
}
