/* The native renderer's front end (gs_front.h): GIF packets, the GS's registers and its vertex queue
   (GS User's Manual 3 and 7). */
#include <stdlib.h>
#include <string.h>

#include "gs_front.h"
#include "port/savestate.h"
#include "gs_swizzle.h"

/* the registers (GS User's Manual 7) */
enum {
    REG_PRIM = 0x00, REG_RGBAQ = 0x01, REG_ST = 0x02, REG_UV = 0x03, REG_XYZF2 = 0x04, REG_XYZ2 = 0x05,
    REG_TEX0_1 = 0x06, REG_TEX0_2 = 0x07, REG_CLAMP_1 = 0x08, REG_CLAMP_2 = 0x09, REG_FOG = 0x0A,
    REG_XYZF3 = 0x0C, REG_XYZ3 = 0x0D, REG_TEX1_1 = 0x14, REG_TEX1_2 = 0x15, REG_TEX2_1 = 0x16, REG_TEX2_2 = 0x17,
    REG_XYOFFSET_1 = 0x18, REG_XYOFFSET_2 = 0x19, REG_PRMODECONT = 0x1A, REG_PRMODE = 0x1B, REG_TEXCLUT = 0x1C,
    REG_SCANMSK = 0x22,
    REG_TEXA = 0x3B, REG_FOGCOL = 0x3D, REG_SCISSOR_1 = 0x40, REG_SCISSOR_2 = 0x41, REG_ALPHA_1 = 0x42,
    REG_ALPHA_2 = 0x43, REG_DIMX = 0x44, REG_DTHE = 0x45, REG_COLCLAMP = 0x46, REG_TEST_1 = 0x47, REG_TEST_2 = 0x48,
    REG_PABE = 0x49, REG_FBA_1 = 0x4A, REG_FBA_2 = 0x4B, REG_FRAME_1 = 0x4C, REG_FRAME_2 = 0x4D, REG_ZBUF_1 = 0x4E,
    REG_ZBUF_2 = 0x4F, REG_BITBLTBUF = 0x50, REG_TRXPOS = 0x51, REG_TRXREG = 0x52, REG_TRXDIR = 0x53,
    REG_HWREG = 0x54
};

/* the GIF's modes and its PACKED register descriptors */
enum { GIF_PACKED = 0, GIF_REGLIST = 1, GIF_IMAGE = 2 };
enum { PACKED_PRIM = 0x0, PACKED_RGBAQ = 0x1, PACKED_ST = 0x2, PACKED_UV = 0x3, PACKED_XYZF2 = 0x4,
       PACKED_XYZ2 = 0x5, PACKED_FOG = 0xA, PACKED_AD = 0xE, PACKED_NOP = 0xF };

#define GIF_PATHS 4
#define TEX2_MASK 0xFFFFFFE003F00000ull /* TEX2 writes TEX0's PSM and its CLUT fields */

typedef struct {
    int active;
    int mode;
    uint32_t loops_left, nreg, reg_index;
    uint64_t regs;
} GifPath;

typedef struct {
    GsContextRegs regs;
    uint64_t xyoffset;
} Context;

struct GsFront {
    GsBackEnd back;
    GifPath paths[GIF_PATHS];

    Context contexts[2];
    uint64_t prim, prmode, prmodecont, texclut, scanmsk, texa, fogcol, dimx, dthe, colclamp, pabe;
    uint64_t bitbltbuf, trxpos, trxreg;
    uint32_t cbp0, cbp1; /* the CLUT's last bases (CLD 2 to 5) */

    /* the vertex being built, and the queue */
    uint32_t rgba, fog, uv;
    float s, t, q, packed_q;
    GsVertex queue[3];
    int queued;
    uint32_t vertex_serial;

    /* an image transfer from the EE */
    int uploading;
    uint32_t upload_bytes_done, upload_bytes_total;
};

GsFront *gs_front_create(const GsBackEnd *back) {
    GsFront *front = calloc(1, sizeof(*front));

    if (front != NULL) {
        front->back = *back;
        front->q = front->packed_q = 1.0f;
        front->prmodecont = 1;
    }
    return front;
}

