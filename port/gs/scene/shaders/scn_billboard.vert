#version 450
// An effect's billboards drawn from their records (--draw native; docs/plans/native-renderer.md, step 4b): each
// particle a square facing the screen, placed as VU1's billboard program (0x4EE) places it, by the maths of
// port/platform/billboard_maths.c (checked against VU1 particle by particle: STA_SCENE_RECORD_CHECK). VU1 does not run
// for it.
//
// Six vertices a particle (scn_scene.h's billboard_vertices), the strip's two triangles: corners 0 1 2 and 1 2 3 of
// (-x -y), (-x +y), (+x -y), (+x +y), its size away from its place on the screen, turned by its angle. A particle not
// shown, or whose place is outside the clip test's view, has all six at one point off the picture: nothing drawn.
//
// Placed through its draw's camera as Scene::mesh_matrices holds it (screen and clip): in the game's frame the
// chain's; in a picture between moved part of the way from the frame before's, and turned by instant mouse look, as a
// record's are (scn_between.h). Its size, colour and S T are the frame's.
//
// Not as VU1: the place and S T are not truncated to sixteenths (FTOI4), and the middle two corners' depth is the
// place's always, where VU1 adds it to what another program left in its registers (billboard_maths.h).
#extension GL_GOOGLE_include_directive : require
#include "scn_constants.glsl"

// scn_scene.h's MeshMatrices
struct MeshMatrices {
    mat4 screen;
    mat4 clip;
    vec4 fog;
    vec2 offset;    // XYOFFSET, pixels
    uint clip_test;
    uint flags;
};
layout(std430, set = 0, binding = 0) readonly buffer Matrices { MeshMatrices matrices[]; };

// scn_scene.h's BillboardParticle
struct BillboardParticle {
    vec3 place;    // in the world
    float cosine;  // of its turn on the screen
    vec4 st;       // u0, v0, u1, v1 in texels
    vec2 size;     // across and up, in the world's units
    uint colour;   // RGBA, R in the low byte
    uint flags;    // PRIM's bits and PARTICLE_*
    vec4 size_x;   // its draw's camera's fourth matrix's first column ...
    vec4 size_y;   // ... and second
    uint matrices; // its draw's camera in matrices
    float raise;   // added to every corner's depth
    uvec2 unused;
};
layout(std430, set = 0, binding = 5) readonly buffer Billboards { BillboardParticle particles[]; };
const uint PARTICLE_SHOWN = 0x800u, PARTICLE_ST_TURNED = 0x1000u;

layout(location = 0) noperspective out vec4 v_rgba;
layout(location = 1) noperspective out vec3 v_stq;
layout(location = 2) noperspective out float v_fog;
layout(location = 3) smooth out vec4 v_whole_rgba; // (scn_mesh.vert's; none here)
layout(location = 4) smooth out vec3 v_whole_stq;
layout(location = 5) smooth out float v_whole_fog;
layout(location = 6) flat out uint v_whole;

const uint strip_corner[6] = uint[6](0u, 1u, 2u, 1u, 2u, 3u);
const vec2 sides[4] = vec2[4](vec2(-1.0, -1.0), vec2(-1.0, 1.0), vec2(1.0, -1.0), vec2(1.0, 1.0));

// VU1's clip test: each of x, y, z within |w|
bool inside(vec4 clip) {
    vec3 a = abs(clip.xyz);
    float w = abs(clip.w);
    return a.x <= w && a.y <= w && a.z <= w;
}

// The colour as VU1 hands it on: 0 + its bits as a float, 0 where they are a denormal
vec4 vu_colour(uint colour) {
    uint kept = (colour & 0x7F800000u) == 0u ? 0u : colour;
    return vec4(uvec4(kept, kept >> 8, kept >> 16, kept >> 24) & 0xFFu);
}

// The corner's S T: from (u1, v1) back, or from (u0, v0) on when turned over (billboard_maths.c's order)
vec2 corner_st(vec4 st, uint k, bool turned) {
    vec2 first = turned ? st.xy : st.zw;
    vec2 last = turned ? st.zw : st.xy;
    return vec2(k < 2u ? first.x : last.x, (k & 1u) == 0u ? first.y : last.y);
}

void main() {
    BillboardParticle p = particles[uint(gl_VertexIndex) / 6u];
    uint k = strip_corner[uint(gl_VertexIndex) % 6u];
    MeshMatrices m = matrices[p.matrices];
    vec4 place = vec4(p.place, 1.0);
    vec4 screen = m.screen * place;
    vec4 clip = m.clip * place;

    v_whole_rgba = vec4(0.0);
    v_whole_stq = vec3(0.0);
    v_whole_fog = 0.0;
    v_whole = 0u;
    v_fog = 0.0;
    if ((p.flags & PARTICLE_SHOWN) == 0u || !inside(clip)) {
        gl_Position = vec4(-2.0, -2.0, 0.0, 1.0); // (off the picture: all six alike, nothing drawn)
        v_rgba = vec4(0.0);
        v_stq = vec3(0.0);
        return;
    }
    float q = 1.0 / screen.w;
    vec4 size = p.size_x * p.size.x + p.size_y * p.size.y;
    float sine = sqrt(max(1.0 - p.cosine * p.cosine, 0.0));
    float cx = sides[k].x * size.x * q, cy = sides[k].y * size.y * q;
    float cz = k == 0u ? -size.z * q : k == 3u ? size.z * q : 0.0;
    vec2 corner = vec2(screen.x * q + cx * p.cosine + cy * sine, screen.y * q + cy * p.cosine - cx * sine);
    // (the GS's Z: the whole units of the depth VU1 sends)
    float z = floor(screen.z * q + cz + p.raise);

    vec2 scale = vec2(pc.scale_x, pc.scale_y);
    vec2 at = ((corner - m.offset) * scale + 0.5) / (pc.target_size * scale);
    gl_Position = vec4(at * 2.0 - 1.0, z * pc.depth_scale, 1.0);
    v_rgba = vu_colour(p.colour);
    v_stq = vec3(corner_st(p.st, k, (p.flags & PARTICLE_ST_TURNED) != 0u), 1.0);
}
