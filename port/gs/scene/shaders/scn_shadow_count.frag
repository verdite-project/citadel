#version 450
// A volume's face counted where it is behind the frame's depth (scn_shadow_depth.frag's; the depth test: less): its
// sign added (blended one plus one)
layout(location = 0) flat in float v_sign;
layout(location = 0) out vec4 out_count;

void main() {
    // (front: counter-clockwise by Vulkan's rule, which with y down is a face the game counts by subtracting)
    out_count = vec4(v_sign != 0.0 ? v_sign : gl_FrontFacing ? -1.0 : 1.0, 0.0, 0.0, 0.0);
}