void gs_front_destroy(GsFront *front) {
    free(front);
}

uint32_t gs_front_vertex_serial(const GsFront *front) {
    return front->vertex_serial;
}

static uint32_t field(uint64_t value, int lo, int bits) {
    return (uint32_t)((value >> lo) & ((1ull << bits) - 1));
}

static float as_float(uint32_t bits) {
    float f;

    memcpy(&f, &bits, 4);
    return f;
}

/* ---- Primitives ------------------------------------------------------------------------------ */
static uint64_t attributes(const GsFront *front) {
    return (front->prmodecont & 1) ? front->prim : front->prmode;
}

static void draw_state(const GsFront *front, GsPrim *out) {
    uint64_t attr = attributes(front);
    const Context *context = &front->contexts[(attr >> 9) & 1];
    out->flags = ((uint32_t)attr & 0x7F8) | ((uint32_t)front->scanmsk & 3u) << GS_PRIM_SCANMSK_SHIFT;
    out->ctx = context->regs;
    out->xyoffset[0] = (int32_t)field(context->xyoffset, 0, 16);
    out->xyoffset[1] = (int32_t)field(context->xyoffset, 32, 16);
    out->texa = front->texa;
    out->fogcol = front->fogcol;
    out->dimx = front->dimx;
    out->dthe = front->dthe;
    out->colclamp = front->colclamp;
    out->pabe = front->pabe;
}

void gs_front_model_state(GsFront *front, uint32_t prim, GsPrim *out) {
    gs_front_write(front, REG_PRIM, prim);
    memset(out, 0, sizeof(*out));
    out->type = GS_TRIANGLE;
    draw_state(front, out);
}

static void emit(GsFront *front, uint32_t type, int count) {
    GsPrim prim;

    memset(&prim, 0, sizeof(prim));
    for (int i = 0; i < count; i++) {
        prim.v[i] = front->queue[i];
    }
    prim.type = type;
    draw_state(front, &prim);
    front->back.draw(front->back.ctx, &prim);
}

/* A vertex kick; `draw` is 0 for XYZ3 and XYZF3, which queue the vertex without drawing. */
static void kick(GsFront *front, uint64_t xy, uint32_t z, uint32_t fog, int draw) {
    uint64_t attr = attributes(front);
    const Context *context = &front->contexts[(attr >> 9) & 1];
    GsVertex *v = &front->queue[front->queued++];
    uint32_t type = field(front->prim, 0, 3);

    v->x = (int32_t)field(xy, 0, 16) - (int32_t)field(context->xyoffset, 0, 16);
    v->y = (int32_t)field(xy, 16, 16) - (int32_t)field(context->xyoffset, 32, 16);
    v->z = z;
    v->rgba = front->rgba;
    v->s = front->s;
    v->t = front->t;
    v->q = front->q;
    v->uv = front->uv;
    v->fog = fog;
    v->serial = front->vertex_serial++;

    switch (type) {
    case GS_POINT:
        if (draw) {
            emit(front, GS_POINT, 1);
        }
        front->queued = 0;
        break;
    case GS_LINE:
    case GS_SPRITE:
        if (front->queued == 2) {
            if (draw) {
                emit(front, type, 2);
            }
            front->queued = 0;
        }
        break;
    case GS_LINE_STRIP:
        if (front->queued == 2) {
            if (draw) {
                emit(front, GS_LINE, 2);
            }
            front->queue[0] = front->queue[1];
            front->queued = 1;
        }
        break;
    case GS_TRIANGLE:
        if (front->queued == 3) {
            if (draw) {
                emit(front, GS_TRIANGLE, 3);
            }
            front->queued = 0;
        }
        break;
    case GS_TRIANGLE_STRIP:
        if (front->queued == 3) {
            if (draw) {
                emit(front, GS_TRIANGLE, 3);
            }
            front->queue[0] = front->queue[1];
            front->queue[1] = front->queue[2];
            front->queued = 2;
        }
        break;
    case GS_TRIANGLE_FAN:
        if (front->queued == 3) {
            if (draw) {
                emit(front, GS_TRIANGLE, 3);
            }
            front->queue[1] = front->queue[2];
            front->queued = 2;
        }
        break;
    default: /* 7: the GS draws nothing */
        front->queued = 0;
        break;
    }
}

