#version 450
// A surface's blocks read from the GPU's copy of the GS's memory (scn_scene.h's Step::Kind::fill): each image pixel
// takes its GS pixel's value where that pixel's block is in the step's list (a bit a block, binding 3), and is left
// alone elsewhere. A colour surface gets the colour; a depth surface the depth (gl_FragDepth).
#extension GL_GOOGLE_include_directive : require
#include "../../native/shaders/common.glsl"

layout(std430, binding = 3) readonly buffer Mask { uint mask[]; };

layout(push_constant) uniform Fill {
    uint base, width_64, psm, scale_x;
    float depth_scale;
    uint depth;
    uint scale_y, denom_x, denom_y;
} fl;

layout(location = 0) out vec4 out_colour;

void main() {
    uvec2 p = uvec2(gl_FragCoord.xy) * uvec2(fl.denom_x, fl.denom_y) / uvec2(fl.scale_x, fl.scale_y);
    uint a = swizzle(layout_of(fl.psm), fl.base, fl.width_64, p.x, p.y);
    uint block = a / tables[layout_of(fl.psm) * 4u + 2u];
    if ((mask[block >> 5] & (1u << (block & 31u))) == 0u) {
        discard;
    }
    uint raw = read_pixel(fl.psm, fl.base, fl.width_64, p.x, p.y);
    if (fl.depth != 0u) {
        gl_FragDepth = float(raw) * fl.depth_scale;
        out_colour = vec4(0.0);
        return;
    }
    uvec4 c;
    switch (bits_of(fl.psm)) {
    case 16u: c = unpack16(raw, 0u, 0x80u, false); break;
    default: c = unpack32(raw); break;
    }
    out_colour = vec4(c) / 255.0;
}
