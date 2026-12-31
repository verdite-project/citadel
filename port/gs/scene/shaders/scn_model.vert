#version 450
// A model batch drawn from its draw record (docs/plans/native-renderer.md, slice 2): the batch's converted vertices
// (port/include/port/model_vertices.h) placed, lit and fogged by scn_model.glsl, the maths of VU1's mesh programs
// (port/platform/model_maths.c, checked against VU1 vertex by vertex), from the record's set-up.
//
// The batch's strip as a list of triangles, drawn without an index buffer: triangle t (from 2) is the strip's
// vertices t-2, t-1, t, so draw d's gl_VertexIndex starts at zero and is 3 (t - 2) + corner. A triangle is not drawn where its
// last vertex (t) says so (VU1: XYZF2's ADC): its own kick bit, or its fog's carry (scn_model.glsl); all three
// corners then cull it, each working out that vertex's fog. The GPU clips: by the clip test's six planes (VU1's clip
// matrix; without the test, by the eye's), and divides. Depth as the screen's z / w, unrounded (the depth buffer's
// 16 bits round it, as the GS's Z). The
// attributes interpolated in the triangle's own space (S T Q before the divide: scn_draw.frag's "whole" path).
#extension GL_GOOGLE_include_directive : require
#include "scn_constants.glsl"
#define SCN_MODEL_DRAW
#include "scn_model.glsl"

// The draws: gl_InstanceIndex (the draw's firstInstance) picks one
struct ModelDraw {
    uint setup;          // its record's ModelSetup
    uint pass;           // MODEL_INSIDE, MODEL_LIT, MODEL_LIGHT_MAPPED
    uint first_vertex;   // its batch's first vertex in model_vertices
    uint flags;          // DRAWN_*
    uint targets_first;  // its morph targets in model_targets
    uint targets_count;
    vec2 offset;         // the GS's offset (XYOFFSET), in pixels
    vec4 material[3];    // PortModelMaterial
};
const uint DRAWN_FLAT = 1u, DRAWN_OVER_MAP = 2u; // scn_model_draw.h's model_draw_*
layout(std430, set = 0, binding = 3) readonly buffer ModelDraws { ModelDraw model_draws[]; };

layout(location = 0) noperspective out vec4 v_rgba;
layout(location = 1) noperspective out vec3 v_stq;
layout(location = 2) noperspective out float v_fog;
layout(location = 3) smooth out vec4 v_whole_rgba;
layout(location = 4) smooth out vec3 v_whole_stq;
layout(location = 5) smooth out float v_whole_fog;
layout(location = 6) flat out uint v_whole;
layout(location = 7) flat out vec4 fog_range;
layout(location = 8) flat out uint float_fog;

out gl_PerVertex {
    vec4 gl_Position;
    float gl_ClipDistance[7];
};

// How much nearer, in the GS's levels of Z, a draw's depth is taken to be. The game draws an area's own parts first,
// then the objects standing in it (a wall that breaks lies in the very plane of the wall and ceiling around it), and
// where the two came to the same whole Z on the GS the later one, the object, showed. In D32F they tie nowhere: the
// two are cut into other triangles and come by other matrices, and the rounding chose between them pixel by pixel,
// otherwise in each picture. Whole numbers put a surface less than a level behind another at the same Z, or not, as
// the level's edge falls: the nearer half of a level more often than not. So half a level it is, everywhere alike.
float nearer_levels(ModelDraw d) {
    return (d.flags & DRAWN_OVER_MAP) != 0u ? 0.5 : 0.0;
}

// A beam and its spot (port_draw_beam), placed in the aim's frame (its only bone): the eye at the origin, z along the aim.
// Its colour is brightest along the middle and nothing at the edges. Triangles 0 to 3 are the beam, a strip each side of
// its middle; then the spot's, three for each of its slices: a core of one brightness and a glow about it.
const uint BEAM_TRIANGLES = 4u, SPOT_SLICES = 16u;
const float SPOT_CORE = 0.35;            // of its radius
const float BEAM_LEAST_HALF_WIDTH = 0.8; // in the GS's pixels, so it neither breaks up nor vanishes far off
const float SPOT_LEAST_RADIUS = 3.0;

// how much larger a length at a place must be to be `least` GS pixels there
float beam_widen(mat4 screen, vec4 at, float size, float least) {
    float pixels = length((screen * vec4(0.0, size, 0.0, 0.0)).xy) / max(at.w, 1e-4);
    return max(1.0, least / max(pixels, 1e-6));
}

