#version 450
// A model batch drawn from its draw record (docs/plans/native-renderer.md, slice 2): the batch's converted vertices
// (port/include/port/model_vertices.h) placed, lit and fogged by scn_model.glsl, the maths of VU1's mesh programs
// (port/platform/model_maths.c, checked against VU1 vertex by vertex), from the record's set-up.
//
// The batch's strip as a list of triangles, drawn without an index buffer: triangle t (from 2) is the strip's
// vertices t-2, t-1, t, so draw d's gl_VertexIndex starts at zero and is 3 (t - 2) + corner (the corners in an order
// of their own: corner_in_order). A triangle is not drawn where
// its last vertex (t) says so (VU1: XYZF2's ADC): its own kick bit, or its fog's carry (scn_model.glsl); all three
// corners then cull it, each working out that vertex's fog. The GPU clips: by the clip test's six planes (VU1's clip
// matrix; without the test, by the eye's), and divides. Depth as the screen's z / w, unrounded (D32F). The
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

bool placed_before(vec3 a, vec3 b) {
    return a.x != b.x ? a.x < b.x : a.y != b.y ? a.y < b.y : a.z < b.z;
}

// Which of the strip's three vertices from `first` is the triangle's corner'th, in the order of their places in the
// model. The maps draw some faces twice, in two meshes (area 33: a dark floor and the glow over it), the same three
// corners in another order: the GS's whole Z ties and the later one shows. The clipping and the rasteriser's depth
// round by the corners' order, and D32F keeps the last bit, so the two faces came apart by it, pixel by pixel, and
// flashed as the view swayed. In one order both have the same depth to the bit, and GREATER_OR_EQUAL ties as the GS.
uint corner_in_order(uint first, uint corner) {
    vec3 a = model_vertices[first].position, b = model_vertices[first + 1u].position,
         c = model_vertices[first + 2u].position;
    // how many of the others come before each (of two in one place, the strip's first)
    bool ba = placed_before(b, a), ca = placed_before(c, a), cb = placed_before(c, b);
    uint rank_a = uint(ba) + uint(ca);
    uint rank_b = uint(!ba) + uint(cb);
    return rank_a == corner ? 0u : rank_b == corner ? 1u : 2u;
}

// How much nearer, in the GS's levels of Z, a draw's depth is taken to be. The game draws an area's own parts first,
// then the objects standing in it (a wall that breaks lies in the very plane of the wall and ceiling around it), and
// where the two came to the same whole Z on the GS the later one, the object, showed. In D32F they tie nowhere: the
// two are cut into other triangles and come by other matrices, and the rounding chose between them pixel by pixel,
// otherwise in each picture. Whole numbers put a surface less than a level behind another at the same Z, or not, as
// the level's edge falls: the nearer half of a level more often than not. So half a level it is, everywhere alike.
float nearer_levels(ModelDraw d) {
    return (d.flags & DRAWN_OVER_MAP) != 0u ? 0.5 : 0.0;
}

void main() {
    ModelDraw d = model_draws[gl_InstanceIndex];
    fog_range = model_setups[d.setup].fog;
    float_fog = pc.flags & DRAW_MODEL_MATERIAL;
    uint local = uint(gl_VertexIndex);
    uint closing = local / 3u + 2u;          // the triangle's last vertex in the strip
    uint index = closing - 2u + local % 3u;  // this corner's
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
    index = closing - 2u + corner_in_order(d.first_vertex + closing - 2u, local % 3u);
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
