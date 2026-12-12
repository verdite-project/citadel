#version 450
// A model batch drawn from its draw record (docs/plans/native-renderer.md, slice 2): the batch's converted vertices
// (port/include/port/model_vertices.h) placed, lit and fogged by scn_model.glsl, the maths of VU1's mesh programs
// (port/platform/model_maths.c, checked against VU1 vertex by vertex), from the record's set-up. Written in step 2b;
// step 2c draws with it.
//
// The batch's strip as a list of triangles, drawn without an index buffer: triangle t (from 2) is the strip's
// vertices t-2, t-1, t, so draw d's gl_VertexIndex - its first is 3 (t - 2) + corner. A triangle is not drawn where
// its last vertex (t) says so (VU1: XYZF2's ADC): its own kick bit, or its fog's carry (scn_model.glsl); all three
// corners then cull it, each working out that vertex's fog. The GPU clips: by the clip test's six planes (VU1's clip
// matrix; without the test, by the eye's), and divides. Depth as the screen's z / w, unrounded (D32F). The
// attributes interpolated in the triangle's own space (S T Q before the divide: scn_draw.frag's "whole" path).
#extension GL_GOOGLE_include_directive : require
#include "scn_constants.glsl"
#include "scn_model.glsl"

// The draws: gl_InstanceIndex (the draw's firstInstance) picks one
struct ModelDraw {
    uint setup;          // its record's ModelSetup
    uint pass;           // MODEL_INSIDE, MODEL_LIT, MODEL_LIGHT_MAPPED
    uint first_vertex;   // its batch's first vertex in model_vertices
    uint vertex_count;
    uint targets_first;  // its morph targets in model_targets
    uint targets_count;
    vec2 offset;         // the GS's offset (XYOFFSET), in pixels
    vec4 material[3];    // PortModelMaterial
};
layout(std430, set = 0, binding = 3) readonly buffer ModelDraws { ModelDraw model_draws[]; };

layout(location = 0) noperspective out vec4 v_rgba;
layout(location = 1) noperspective out vec3 v_stq;
layout(location = 2) noperspective out float v_fog;
layout(location = 3) smooth out vec4 v_whole_rgba;
layout(location = 4) smooth out vec3 v_whole_stq;
layout(location = 5) smooth out float v_whole_fog;
layout(location = 6) flat out uint v_whole;

out gl_PerVertex {
    vec4 gl_Position;
    float gl_ClipDistance[6];
    float gl_CullDistance[1];
};

void main() {
    ModelDraw d = model_draws[gl_InstanceIndex];
    uint local = uint(gl_VertexIndex) - d.first_vertex;
    uint closing = local / 3u + 2u;          // the triangle's last vertex in the strip
    uint index = closing - 2u + local % 3u;  // this corner's
    ModelTargetsAt targets = ModelTargetsAt(d.targets_first, d.targets_count);
    ModelPlaced p = model_place(d.setup, d.material, d.pass, model_vertices[d.first_vertex + index], index, targets);
    uint closing_flags = p.flags;
    if (index != closing) {
        closing_flags = model_place(d.setup, d.material, d.pass, model_vertices[d.first_vertex + closing], closing,
                                    targets).flags;
    }
    gl_CullDistance[0] = (closing_flags & (MODEL_PLACED_NO_KICK | MODEL_PLACED_FOGGED_OUT)) != 0u ? -1.0 : 1.0;

    float q = 1.0 / p.screen.w;
    vec2 window = p.screen.xy * q - d.offset;
    vec2 scale = vec2(pc.scale_x, pc.scale_y);
    vec2 at = (window * scale + 0.5) / (pc.target_size * scale);
    // (times w: the GPU's clipping and its divide give back the same place)
    gl_Position = vec4(at * 2.0 - 1.0, p.screen.z * q * pc.depth_scale, 1.0) * p.screen.w;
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

    v_rgba = p.colour;
    v_stq = p.stq * q;
    v_fog = p.fog;
    v_whole = 1u;
    v_whole_rgba = p.colour;
    v_whole_stq = p.stq;
    v_whole_fog = p.fog;
}
