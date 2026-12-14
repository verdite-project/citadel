/* The widescreen's 2D squeeze (port/include/port/gs_squeeze.h), Holyland's read_gif and squeeze_x. */
#include "port/gs_squeeze.h"

#include <string.h>

enum {
    REG_PRIM = 0x00,
    REG_ST = 0x02,
    REG_UV = 0x03,
    REG_XYZF2 = 0x04,
    REG_XYZ2 = 0x05,
    REG_TEX0_1 = 0x06,
    REG_TEX0_2 = 0x07,
    REG_XYZF3 = 0x0C,
    REG_XYZ3 = 0x0D,
    REG_XYOFFSET_1 = 0x18,
    REG_XYOFFSET_2 = 0x19,
    REG_FRAME_1 = 0x4C,
    REG_FRAME_2 = 0x4D,
    REG_BITBLTBUF = 0x50,
};

enum { DESCRIPTOR_AD = 0xE };

#define PRIM_TYPE 7u    /* the type: */
#define PRIM_STRIP 4u   /* a triangle strip */
#define PRIM_SPRITE 6u  /* a sprite */
#define PRIM_TME 0x10u  /* textured */
#define PRIM_CTXT 0x200u /* context 2 */

void gs_squeeze_init(GsSqueeze *squeeze, uint32_t frame_offset_x, uint32_t frame_width, int paths) {
    memset(squeeze, 0, sizeof(*squeeze));
    squeeze->shape.across = 4;
    squeeze->shape.down = 3;
    squeeze->frame_offset_x = frame_offset_x;
    squeeze->frame_width = frame_width;
    squeeze->squeezed_paths = paths;
    squeeze->mark = PORT_WIDESCREEN_2D;
    squeeze->drawn_width[0] = frame_width;
    squeeze->drawn_width[1] = frame_width;
    for (int path = 0; path < 4; path++) {
        squeeze->paths[path].nreg = 16;
    }
}

static int drawn_slot(const GsSqueeze *squeeze, uint32_t tbp) {
    for (int i = 0; i < GS_SQUEEZE_DRAWN; i++) {
        if (squeeze->drawn_tbp[i] == tbp + 1) {
            return i;
        }
    }
    return -1;
}

static int is_drawn_picture(const GsSqueeze *squeeze, uint32_t tbp) {
    return drawn_slot(squeeze, tbp) >= 0;
}

/* A FRAME register written: the buffer is a picture the GS drew from now on, whatever its width; drawing goes to the
   frame only while it is as wide as the frame (a narrower one is a texture's: STA's shadow mask, its glows) */
static void buffer_drawn(GsSqueeze *squeeze, int context, uint64_t frame) {
    uint32_t tbp = ((uint32_t)frame & 0x1FF) << 5;

    squeeze->drawn_width[context] = (uint32_t)(frame >> 16 & 0x3F) * 64;
    if (is_drawn_picture(squeeze, tbp)) {
        return;
    }
    squeeze->drawn_tbp[squeeze->drawn_next] = tbp + 1;
    squeeze->drawn_next = (squeeze->drawn_next + 1) % GS_SQUEEZE_DRAWN;
}

/* An image sent to the GS (BITBLTBUF's DBP): a buffer there is the game's texture again, not a picture drawn */
static void image_sent(GsSqueeze *squeeze, uint64_t bitbltbuf) {
    int slot = drawn_slot(squeeze, (uint32_t)(bitbltbuf >> 32) & 0x3FFF);

    if (slot >= 0) {
        squeeze->drawn_tbp[slot] = 0;
    }
}

static int squeezing(const GsSqueeze *squeeze, int path) {
    return (squeeze->squeezed_paths >> path & 1) &&
           (long long)squeeze->shape.across * 3 != (long long)squeeze->shape.down * 4;
}

/* A 16-bit field of a register's data: X, U at byte 0; Y, V at byte 4 packed (PACKED's own layout) or 2 */
static int get_field(const uint8_t *data, int byte) {
    return data[byte] | (data[byte + 1] << 8);
}

static void set_field(uint8_t *data, int byte, int value) {
    data[byte] = (uint8_t)value;
    data[byte + 1] = (uint8_t)(value >> 8);
}

static int second_field(int packed) {
    return packed ? 4 : 2;
}