/* ---- Textures and transfers ------------------------------------------------------------------ */
static int is_palette(uint32_t psm) {
    return psm == GS_PSMT8 || psm == GS_PSMT4 || psm == GS_PSMT8H || psm == GS_PSMT4HL || psm == GS_PSMT4HH;
}

/* TEX0 or TEX2 written: its CLD says whether the CLUT is loaded (GS User's Manual 3.4.6). */
static void write_tex0(GsFront *front, Context *context, uint64_t value) {
    uint32_t cbp = field(value, 37, 14), cld = field(value, 61, 3);
    int load = 0;

    context->regs.tex0 = value;
    switch (cld) {
    case 1:
        load = 1;
        break;
    case 2:
        load = 1;
        front->cbp0 = cbp;
        break;
    case 3:
        load = 1;
        front->cbp1 = cbp;
        break;
    case 4:
        load = cbp != front->cbp0;
        front->cbp0 = cbp;
        break;
    case 5:
        load = cbp != front->cbp1;
        front->cbp1 = cbp;
        break;
    default:
        break;
    }
    if (load && is_palette(field(value, 20, 6))) {
        front->back.load_clut(front->back.ctx, value, front->texclut);
    }
}

static uint32_t bits_per_pixel(uint32_t psm) {
    switch (psm) {
    case GS_PSMCT32:
    case GS_PSMZ32:
        return 32;
    case GS_PSMCT24:
    case GS_PSMZ24:
        return 24;
    case GS_PSMCT16:
    case GS_PSMCT16S:
    case GS_PSMZ16:
    case GS_PSMZ16S:
        return 16;
    case GS_PSMT8:
    case GS_PSMT8H:
        return 8;
    default:
        return 4;
    }
}

static void write_trxdir(GsFront *front, uint64_t value) {
    switch (field(value, 0, 2)) {
    case 0: { /* from the EE */
        uint64_t pixels = (uint64_t)field(front->trxreg, 0, 12) * field(front->trxreg, 32, 12);

        front->uploading = 1;
        front->upload_bytes_done = 0;
        front->upload_bytes_total = (uint32_t)(pixels * bits_per_pixel(field(front->bitbltbuf, 56, 6)) / 8);
        break;
    }
    case 2:
        front->back.copy(front->back.ctx, front->bitbltbuf, front->trxpos, front->trxreg);
        front->uploading = 0;
        break;
    default: /* to the EE (the game does not read the GS back), or off */
        front->uploading = 0;
        break;
    }
}

static void image_data(GsFront *front, const uint8_t *data, size_t bytes) {
    GsUpload upload;
    size_t left;

    if (!front->uploading) {
        return;
    }
    left = front->upload_bytes_total - front->upload_bytes_done;
    upload.bitbltbuf = front->bitbltbuf;
    upload.trxpos = front->trxpos;
    upload.trxreg = front->trxreg;
    upload.first_byte = front->upload_bytes_done;
    upload.data = data;
    upload.bytes = bytes < left ? bytes : left;
    if (upload.bytes != 0) {
        front->back.upload(front->back.ctx, &upload);
    }
    front->upload_bytes_done += (uint32_t)upload.bytes;
    if (front->upload_bytes_done >= front->upload_bytes_total) {
        front->uploading = 0;
    }
}

