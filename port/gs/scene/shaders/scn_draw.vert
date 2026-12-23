#version 450
// The scene renderer's primitives (port/gs/scene/scn_scene.h's Vertex): GS window coordinates to the surface's
// image at the renderer's scale, with the GS's pixel at the image pixel's centre; Z as the depth format's fraction
// (clamped per pixel by the depth clamp, as the GS clamps); every attribute interpolated in screen space, as the GS
// interpolates them (S/Q and T/Q divided per pixel by the fragment shader).
#extension GL_GOOGLE_include_directive : require
#include "scn_constants.glsl"

layout(location = 0) in vec3 in_pos;
layout(location = 1) in uvec4 in_rgba;
layout(location = 2) in vec4 in_stqf;

layout(location = 0) noperspective out vec4 v_rgba;
layout(location = 1) noperspective out vec3 v_stq;
layout(location = 2) noperspective out float v_fog;
layout(location = 3) smooth out vec4 v_whole_rgba; // (scn_mesh.vert's; none here)
layout(location = 4) smooth out vec3 v_whole_stq;
layout(location = 5) smooth out float v_whole_fog;
layout(location = 6) flat out uint v_whole;

void main() {
    vec2 scale = vec2(pc.scale_x, pc.scale_y);
    float center = (pc.flags & (DRAW_SCREEN_LAYER | DRAW_SCREEN_CLEAR)) != 0u ? 0.0 : 0.5;
    vec2 at = (in_pos.xy * scale + center) / (pc.target_size * scale);
    gl_Position = vec4(at * 2.0 - 1.0, in_pos.z * pc.depth_scale, 1.0);
    v_rgba = vec4(in_rgba);
    v_stq = in_stqf.xyz;
    v_fog = in_stqf.w;
    v_whole_rgba = vec4(0.0);
    v_whole_stq = vec3(0.0);
    v_whole_fog = 0.0;
    v_whole = 0u;
}
