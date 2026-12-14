/* VU1's shadow program as plain float maths (port/include/port/shadow_maths.h) */
#include <math.h>
#include <string.h>

#include "port/shadow_maths.h"

#pragma STDC FP_CONTRACT OFF /* (each product rounded, as VU1's are: no fused multiply-adds) */

#define FIRST_BONE 0          /* (VU1 0x18 + 4 * the corner's w) */
#define BEHIND_EYE_TRIES 16   /* (VU1 tries until the moved corner is not behind the eye: none seen past one) */
#define CORNER_A 0
#define CORNER_B 1
#define CORNER_C 2

typedef struct {
    float v[4];
} Vec4;

/* a corner and its move along the light on the screen; inside 0 when the corner is outside the clip test's view */
typedef struct {
    int inside;
    PortShadowPoint corner, moved;
} Extruded;

/* a triangle's three corners and their moves on the screen (A B C, a b c) */
typedef struct {
    PortShadowPoint corners[3], moved[3];
} Volume;

/* m times (x, y, z, w), VU layout */
static Vec4 transform(const PortDrawMatrix m, Vec4 in) {
    Vec4 out;

    for (int lane = 0; lane < 4; lane++) {
        out.v[lane] = m[0][lane] * in.v[0] + m[1][lane] * in.v[1] + m[2][lane] * in.v[2] + m[3][lane] * in.v[3];
    }
    return out;
}