/* Whether a primitive of PRIM prim is the frame's 2D now: drawn into the frame at its draw offset, and not a picture
   the GS drew */
static int is_frames_2d(const GsSqueeze *squeeze, uint32_t prim) {
    int context = (prim & PRIM_CTXT) != 0;

    return squeeze->draw_offset_x[context] == squeeze->frame_offset_x &&
           squeeze->drawn_width[context] == squeeze->frame_width &&
           !((prim & PRIM_TME) && is_drawn_picture(squeeze, squeeze->tbp[context]));
}

/* ... and the path's primitive now: the path squeezed too */
static int is_2d_now(const GsSqueeze *squeeze, int path) {
    return squeezing(squeeze, path) && is_frames_2d(squeeze, squeeze->paths[path].prim);
}

static int is_past_edge(int x, int left, int right) {
    return x < left || x > right;
}

/* The run's point across the frame's edge from point `i` on the same row: a sprite's other corner, a strip's point
   two before or after (STA's 2D strips are two rows); -1 if none is on the frame */
static int row_partner(uint32_t prim, const GsSqueezePoint *run, unsigned count, unsigned i, int left, int right) {
    int candidates[2] = {-1, -1};

    if ((prim & PRIM_TYPE) == PRIM_SPRITE) {
        candidates[0] = (int)(i ^ 1u);
    } else {
        candidates[0] = (int)i - 2;
        candidates[1] = (int)i + 2;
    }
    for (int c = 0; c < 2; c++) {
        int n = candidates[c];

        if (n >= 0 && (unsigned)n < count && !is_past_edge(run[n].x, left, right)) {
            return n;
        }
    }
    return -1;
}

static int moved_along(int from, int to, double t) {
    return from + (int)((to - from) * t + (to >= from ? 0.5 : -0.5));
}

/* A textured point past the frame's edge moved onto it, its Y and texture coordinate cut in proportion along the row
   (as the PS2's scissor cut the picture); with nothing on the frame on its row, onto the edge as it is (it draws
   nothing there) */
static void cut_at_edge(uint32_t prim, GsSqueezePoint *run, unsigned count, unsigned i, int left, int right) {
    GsSqueezePoint *v = &run[i];
    int edge = v->x < left ? left : right;
    int n = row_partner(prim, run, count, i, left, right);

    if (n >= 0) {
        const GsSqueezePoint *o = &run[n];
        double t = (double)(edge - v->x) / (double)(o->x - v->x);

        v->y = moved_along(v->y, o->y, t);
        if (v->has_uv && o->has_uv) {
            v->u = moved_along(v->u, o->u, t) & 0x3FFF;
            v->v = moved_along(v->v, o->v, t) & 0x3FFF;
        }
    }
    v->x = edge;
}

/* The middle of the piece point `i` is in: a sprite's two corners, else the whole run */
static int piece_middle(uint32_t prim, const GsSqueezePoint *run, unsigned count, unsigned i) {
    unsigned first = 0;
    long long sum = 0;

    if ((prim & PRIM_TYPE) == PRIM_SPRITE && (i | 1u) < count) {
        first = i & ~1u;
        count = first + 2;
    }
    if (count == first) {
        return 0;
    }
    for (unsigned n = first; n < count; n++) {
        sum += run[n].x;
    }
    return (int)(sum / (long long)(count - first));
}

/* Where point `i` is squeezed about, and how far it is moved after: the frame's middle; or, for the HUD
   (PORT_WIDESCREEN_HUD_SIDES), the frame's edge on its piece's side, moved in to the HUD area's */
static int anchor_of(const GsSqueeze *squeeze, uint32_t prim, const GsSqueezePoint *run, unsigned count, unsigned i,
                     int *moved) {
    int left = (int)squeeze->frame_offset_x;
    int right = left + (int)squeeze->frame_width * 16;
    int middle = (left + right) / 2;

    *moved = 0;
    if (squeeze->mark != PORT_WIDESCREEN_HUD_SIDES) {
        return middle;
    }
    if (piece_middle(prim, run, count, i) < middle) {
        *moved = squeeze->hud_inset;
        return left;
    }
    *moved = -squeeze->hud_inset;
    return right;
}

/* A run's points squeezed. Left alone: a run wholly off the frame (what the game parks off the screen); an
   untextured point at or past an edge (a fill reaching the edge). Cut at the edge first: a textured strip's or
   sprite's point past it. */