/* ---- Registers ------------------------------------------------------------------------------- */
void gs_front_write(GsFront *front, uint32_t reg, uint64_t value) {
    Context *c1 = &front->contexts[0], *c2 = &front->contexts[1];

    switch (reg) {
    case REG_PRIM:
        front->prim = value;
        front->queued = 0;
        break;
    case REG_RGBAQ:
        front->rgba = (uint32_t)value;
        front->q = as_float((uint32_t)(value >> 32));
        break;
    case REG_ST:
        front->s = as_float((uint32_t)value);
        front->t = as_float((uint32_t)(value >> 32));
        break;
    case REG_UV:
        front->uv = field(value, 0, 14) | field(value, 16, 14) << 16;
        break;
    case REG_XYZF2:
    case REG_XYZF3:
        kick(front, value, field(value, 32, 24), field(value, 56, 8), reg == REG_XYZF2);
        break;
    case REG_XYZ2:
    case REG_XYZ3:
        kick(front, value, (uint32_t)(value >> 32), front->fog, reg == REG_XYZ2);
        break;
    case REG_FOG:
        front->fog = field(value, 56, 8);
        break;
    case REG_TEX0_1:
    case REG_TEX0_2:
        write_tex0(front, &front->contexts[reg - REG_TEX0_1], value);
        break;
    case REG_TEX2_1:
    case REG_TEX2_2: {
        Context *c = &front->contexts[reg - REG_TEX2_1];

        write_tex0(front, c, (c->regs.tex0 & ~TEX2_MASK) | (value & TEX2_MASK));
        break;
    }
    case REG_CLAMP_1: c1->regs.clamp = value; break;
    case REG_CLAMP_2: c2->regs.clamp = value; break;
    case REG_TEX1_1: c1->regs.tex1 = value; break;
    case REG_TEX1_2: c2->regs.tex1 = value; break;
    case REG_XYOFFSET_1: c1->xyoffset = value; break;
    case REG_XYOFFSET_2: c2->xyoffset = value; break;
    case REG_SCISSOR_1: c1->regs.scissor = value; break;
    case REG_SCISSOR_2: c2->regs.scissor = value; break;
    case REG_ALPHA_1: c1->regs.alpha = value; break;
    case REG_ALPHA_2: c2->regs.alpha = value; break;
    case REG_TEST_1: c1->regs.test = value; break;
    case REG_TEST_2: c2->regs.test = value; break;
    case REG_FBA_1: c1->regs.fba = value; break;
    case REG_FBA_2: c2->regs.fba = value; break;
    case REG_FRAME_1: c1->regs.frame = value; break;
    case REG_FRAME_2: c2->regs.frame = value; break;
    case REG_ZBUF_1: c1->regs.zbuf = value; break;
    case REG_ZBUF_2: c2->regs.zbuf = value; break;
    case REG_PRMODECONT: front->prmodecont = value; break;
    case REG_PRMODE: front->prmode = value; break;
    case REG_TEXCLUT: front->texclut = value; break;
    case REG_SCANMSK: front->scanmsk = value; break;
    case REG_TEXA: front->texa = value; break;
    case REG_FOGCOL: front->fogcol = value; break;
    case REG_DIMX: front->dimx = value; break;
    case REG_DTHE: front->dthe = value; break;
    case REG_COLCLAMP: front->colclamp = value; break;
    case REG_PABE: front->pabe = value; break;
    case REG_BITBLTBUF: front->bitbltbuf = value; break;
    case REG_TRXPOS: front->trxpos = value; break;
    case REG_TRXREG: front->trxreg = value; break;
    case REG_TRXDIR: write_trxdir(front, value); break;
    case REG_HWREG: image_data(front, (const uint8_t *)&value, 8); break;
    default: /* TEXFLUSH, MIPTBP, SIGNAL, FINISH, LABEL: nothing to draw */
        break;
    }
}