void beam_vertex(ModelDraw d, uint triangle, uint corner) {
    mat4 screen = model_setups[d.setup].screen[0];
    vec3 from = d.material[1].xyz, to = d.material[2].xyz;
    vec3 at;
    float bright, white;
    if (triangle < BEAM_TRIANGLES) {
        // a side's quad: middle and edge, at this end and that
        const uvec2 quad[6] = uvec2[](uvec2(0u, 0u), uvec2(1u, 0u), uvec2(0u, 1u),
                                      uvec2(0u, 1u), uvec2(1u, 0u), uvec2(1u, 1u));
        uvec2 q = quad[(triangle & 1u) * 3u + corner];
        // across it as the eye, on the z axis, sees it
        vec2 lean = to.xy - from.xy;
        float slope = length(lean);
        vec2 across = slope > 1e-4 ? vec2(-lean.y, lean.x) / slope : vec2(1.0, 0.0);
        at = q.y == 0u ? from : to;
        float half_width = d.material[1].w;
        half_width *= beam_widen(screen, screen * vec4(at, 1.0), half_width, BEAM_LEAST_HALF_WIDTH);
        at.xy += across * (triangle < 2u ? half_width : -half_width) * float(q.x);
        bright = q.x == 0u ? 0.6 : 0.0;
        white = q.x == 0u ? 0.25 : 0.0;
    } else {
        uint n = triangle - BEAM_TRIANGLES;
        // the core's triangle, then the glow's two: how far out, and which side of the slice
        const uvec2 slice[9] = uvec2[](uvec2(0u, 0u), uvec2(1u, 0u), uvec2(1u, 1u),
                                       uvec2(1u, 0u), uvec2(2u, 0u), uvec2(1u, 1u),
                                       uvec2(1u, 1u), uvec2(2u, 0u), uvec2(2u, 1u));
        uvec2 q = slice[(n % 3u) * 3u + corner];
        float radius = d.material[2].w;
        radius *= beam_widen(screen, screen * vec4(to, 1.0), radius, SPOT_LEAST_RADIUS);
        float angle = 6.2831853 * float((n / 3u + q.y) % SPOT_SLICES) / float(SPOT_SLICES);
        at = to + vec3(cos(angle), sin(angle), 0.0) * radius * (q.x == 0u ? 0.0 : q.x == 1u ? SPOT_CORE : 1.0);
        bright = q.x == 2u ? 0.0 : 1.0;
        white = q.x == 2u ? 0.0 : 0.6;
    }
    vec4 p = screen * vec4(at, 1.0);
    vec2 window = p.xy - (d.offset - 0.5 / vec2(pc.scale_x, pc.scale_y)) * p.w;
    gl_Position = vec4(window * (2.0 / pc.target_size) - p.w, p.z * pc.depth_scale, p.w);
    gl_ClipDistance[0] = p.w;
    for (int i = 1; i < 7; ++i) {
        gl_ClipDistance[i] = 1.0;
    }
    v_whole = 1u;
    v_whole_rgba = v_rgba = vec4(mix(d.material[0].rgb, vec3(255.0), white), d.material[0].a * bright);
    v_whole_stq = v_stq = vec3(0.0, 0.0, 1.0);
    v_whole_fog = v_fog = 255.0;
}

