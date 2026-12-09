// SMAA's three passes over the picture as compute (scn_vulkan.cpp's record_smaa, PORT_AA_SMAA): scn_smaa_edges.comp,
// scn_smaa_weights.comp and scn_smaa_blend.comp. The method is the reference implementation's
// (third_party/smaa/SMAA.hlsl, compiled here as GLSL) at its HIGH preset, as Holyland's pcr_smaa.h; SMAA's vertex
// functions are called per pixel, from the pixel's place. Its edge pass discards a pixel with no edge, which compute
// cannot: here that pixel's edges are written as none instead (the image cleared first besides, past the picture).
layout(local_size_x = 8, local_size_y = 8) in;

layout(push_constant) uniform SmaaPush {
    vec4 metrics; // 1 / the images' width, 1 / their height, their width, their height (SMAA_RT_METRICS)
    uvec2 size;   // the picture's, at their top left
} pc;

#define SMAA_RT_METRICS pc.metrics
#define SMAA_GLSL_4
#define SMAA_PRESET_HIGH
#define discard return float2(0.0, 0.0)
#include "SMAA.hlsl"
#undef discard

// The pixel's middle, as SMAA's texcoord (0 to 1, down from the top)
vec2 smaa_texcoord(uvec2 p) {
    return (vec2(p) + 0.5) * SMAA_RT_METRICS.xy;
}