/* ---- The GIF --------------------------------------------------------------------------------- */
static void packed(GsFront *front, uint32_t desc, uint64_t lo, uint64_t hi) {
    switch (desc) {
    case PACKED_PRIM:
        gs_front_write(front, REG_PRIM, lo & 0x7FF);
        break;
    case PACKED_RGBAQ:
        front->rgba = field(lo, 0, 8) | field(lo, 32, 8) << 8 | field(hi, 0, 8) << 16 | field(hi, 32, 8) << 24;
        front->q = front->packed_q;
        break;
    case PACKED_ST:
        front->s = as_float((uint32_t)lo);
        front->t = as_float((uint32_t)(lo >> 32));
        front->packed_q = as_float((uint32_t)hi);
        break;
    case PACKED_UV:
        front->uv = field(lo, 0, 14) | field(lo, 32, 14) << 16;
        break;
    case PACKED_XYZF2: {
        uint64_t xy = field(lo, 0, 16) | (uint64_t)field(lo, 32, 16) << 16;

        kick(front, xy, field(hi, 4, 24), field(hi, 36, 8), !field(hi, 47, 1));
        break;
    }
    case PACKED_XYZ2: {
        uint64_t xy = field(lo, 0, 16) | (uint64_t)field(lo, 32, 16) << 16;

        kick(front, xy, (uint32_t)hi, front->fog, !field(hi, 47, 1));
        break;
    }
    case PACKED_FOG:
        front->fog = field(hi, 36, 8);
        break;
    case PACKED_AD:
        gs_front_write(front, field(hi, 0, 8), lo);
        break;
    case PACKED_NOP:
        break;
    default: /* TEX0_1 to XYZ3 (0x6 to 0xD): the register itself */
        gs_front_write(front, desc, lo);
        break;
    }
}

static void start_tag(GsFront *front, GifPath *path, uint64_t lo, uint64_t hi) {
    path->loops_left = field(lo, 0, 15);
    path->mode = (int)field(lo, 58, 2);
    path->nreg = field(lo, 60, 4);
    if (path->nreg == 0) {
        path->nreg = 16;
    }
    path->regs = hi;
    path->reg_index = 0;
    path->active = path->loops_left != 0;
    if (path->mode == GIF_PACKED && field(lo, 46, 1)) {
        gs_front_write(front, REG_PRIM, field(lo, 47, 11));
    }
}

/* One 64-bit REGLIST word. */
static void reglist_word(GsFront *front, GifPath *path, uint64_t word) {
    uint32_t desc = (uint32_t)(path->regs >> (4 * path->reg_index)) & 0xF;

    if (desc != PACKED_AD && desc != PACKED_NOP) {
        gs_front_write(front, desc, word);
    }
    if (++path->reg_index == path->nreg) {
        path->reg_index = 0;
        path->loops_left--;
    }
}

void gs_front_gif(GsFront *front, int path_number, const void *data, size_t bytes) {
    GifPath *path = &front->paths[path_number & (GIF_PATHS - 1)];
    const uint8_t *p = data;
    size_t qwords = bytes / 16;

    for (size_t i = 0; i < qwords; i++, p += 16) {
        uint64_t lo, hi;

        memcpy(&lo, p, 8);
        memcpy(&hi, p + 8, 8);
        if (!path->active) {
            start_tag(front, path, lo, hi);
            continue;
        }
        switch (path->mode) {
        case GIF_PACKED:
            packed(front, (uint32_t)(path->regs >> (4 * path->reg_index)) & 0xF, lo, hi);
            if (++path->reg_index == path->nreg) {
                path->reg_index = 0;
                path->loops_left--;
            }
            break;
        case GIF_REGLIST:
            reglist_word(front, path, lo);
            if (path->loops_left != 0) {
                reglist_word(front, path, hi);
            }
            break;
        default: { /* IMAGE (and 3, which the GS treats as IMAGE): every qword of it in the packet in one call */
            size_t run = qwords - i < path->loops_left ? qwords - i : path->loops_left;
            image_data(front, p, run * 16);
            path->loops_left -= (uint32_t)run;
            i += run - 1;
            p += (run - 1) * 16;
            break;
        }
        }
        if (path->loops_left == 0) {
            path->active = 0;
        }
    }
}

void gs_front_state(GsFront *front, struct PortStateIo *io) {
    GsBackEnd back = front->back; /* (the host's: this run's, whatever the state holds) */

    port_state_bytes(io, front, sizeof(*front));
    front->back = back;
}