void main() {
    ModelDraw d = model_draws[gl_InstanceIndex];
    fog_range = model_setups[d.setup].fog;
    float_fog = pc.flags & DRAW_MODEL_MATERIAL;
    uint local = uint(gl_VertexIndex);
    uint closing = local / 3u + 2u;          // the triangle's last vertex in the strip
    uint index = closing - 2u + local % 3u;  // this corner's
    if (d.pass == 4u) {
        beam_vertex(d, local / 3u, local % 3u);
        return;
    }
    if (d.pass == 3u) { // instanced billboard, camera-facing even during a mouse turn
        vec4 center = model_setups[d.setup].screen[0][3];
        vec4 clip = model_setups[d.setup].clip[0][3];
        vec4 shape = d.material[2];
        vec2 corner = vec2(index >> 1u, index & 1u);
        vec2 side = (corner * 2.0 - 1.0) * shape.xy;
        float cosine = clamp(shape.z, -1.0, 1.0);
        float sine = sqrt(max(0.0, 1.0 - cosine * cosine));
        vec2 delta = mat2(cosine, -sine, sine, cosine) * side;
        vec2 pixel = center.xy + delta;
        // The reference truncates XY to 12.4 and wraps at 4096. Reproduce
        // that discontinuity only for geometry comparisons. On the native
        // path a large particle continues smoothly through the viewport.
        if ((pc.flags & DRAW_MODEL_MATERIAL) == 0u && center.w > 0.0) {
            pixel = mod(trunc(pixel * (16.0 / center.w)), 65536.0) * (center.w / 16.0);
        }
        vec2 window = pixel - (d.offset - 0.5 / vec2(pc.scale_x, pc.scale_y)) * center.w;
        gl_Position = vec4(window * (2.0 / pc.target_size) - center.w,
                           (center.z + shape.w * center.w) * pc.depth_scale, center.w);
        for (int i = 0; i < 6; ++i) {
            gl_ClipDistance[i] = 1.0;
        }
        gl_ClipDistance[6] = any(greaterThan(abs(clip.xyz), vec3(abs(clip.w)))) ? -1.0 : 1.0;
        v_whole = 1u;
        vec4 colour = d.material[0];
        // VU1 0x56B copies RGBA through a float addition. It flushes
        // subnormal packed colours to zero. Keep that quirk confined to
        // the comparison path, alongside the wrapped screen positions.
        if ((pc.flags & DRAW_MODEL_MATERIAL) == 0u && colour.b < 128.0 &&
            (uint(colour.a) & 127u) == 0u) colour = vec4(0.0);
        v_whole_rgba = v_rgba = colour;
        v_whole_stq = v_stq = vec3(mix(d.material[1].xy, d.material[1].zw, corner), 1.0);
        v_whole_fog = v_fog = 255.0;
        return;
    }
    ModelTargetsAt targets = ModelTargetsAt(d.targets_first, d.targets_count);
    ModelPlaced p = model_place(d.setup, d.material, d.pass, model_vertices[d.first_vertex + index], index, targets);
    uint closing_flags = p.flags;
    if (index != closing) {
        ModelPlaced last = model_place(d.setup, d.material, d.pass, model_vertices[d.first_vertex + closing],
                                       closing, targets);
        closing_flags = last.flags;
        if ((d.flags & DRAWN_FLAT) != 0u) {
            p.colour = last.colour;
        }
    }
    // Every corner has the same sign. One extra clip plane rejects the whole triangle
    // even on devices where the optional shaderCullDistance feature is absent.
    gl_ClipDistance[6] = (closing_flags & (MODEL_PLACED_NO_KICK | MODEL_PLACED_FOGGED_OUT)) != 0u ? -1.0 : 1.0;

    // Keep homogeneous coordinates through clipping, including a corner exactly at the eye.
    vec2 scale = vec2(pc.scale_x, pc.scale_y);
    vec2 window = p.screen.xy - (d.offset - 0.5 / scale) * p.screen.w;
    gl_Position = vec4(window * (2.0 / pc.target_size) - p.screen.w,
                       (p.screen.z + nearer_levels(d) * p.screen.w) * pc.depth_scale, p.screen.w);
    bool clip_test = d.pass != MODEL_INSIDE && model_setups[d.setup].counts.z != 0u;
    if (clip_test) {
        gl_ClipDistance[0] = p.clip.w - p.clip.x;
        gl_ClipDistance[1] = p.clip.w + p.clip.x;
        gl_ClipDistance[2] = p.clip.w - p.clip.y;
        gl_ClipDistance[3] = p.clip.w + p.clip.y;
        gl_ClipDistance[4] = p.clip.w - p.clip.z;
        gl_ClipDistance[5] = p.clip.w + p.clip.z;
    } else {
        gl_ClipDistance[0] = p.screen.w;
        for (int i = 1; i < 6; i++) {
            gl_ClipDistance[i] = 1.0;
        }
    }

    // Convert before interpolation so a negative corner cannot cut a hole in the strip.
    p.colour.a = model_draw_alpha(p.colour.a);
    // Compare the same per-corner inputs as the packed reference. Retain
    // fractional lighting in the normal floating-point material path.
    if ((pc.flags & DRAW_MODEL_MATERIAL) == 0u) {
        p.colour = trunc(p.colour);
    }
    v_rgba = p.colour;
    v_stq = p.stq; // unused, the fragment shader selects the smooth attributes
    v_fog = p.fog;
    v_whole = clip_test ? 1u : 2u;
    v_whole_rgba = p.colour;
    v_whole_stq = p.stq;
    v_whole_fog = p.fog;
}
