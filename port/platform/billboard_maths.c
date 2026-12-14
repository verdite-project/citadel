/* VU1's billboard program as plain float maths (port/include/port/billboard_maths.h) */
#include <math.h>
#include <string.h>

#include "port/billboard_maths.h"

#define GS_TRIANGLE_STRIP 4u
#define FLOAT_EXPONENT 0x7F800000u

/* m times (x, y, z, w), VU layout (a column a qword) */
static void transform(const PortDrawMatrix m, const float in[4], float out[4]) {
    for (int lane = 0; lane < 4; lane++) {
        out[lane] = m[0][lane] * in[0] + m[1][lane] * in[1] + m[2][lane] * in[2] + m[3][lane] * in[3];
    }
}

/* inside the clip test's view: each of x, y, z within |w| (VU1's CLIP) */
static int inside(const float clip[4]) {
    float w = fabsf(clip[3]);

    return fabsf(clip[0]) <= w && fabsf(clip[1]) <= w && fabsf(clip[2]) <= w;
}

/* the colour as VU1 hands it on: 0 + its bits as a float, which the VU makes 0 where they are a denormal */
static uint32_t vu_colour(uint32_t colour) {
    return (colour & FLOAT_EXPONENT) == 0 ? 0u : colour;
}

PortBillboardPlaced port_billboard_place(const PortDrawMatrix camera[4], float raise,
                                         const PortDrawParticle *particle) {
    static const float sides[4][2] = {{-1.0f, -1.0f}, {-1.0f, 1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}};
    const PortDrawParticle *p = particle;
    float place[4] = {p->place[0], p->place[1], p->place[2], 1.0f};
    float screen[4], clip[4], size[4];
    float q, cosine, sine, st[4][2];
    PortBillboardPlaced out;
    int turned = (p->flags & PORT_DRAW_PARTICLE_ST_TURNED) != 0;

    memset(&out, 0, sizeof(out));
    transform(camera[0], place, screen);
    transform(camera[1], place, clip);
    for (int lane = 0; lane < 4; lane++) {
        size[lane] = camera[3][0][lane] * p->size[0] + camera[3][1][lane] * p->size[1];
    }
    out.prim = (GS_TRIANGLE_STRIP | p->flags) & PORT_DRAW_PARTICLE_PRIM;
    out.colour = vu_colour(p->colour);
    out.w = screen[3];
    out.drawn = inside(clip) && (p->flags & PORT_DRAW_PARTICLE_SHOWN) != 0;
    q = 1.0f / screen[3];
    cosine = p->cosine;
    sine = sqrtf(fmaxf(1.0f - cosine * cosine, 0.0f));
    /* (the strip's corners' S T: from (u1, v1) back, or from (u0, v0) on when turned over) */
    st[0][0] = turned ? p->st[0] : p->st[2];
    st[0][1] = turned ? p->st[1] : p->st[3];
    st[1][0] = turned ? p->st[0] : p->st[2];
    st[1][1] = turned ? p->st[3] : p->st[1];
    st[2][0] = turned ? p->st[2] : p->st[0];
    st[2][1] = turned ? p->st[1] : p->st[3];
    st[3][0] = turned ? p->st[2] : p->st[0];
    st[3][1] = turned ? p->st[3] : p->st[1];
    for (int k = 0; k < 4; k++) {
        float cx = sides[k][0] * size[0] * q, cy = sides[k][1] * size[1] * q;
        /* (the depth: the place's, and the size's own depth at the first and last corners, as VU1 adds it) */
        float cz = k == 0 ? -size[2] * q : k == 3 ? size[2] * q : 0.0f;
        PortBillboardCorner *c = &out.corners[k];

        c->x = screen[0] * q + cx * cosine + cy * sine;
        c->y = screen[1] * q + cy * cosine - cx * sine;
        c->z = screen[2] * q + cz + raise;
        c->u = st[k][0];
        c->v = st[k][1];
    }
    return out;
}
