#version 450
// A model batch drawn from its draw record (--draw native; docs/plans/native-renderer.md, step 2c): the batch's
// converted vertices (port/include/port/model_vertices.h, in the model store) placed, lit and fogged by
// scn_model.glsl, the maths of VU1's mesh programs (port/platform/model_maths.c, checked against VU1 vertex by vertex),
// from its record's set-up. VU1 does not run for it.
//
// The batch's strip as a list of triangles, drawn without an index buffer: triangle t (from 2) is the strip's
// vertices t-2, t-1, t, so gl_VertexIndex is 3 (t - 2) + corner. A triangle is not drawn where its last vertex (t)
// says so (VU1: XYZF2's ADC): its own kick bit, or its fog's carry (scn_model.glsl); all three corners then cull it,
// each working out that vertex's flags. Each draw is two instances, ModelDraw gl_InstanceIndex / 2: the first draws
// the batch clipped by the GPU against the clip test's six planes (without the test, the eye's); the second, for a
// pass with VU1's clip test or none (not 0x372's), what the VU keeps behind the eye and the GS draws mirrored (the VU
// tests |x|, |y|, |z| against |w|; the game's lit passes rely on it: scn_mesh.vert), its clip coordinates negated.
//
// Placed by its record's matrices as Scene::mesh_matrices holds them (each bone's screen and clip): in the game's
// frame the set-up's own; in a picture between moved part of the way from the frame before's, and turned by
// instant mouse look, as a mesh's are (scn_between.h). Its colours, S T and fog are the frame's.
//
// Z as the GS's (whole units of the screen's z / w), interpolated on the screen. The colours and S T Q on the screen
// too where the triangle lies wholly in front of the eye, as the GS does; else in the triangle's own space
// (scn_draw.frag's "whole": a corner behind the eye has no place on the screen to interpolate from).
#extension GL_GOOGLE_include_directive : require
#include "scn_constants.glsl"
#include "scn_model.glsl"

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

// scn_scene.h's ModelDraw
struct ModelDraw {
    uint setup;          // its record's ModelSetup
    uint pass;           // MODEL_INSIDE, MODEL_LIT, MODEL_LIGHT_MAPPED
    uint first_vertex;   // its batch's first vertex in model_vertices
    uint vertex_count;
    uint first_target;   // its morph targets in model_targets
    uint target_count;
    uint matrices;       // its record's four in matrices, bone by bone
    uint flags;          // MODEL_FLAT
    vec4 material[3];    // PortModelMaterial
};
layout(std430, set = 0, binding = 4) readonly buffer ModelDraws { ModelDraw model_draws[]; };
const uint MODEL_FLAT = 1u;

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
};

// The screen's w of the batch's vertex k as drawn, where it is the vertex's own place by its bone (no morph, no
// positions' wave): else -1, taken as behind the eye
float corner_w(ModelDraw d, uint k) {
    uint s = d.setup;
    bool moved = model_setups[s].morph.x != 0u || (model_setups[s].morph.z & MODEL_EFFECT_POSITION_WAVE) != 0u;
    if (d.pass != MODEL_INSIDE && moved) {
        return -1.0;
    }
    ModelVertex v = model_vertices[d.first_vertex + k];
    uint bone = d.pass == MODEL_INSIDE || (v.bone & 3u) >= model_setups[s].counts.x ? 0u : (v.bone & 3u);
    return (matrices[d.matrices + bone].screen * vec4(v.position, 1.0)).w;
}

// A colour as VU1 hands it to the GS: FTOI0 (toward zero, saturating) and the low 8 bits of each
vec4 gs_colour(vec4 colour) {
    ivec4 whole = ivec4(clamp(trunc(colour), -2147483648.0, 2147483520.0));
    return vec4(uvec4(whole) & 0xFFu);
}

void main() {
    ModelDraw d = model_draws[gl_InstanceIndex >> 1];
    float side = (gl_InstanceIndex & 1) == 0 ? 1.0 : -1.0; // (the mirror's: the clip coordinates negated)
    uint local = uint(gl_VertexIndex);
    uint closing = local / 3u + 2u;          // the triangle's last vertex in the strip
    uint index = closing - 2u + local % 3u;  // this corner's
    ModelTargetsAt targets = ModelTargetsAt(d.first_target, d.target_count);
    ModelPlaced p = model_place(d.setup, d.material, d.pass, model_vertices[d.first_vertex + index], index, targets);
    ModelPlaced last = p;
    if (index != closing) {
        last = model_place(d.setup, d.material, d.pass, model_vertices[d.first_vertex + closing], closing, targets);
    }
    // (the triangle the closing vertex does not kick: every corner's clip distance below 0, so none of it is drawn)
    bool kicked = (last.flags & (MODEL_PLACED_NO_KICK | MODEL_PLACED_FOGGED_OUT)) == 0u;

    MeshMatrices m = matrices[d.matrices + p.bone];
    vec4 object = vec4(p.object, 1.0);
    vec4 screen = m.screen * object;
    vec4 clip = m.clip * object;
    float q = 1.0 / screen.w;
    vec2 scale = vec2(pc.scale_x, pc.scale_y);
    vec2 at = ((screen.xy * q - m.offset) * scale + 0.5) / (pc.target_size * scale);
    float z = floor(screen.z * q);
    // (times w: the GPU's clipping and its divide give back the same place)
    gl_Position = vec4(at * 2.0 - 1.0, z * pc.depth_scale, 1.0) * (screen.w * side);
    vec4 sided = clip * side;
    if (d.pass != MODEL_INSIDE && m.clip_test != 0u) {
        gl_ClipDistance[0] = sided.w - sided.x;
        gl_ClipDistance[1] = sided.w + sided.x;
        gl_ClipDistance[2] = sided.w - sided.y;
        gl_ClipDistance[3] = sided.w + sided.y;
        gl_ClipDistance[4] = sided.w - sided.z;
        gl_ClipDistance[5] = sided.w + sided.z;
    } else {
        gl_ClipDistance[0] = screen.w * side;
        for (int i = 1; i < 6; i++) {
            gl_ClipDistance[i] = 1.0;
        }
    }
    if (!kicked) {
        gl_ClipDistance[0] = -1.0;
    }

    // (flat: the triangle's last corner's colour.) As the GS takes RGBAQ from VU1: FTOI0's whole number, its low 8
    // bits. A colour below 0 is not 0 but wraps: the beam over area 2's passage, whose alpha falls to -61 along its
    // far edge, passes the alpha test there at 195 and is drawn; held at 0 it was cut off.
    vec4 colour = gs_colour((d.flags & MODEL_FLAT) != 0u ? last.colour : p.colour);
    uint first = closing - 2u;
    bool in_front = side > 0.0 && corner_w(d, first) > 0.0 && corner_w(d, first + 1u) > 0.0 &&
                    corner_w(d, first + 2u) > 0.0;
    v_rgba = colour;
    v_stq = p.stq * q;
    v_fog = p.fog;
    v_whole = in_front ? 0u : 1u;
    v_whole_rgba = colour;
    v_whole_stq = p.stq;
    v_whole_fog = p.fog;
}
