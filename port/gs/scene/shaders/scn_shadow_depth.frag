#version 450
// The frame's depth as the shadow volumes are counted against it (scn_shadow.h, Step::Kind::shadow): a little nearer
// than it is, so that a volume's face about where the body's skin is counts as behind it. The GS's bias_z levels, and
// nearer than bias_ref (0: nowhere) the same distance in the world, Z being 1 / w. Here, once, and not at the volumes'
// faces: subtracted from Z at their corners the bias came out below 0 near the eye, and bent a face that runs from
// there to a body by many times itself; written pixel by pixel it cost the count its early depth test.
// The same sum as shadow_nearer_z (scn_shadow.cpp).
layout(set = 0, binding = 6) uniform sampler2D depth;

layout(push_constant) uniform ShadowCount {
    vec2 target_size;
    float scale_x, scale_y;
    float depth_scale; // 1 / the depth format's largest Z
    float bias_z, bias_ref;
} sc;

void main() {
    float z = texelFetch(depth, ivec2(gl_FragCoord.xy), 0).r / sc.depth_scale;
    float nearer = 0.5 * (z + sqrt(z * z + 4.0 * z * sc.bias_z));
    if (sc.bias_ref > 0.0) {
        float rest = 1.0 - z * (sc.bias_z / (sc.bias_ref * sc.bias_ref));
        if (rest <= 0.0) {
            nearer = 1.0 / sc.depth_scale;
        } else if (z / rest > sc.bias_ref) {
            nearer = z / rest;
        }
    }
    gl_FragDepth = min(nearer * sc.depth_scale, 1.0);
}