static float length(const float v[3]) {
    return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

/* the normal's dot with the light over the edges' lengths and the light's: how far from edge-on, against what the
   corners' rounding can move the normal (a thin triangle's more than its cosine says) */
static float facing_measure(Vec4 e1, Vec4 e2, const float light[4], float dot) {
    float lengths = length(e1.v) * length(e2.v) * length(light);

    return lengths > 0.0f ? dot / lengths : 0.0f;
}

/* VU1's CLIP: which of +x -x +y -y +z -z (bits 0-5) the point is past (|lane| beyond |w|) */
static uint32_t outside(Vec4 p) {
    float w = fabsf(p.v[3]);
    uint32_t judge = 0;

    for (int f = 0; f < 3; f++) {
        if (fabsf(p.v[f]) > w) {
            judge |= (p.v[f] < 0.0f ? 2u : 1u) << (f * 2);
        }
    }
    return judge;
}

/* a and b's cross product as VU1's OPMULA and OPMSUB work it (a.yzx * b.zxy - b.yzx * a.zxy) */
static Vec4 cross(Vec4 a, Vec4 b) {
    Vec4 out = {{a.v[1] * b.v[2] - b.v[1] * a.v[2], a.v[2] * b.v[0] - b.v[2] * a.v[0],
                 a.v[0] * b.v[1] - b.v[0] * a.v[1], 0.0f}};
    return out;
}

static Vec4 lerp(Vec4 from, Vec4 to, float t_from, float t_to) {
    Vec4 out;

    for (int lane = 0; lane < 4; lane++) {
        out.v[lane] = from.v[lane] * t_from + to.v[lane] * t_to;
    }
    return out;
}

/* the moved corner, outside the clip test's view, brought back toward the corner (inside) to the farthest plane it
   is past (0x71F-0x745): t of the way back, each plane's t its distance over the two's */
static Vec4 back_to_planes(Vec4 corner, Vec4 moved, uint32_t moved_out) {
    float t = 0.0f;

    for (int f = 0; f < 3; f++) {
        float to_plus = fabsf(corner.v[f] - corner.v[3]) + fabsf(moved.v[f] - moved.v[3]);
        float to_minus = fabsf(corner.v[f] + corner.v[3]) + fabsf(moved.v[f] + moved.v[3]);
        float plane_t = 0.0f;

        if (moved_out & (1u << (2 * f))) {
            plane_t = fabsf(moved.v[f] - moved.v[3]) * (1.0f / to_plus);
        } else if (moved_out & (2u << (2 * f))) {
            plane_t = fabsf(moved.v[f] + moved.v[3]) * (1.0f / to_minus);
        }
        t = fmaxf(t, plane_t);
    }
    return lerp(corner, moved, t, 1.0f - t);
}

/* clip space to the GS's screen: the camera's third matrix, over w, scaled about the centre, in whole sixteenths */
static PortShadowPoint to_screen(const PortShadowSetting *s, Vec4 clip) {
    Vec4 p = transform(s->camera[2], clip);
    float q = 1.0f / p.v[3];
    float at[3];
    PortShadowPoint out;

    for (int lane = 0; lane < 3; lane++) {
        float centre = lane < 2 ? s->shadow->centre[lane] : 0.0f, scale = lane < 2 ? s->shadow->scale[lane] : 1.0f;

        at[lane] = truncf(((p.v[lane] * q - centre) * scale + centre) * 16.0f) / 16.0f;
    }
    out.x = at[0];
    out.y = at[1];
    out.z = at[2];
    return out;
}

/* a corner (in the world) and its move along the light to the screen (0x702) */
static Extruded extrude(const PortShadowSetting *s, Vec4 world) {
    Extruded out = {0};
    Vec4 moved_world = world;
    Vec4 corner, moved;

    for (int lane = 0; lane < 3; lane++) {
        moved_world.v[lane] = world.v[lane] + s->shadow->light[lane];
    }
    world.v[3] = moved_world.v[3] = 1.0f;
    corner = transform(s->camera[1], world);
    moved = transform(s->camera[1], moved_world);
    if (outside(corner) != 0) {
        return out; /* (the triangle dropped) */
    }
    for (int tries = 0; outside(moved) != 0 && signbit(moved.v[3]); tries++) {
        float per_span = 1.0f / (corner.v[2] - moved.v[2]);

        if (tries == BEHIND_EYE_TRIES) {
            return out;
        }
        /* (onto clip space's z = 1) */
        moved = lerp(corner, moved, (1.0f - moved.v[2]) * per_span, (corner.v[2] - 1.0f) * per_span);
    }
    if (outside(moved) != 0) {
        moved = back_to_planes(corner, moved, outside(moved));
    }
    out.inside = 1;
    out.corner = to_screen(s, corner);
    out.moved = to_screen(s, moved);
    return out;
}

/* each triangle's sign (0x6C7-0x6F6): a side subtracts where it faces one way on the screen, the caps by theirs */
static uint32_t subtracting(const Volume *volume) {
    const PortShadowPoint *p = volume->corners, *m = volume->moved;
    /* a side's quad (its corner, its moved, the next corner): (moved - corner) x (next - corner) below 0 subtracts;
       in the strip, side A-B is triangles 2 and 3, B-C 4 and 5, C-A 1 and 6 */
    static const struct {
        int from, to;
        uint32_t triangles;
    } sides[3] = {{CORNER_A, CORNER_B, 0x0Cu}, {CORNER_B, CORNER_C, 0x30u}, {CORNER_C, CORNER_A, 0x42u}};
    uint32_t out = 0;

    for (int i = 0; i < 3; i++) {
        PortShadowPoint from = p[sides[i].from];
        Vec4 out_edge = {{m[sides[i].from].x - from.x, m[sides[i].from].y - from.y, 0, 0}};
        Vec4 along = {{p[sides[i].to].x - from.x, p[sides[i].to].y - from.y, 0, 0}};

        if (signbit(cross(out_edge, along).v[2])) {
            out |= sides[i].triangles;
        }
    }
    /* the far cap (c a b): (b - c) x (a - c) below 0; the near one (B C A): (C - B) x (B - A) not below 0 */
    {
        Vec4 cb = {{m[CORNER_B].x - m[CORNER_C].x, m[CORNER_B].y - m[CORNER_C].y, 0, 0}};
        Vec4 ca = {{m[CORNER_A].x - m[CORNER_C].x, m[CORNER_A].y - m[CORNER_C].y, 0, 0}};
        Vec4 bc = {{p[CORNER_C].x - p[CORNER_B].x, p[CORNER_C].y - p[CORNER_B].y, 0, 0}};
        Vec4 ab = {{p[CORNER_B].x - p[CORNER_A].x, p[CORNER_B].y - p[CORNER_A].y, 0, 0}};

        if (signbit(cross(cb, ca).v[2])) {
            out |= 0x80u;
        }
        if (!signbit(cross(bc, ab).v[2])) {
            out |= 0x01u;
        }
    }
    return out;
}

PortShadowPlaced port_shadow_place(const PortShadowSetting *setting, const PortDrawShadowTriangle *triangle) {
    PortShadowPlaced out;
    Vec4 world[3], normal, e1, e2;
    Volume volume;
    float facing;

    memset(&out, 0, sizeof(out));
    for (int k = 0; k < 3; k++) {
        const int32_t *c = triangle->corners[k];
        Vec4 local = {{(float)c[0] / 16.0f, (float)c[1] / 16.0f, (float)c[2] / 16.0f, 1.0f}};

        world[k] = transform(setting->bones[FIRST_BONE + (c[3] & 3)], local);
    }
    for (int lane = 0; lane < 4; lane++) {
        e1.v[lane] = world[CORNER_B].v[lane] - world[CORNER_A].v[lane];
        e2.v[lane] = world[CORNER_C].v[lane] - world[CORNER_A].v[lane];
    }
    normal = cross(e1, e2);
    facing = normal.v[0] * setting->shadow->light[0] + normal.v[1] * setting->shadow->light[1] +
             normal.v[2] * setting->shadow->light[2];
    out.facing = facing_measure(e1, e2, setting->shadow->light, facing);
    if (!signbit(facing)) {
        return out; /* (faces the light) */
    }
    for (int k = 0; k < 3; k++) {
        Extruded e = extrude(setting, world[k]);

        if (!e.inside) {
            return out;
        }
        volume.corners[k] = e.corner;
        volume.moved[k] = e.moved;
    }
    out.drawn = 1;
    out.strip[0] = volume.corners[CORNER_B];
    out.strip[1] = volume.corners[CORNER_C];
    out.strip[2] = volume.corners[CORNER_A];
    out.strip[3] = volume.moved[CORNER_A];
    out.strip[4] = volume.corners[CORNER_B];
    out.strip[5] = volume.moved[CORNER_B];
    out.strip[6] = volume.corners[CORNER_C];
    out.strip[7] = volume.moved[CORNER_C];
    out.strip[8] = volume.moved[CORNER_A];
    out.strip[9] = volume.moved[CORNER_B];
    out.subtracts = subtracting(&volume);
    return out;
}
