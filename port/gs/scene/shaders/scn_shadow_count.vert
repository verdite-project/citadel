#version 450
// The game's shadow volumes counted the PC's way (scn_shadow.h, Step::Kind::shadow): in the frame's GS pixels, placed
// as scn_draw.vert places a draw (the GS's pixel at the image pixel's centre), homogeneous: the GPU clips them at the
// picture's edges and at the eye
layout(location = 0) in vec3 in_pos;  // x, y, z times w
layout(location = 2) in vec4 in_stqf; // (s: +1 a face adding, -1 subtracting, 0 by its facing; q: w)

layout(location = 0) flat out float v_sign;

layout(push_constant) uniform ShadowCount {
    vec2 target_size; // the frame's GS pixels
    float scale_x, scale_y;
    float depth_scale; // 1 / the depth format's largest Z
    float bias_z, bias_ref; // (scn_shadow_depth.frag)
} sc;

void main() {
    vec2 scale = vec2(sc.scale_x, sc.scale_y);
    float w = in_stqf.z;
    vec2 at = (in_pos.xy * scale + 0.5 * w) / (sc.target_size * scale);
    gl_Position = vec4(at * 2.0 - w, in_pos.z * sc.depth_scale, w);
    v_sign = in_stqf.x;
}
