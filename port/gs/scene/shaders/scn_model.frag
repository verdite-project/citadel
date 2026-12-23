#version 450
// A native draw selects a sampled image from the picture's table. The
// index is a push constant shared by every fragment in the draw.
#extension GL_GOOGLE_include_directive : require
#include "scn_constants.glsl"
layout(set = 1, binding = 0) uniform sampler2D images[128];
vec4 material_sample(vec2 uv) { return texture(images[pc.image_index], uv); }
#include "scn_surface.glsl"

void main() {
    surface_attributes();
    model_material();
}
