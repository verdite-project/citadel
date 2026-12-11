#version 450
// The frame darkened where the game's shadow volumes left a pixel in shadow (scn_shadow.h, Step::Kind::shadow): more
// subtracting than adding in front of it. The edge softened by a tent over the pixels around (a GS pixel or so),
// read inside the box the count was made in. Blended as the game's stretch, (Cs - Cd) * As + Cd: the colour moved
// toward the tint (the game's Cs: black in most areas) by alpha.
layout(set = 0, binding = 6) uniform sampler2D count;

layout(push_constant) uniform ShadowApply {
    ivec4 box;    // x0, y0, x1, y1 inclusive, image pixels: where the count was made
    int reach;    // the tent's step, image pixels
    float darken; // of the colour, what a pixel in shadow loses
    vec4 tint;    // rgb: the colour a pixel in shadow is moved toward
} sa;

layout(location = 0) out vec4 out_colour;

float in_shadow(ivec2 p) {
    return texelFetch(count, clamp(p, sa.box.xy, sa.box.zw), 0).r < -0.5 ? 1.0 : 0.0;
}

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    int r = sa.reach;
    float covered = 4.0 * in_shadow(p) +
                    2.0 * (in_shadow(p + ivec2(r, 0)) + in_shadow(p - ivec2(r, 0)) + in_shadow(p + ivec2(0, r)) +
                           in_shadow(p - ivec2(0, r))) +
                    in_shadow(p + ivec2(r, r)) + in_shadow(p + ivec2(-r, r)) + in_shadow(p + ivec2(r, -r)) +
                    in_shadow(p - ivec2(r, r));
    out_colour = vec4(sa.tint.rgb, sa.darken * covered / 16.0);
}
