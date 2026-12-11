#version 450
// The game's shadow volumes counted the PC's way (scn_shadow.h, Step::Kind::shadow): in the frame's GS pixels, placed
// as scn_draw.vert places a draw (the GS's pixel at the image pixel's centre), Z moved back by the bias so that a
// volume counts only where it is clearly in front of the frame's depth (the depth test greater or equal)
layout(location = 0) in vec3 in_pos;
layout(location = 2) in vec4 in_stqf; // (s: +1 a volume adding, -1 subtracting)

layout(location = 0) flat out float v_sign;

layout(push_constant) uniform ShadowCount {
    vec2 target_size; // the frame's GS pixels
    float scale_x, scale_y;
    float depth_scale; // 1 / the depth format's largest Z
    float bias_z;      // the GS's Z ...
    float bias_ref;    // ... times (Z / bias_ref) squared above bias_ref (0: flat)
} sc;

void main() {
    vec2 scale = vec2(sc.scale_x, sc.scale_y);
    vec2 at = (in_pos.xy * scale + 0.5) / (sc.target_size * scale);
    float near = sc.bias_ref > 0.0 ? max(in_pos.z / sc.bias_ref, 1.0) : 1.0;
    gl_Position = vec4(at * 2.0 - 1.0, (in_pos.z - sc.bias_z * near * near) * sc.depth_scale, 1.0);
    v_sign = in_stqf.x;
}
