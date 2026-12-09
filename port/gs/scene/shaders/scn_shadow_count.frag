#version 450
// A volume's pixel counted (scn_shadow_count.vert): its sign added to the count (blended one plus one)
layout(location = 0) flat in float v_sign;
layout(location = 0) out vec4 out_count;

void main() {
    out_count = vec4(v_sign, 0.0, 0.0, 0.0);
}