static void squeeze_points(const GsSqueeze *squeeze, uint32_t prim, GsSqueezePoint *run, unsigned count) {
    int left = (int)squeeze->frame_offset_x;
    int right = left + (int)squeeze->frame_width * 16;
    int textured = (prim & PRIM_TME) != 0;
    int cuttable = textured && ((prim & PRIM_TYPE) == PRIM_STRIP || (prim & PRIM_TYPE) == PRIM_SPRITE);
    int on_frame = 0;

    for (unsigned i = 0; i < count; i++) {
        on_frame |= run[i].x > left && run[i].x < right;
    }
    if (!on_frame) {
        return;
    }
    for (unsigned i = 0; i < count && cuttable; i++) {
        if (is_past_edge(run[i].x, left, right)) {
            cut_at_edge(prim, run, count, i, left, right);
        }
    }
    /* (in order: a point's piece's middle is read from the points squeezed so far, as it always was) */
    for (unsigned i = 0; i < count; i++) {
        int moved = 0;
        int anchor = anchor_of(squeeze, prim, run, count, i, &moved);

        if (!textured && (run[i].x <= left || run[i].x >= right)) {
            continue;
        }
        run[i].x = port_shape_squeeze_x(squeeze->shape, run[i].x, anchor) + moved;
    }
}

void gs_squeeze_points(const GsSqueeze *squeeze, uint32_t prim, GsSqueezePoint *points, unsigned count) {
    if ((long long)squeeze->shape.across * 3 == (long long)squeeze->shape.down * 4 || !is_frames_2d(squeeze, prim)) {
        return;
    }
    for (unsigned first = 0; first < count; first += GS_SQUEEZE_RUN) {
        unsigned n = count - first < GS_SQUEEZE_RUN ? count - first : GS_SQUEEZE_RUN;

        squeeze_points(squeeze, prim, points + first, n);
    }
}

/* The path's run ended: its vertices squeezed in their packets */
static void squeeze_run(GsSqueeze *squeeze, int path) {
    GsSqueezePath *p = &squeeze->paths[path];
    GsSqueezePoint points[GS_SQUEEZE_RUN];
    unsigned count = p->run_count < GS_SQUEEZE_RUN ? p->run_count : GS_SQUEEZE_RUN; /* (take_vertex keeps it so) */

    for (unsigned i = 0; i < count; i++) {
        const GsSqueezeVertex *v = &p->run[i];

        points[i].x = get_field(v->xyz, 0);
        points[i].y = get_field(v->xyz, second_field(v->xyz_packed));
        points[i].has_uv = v->uv != NULL;
        points[i].u = v->uv != NULL ? get_field(v->uv, 0) & 0x3FFF : 0;
        points[i].v = v->uv != NULL ? get_field(v->uv, second_field(v->uv_packed)) & 0x3FFF : 0;
    }
    squeeze_points(squeeze, p->prim, points, count);
    for (unsigned i = 0; i < count; i++) {
        const GsSqueezeVertex *v = &p->run[i];

        set_field(v->xyz, 0, points[i].x);
        set_field(v->xyz, second_field(v->xyz_packed), points[i].y);
        if (v->uv != NULL) {
            set_field(v->uv, 0, (get_field(v->uv, 0) & ~0x3FFF) | points[i].u);
            set_field(v->uv, second_field(v->uv_packed),
                      (get_field(v->uv, second_field(v->uv_packed)) & ~0x3FFF) | points[i].v);
        }
    }
    p->run_count = 0;
}

/* A vertex's position: held in the run, with the texture coordinate it is drawn with */
static void take_vertex(GsSqueeze *squeeze, int path, uint8_t *data, int packed) {
    GsSqueezePath *p = &squeeze->paths[path];
    GsSqueezeVertex *v;

    if (!is_2d_now(squeeze, path)) {
        return;
    }
    if (p->run_count == GS_SQUEEZE_RUN) {
        squeeze_run(squeeze, path);
    }
    v = &p->run[p->run_count++];
    v->xyz = data;
    v->xyz_packed = packed;
    v->uv = p->uv;
    v->uv_packed = p->uv_packed;
}

