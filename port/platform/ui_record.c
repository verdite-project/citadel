#include "port/ui_record.h"

#include <math.h>
#include <string.h>

#define RECORDS 256u
#define PACKED_QUAD_BYTES (9u * 16u)
#define SPRITES 16u
#define MOST_QWORDS (1u + PORT_UI_MAX_QUADS * 5u)
#define UI_X0 1728.0f
#define UI_X1 2368.0f
#define UI_Y0 1824.0f

typedef struct UiRecord {
    uint64_t serial;
    uint32_t count, prim, bytes;
    const PortModelTexture *texture;
    PortGsUiQuad quads[PORT_UI_MAX_QUADS];
    uint8_t packet[MOST_QWORDS * 16u];
} UiRecord;

static UiRecord records[RECORDS];
static PortGsUiQuad queued[SPRITES];
static uint32_t queued_mask;
static uint64_t serial, last_sent, first_sent;
static const UiRecord *pending;
static int (*render)(const PortGsUi *);

int port_ui_on(void) {
    return render != NULL;
}

void port_ui_quad(uint32_t index, const float xy[4][2], const float uv[4], uint32_t rgba, int rotated) {
    uint32_t i;
    float u[] = {uv[0] + 0.5f, uv[0] + uv[2] + (rotated ? 0.5f : -0.5f)};
    float v[] = {uv[1] + 0.5f, uv[1] + uv[3] + (rotated ? 0.5f : -0.5f)};

    if (index >= SPRITES) {
        return;
    }
    queued_mask &= ~(1u << index);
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
    memcpy(record->quads, quads, count * sizeof(quads[0]));
    return record;
}

static uint32_t mark_for(const UiRecord *record) {
    return 0x07000000u | (PORT_UI_MARK_NUM << 16) | (uint32_t)(record->serial & 0xFFFFu);
}

uint32_t port_ui_flush(uint32_t count, uint32_t prim, const PortModelTexture *texture, const void *tag,
                       const void *packed_quads) {
    uint32_t mask = queued_mask;
    UiRecord *record;

    queued_mask = 0;
    if (count == 0 || count > SPRITES || mask != (1u << count) - 1) {
        return 0;
    }
    record = keep(queued, count, prim, texture, 16 + count * PACKED_QUAD_BYTES);
    if (!record) {
        return 0;
    }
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

void port_ui_frame_sent(void) {
    first_sent = last_sent;
    last_sent = serial;
    pending = NULL;
}

void port_ui_mark(uint32_t mark) {
    const UiRecord *record = &records[mark % RECORDS];
    pending = render && (record->serial & 0xFFFFu) == mark && record->serial >= first_sent &&
              record->serial < last_sent ? record : NULL;
}

void port_ui_cancel(void) {
    pending = NULL;
}

int port_ui_skip_run(uint32_t pc, const uint8_t *data, uint32_t top) {
    const UiRecord *record = pending;
    uint32_t bytes, first;
    PortGsUi draw;

    pending = NULL;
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
        return 0;
    }
    draw = (PortGsUi){record->quads, record->count, record->prim, 0, record->texture};
    return render(&draw);
}

void port_ui_set_renderer(int (*draw)(const PortGsUi *)) {
    render = draw;
    port_ui_forget();
}

void port_ui_forget(void) {
    queued_mask = 0;
    first_sent = last_sent = serial;
    pending = NULL;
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

    if (count == 0 || denominator <= 0 || numerator == denominator) {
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