/* A register's write: data is its 64 bits as the register takes them (A+D, REGLIST) or as PACKED gives them */
static void take_register(GsSqueeze *squeeze, int path, uint32_t reg, uint8_t *data, int packed) {
    GsSqueezePath *p = &squeeze->paths[path];
    uint64_t value;

    memcpy(&value, data, sizeof(value));
    switch (reg) {
    case REG_PRIM:
        squeeze_run(squeeze, path);
        p->prim = (uint32_t)value & 0x7FF;
        break;
    case REG_UV:
        p->uv = data;
        p->uv_packed = packed;
        break;
    case REG_ST:
        p->uv = NULL; /* (an ST is not cut) */
        break;
    case REG_TEX0_1:
    case REG_TEX0_2:
        squeeze->tbp[reg - REG_TEX0_1] = (uint32_t)value & 0x3FFF;
        break;
    case REG_XYZF2:
    case REG_XYZ2:
    case REG_XYZF3:
    case REG_XYZ3:
        take_vertex(squeeze, path, data, packed);
        break;
    case REG_XYOFFSET_1:
    case REG_XYOFFSET_2:
        if (!packed) {
            squeeze->draw_offset_x[reg - REG_XYOFFSET_1] = (uint32_t)value & 0xFFFF;
        }
        break;
    case PORT_GS_REG_WIDESCREEN:
        if (!packed) {
            squeeze->mark = (int)(value & 0xFF);
        }
        break;
    case REG_FRAME_1:
    case REG_FRAME_2:
        if (!packed) {
            buffer_drawn(squeeze, (int)(reg - REG_FRAME_1), value);
        }
        break;
    case REG_BITBLTBUF:
        if (!packed) {
            image_sent(squeeze, value);
        }
        break;
    default:
        break;
    }
}

static void begin_tag(GsSqueezePath *p, const uint64_t *qword) {
    uint64_t tag = qword[0];
    uint32_t nloop = (uint32_t)(tag & 0x7FFF);

    p->flg = (uint32_t)((tag >> 58) & 3);
    p->nreg = (uint32_t)(tag >> 60);
    if (p->nreg == 0) {
        p->nreg = 16;
    }
    p->regs = qword[1];
    p->reg = 0;
    if ((tag >> 46) & 1) {
        p->prim = (uint32_t)(tag >> 47) & 0x7FF; /* PRE */
    }
    if (p->flg == 0) {
        p->left = nloop * p->nreg;
    } else if (p->flg == 1) {
        p->left = (nloop * p->nreg + 1) / 2;
        p->dwords = nloop * p->nreg;
    } else {
        p->left = nloop;
    }
}

static void next_reg(GsSqueezePath *p) {
    p->reg = p->reg + 1 == p->nreg ? 0 : p->reg + 1;
}

void gs_squeeze_gif(GsSqueeze *squeeze, int path, uint64_t *qwords, size_t count) {
    GsSqueezePath *p;
    size_t i = 0;

    if (path < 0 || path > 3) {
        return;
    }
    p = &squeeze->paths[path];
    while (i < count) {
        uint64_t *qword = &qwords[i * 2];

        if (p->left == 0) {
            squeeze_run(squeeze, path); /* (a tag: a run ends) */
            begin_tag(p, qword);
            i++;
            continue;
        }
        if (p->flg == 0) { /* PACKED */
            uint32_t descriptor = (uint32_t)(p->regs >> (p->reg * 4)) & 0xF;

            if (descriptor == DESCRIPTOR_AD) {
                take_register(squeeze, path, (uint32_t)(qword[1] & 0xFF), (uint8_t *)qword, 0);
            } else {
                take_register(squeeze, path, descriptor, (uint8_t *)qword, 1);
            }
            next_reg(p);
            p->left--;
            i++;
        } else if (p->flg == 1) { /* REGLIST: two registers a qword (an odd count's last half is padding) */
            for (int half = 0; half < 2 && p->dwords != 0; half++, p->dwords--) {
                take_register(squeeze, path, (uint32_t)(p->regs >> (p->reg * 4)) & 0xF, (uint8_t *)&qword[half], 0);
                next_reg(p);
            }
            p->left--;
            i++;
        } else { /* IMAGE: data passed over */
            size_t n = count - i < p->left ? count - i : p->left;

            p->left -= (uint32_t)n;
            i += n;
        }
    }
    squeeze_run(squeeze, path); /* (the run and the UV point into this call's qwords) */
    p->uv = NULL;
}
