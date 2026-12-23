layout(location = 0) noperspective in vec4 v_gs_rgba;
layout(location = 1) noperspective in vec3 v_gs_stq;
layout(location = 2) noperspective in float v_gs_fog;
// (a mesh triangle the GPU clips, scn_mesh.vert: the same interpolated in the triangle's space, right on the part in
// front of the eye where a corner lies behind it)
layout(location = 3) smooth in vec4 v_whole_rgba;
layout(location = 4) smooth in vec3 v_whole_stq;
layout(location = 5) smooth in float v_whole_fog;
layout(location = 6) flat in uint v_whole;

vec4 v_rgba; // (the one of the two the triangle has: main)
vec3 v_stq;
float v_fog;

layout(location = 0, index = 0) out vec4 out_colour;
layout(location = 0, index = 1) out vec4 out_factor;

uint bits(uint v, uint lo, uint n) {
    return (v >> lo) & ((1u << n) - 1u);
}

bool compare(uint test, uint a, uint ref) {
    switch (test) {
    case 0u: return false;
    case 1u: return true;
    case 2u: return a < ref;
    case 3u: return a <= ref;
    case 4u: return a == ref;
    case 5u: return a >= ref;
    case 6u: return a > ref;
    default: return a != ref;
    }
}

// Draw records keep the game's 0..255 lighting and 128-as-one material parameters.
// Stay in float through modulation, fog and blend. Alpha test precedes blending.
void model_material() {
    vec4 f = clamp(v_rgba, 0.0, 255.0);
    if ((pc.flags & DRAW_TEXTURE) != 0u) {
        vec2 at = (pc.flags & DRAW_UV) != 0u ? v_stq.xy : (v_stq.xy / v_stq.z) * pc.tex_size;
        vec2 uv = at * pc.image_inv;
        vec4 texel = material_sample(uv) * 255.0;
        bool tcc = (pc.flags & DRAW_TCC) != 0u;
        uint op = bits(pc.tex, 0u, 2u);
        if (op == 1u) {
            f = vec4(texel.rgb, tcc ? texel.a : f.a);
        } else {
            vec3 lit = texel.rgb * f.rgb / 128.0;
            f.rgb = min(lit + (op >= 2u ? f.a : 0.0), vec3(255.0));
            if (tcc) {
                float a = op == 0u ? texel.a * f.a / 128.0 : op == 2u ? texel.a + f.a : texel.a;
                f.a = min(a, 255.0);
            }
        }
    }
    if ((pc.flags & DRAW_FOG) != 0u) {
        vec3 fog = vec3(unpackUnorm4x8(pc.fogcol).rgb * 255.0);
        f.rgb = mix(fog, f.rgb, clamp(v_fog / 255.0, 0.0, 1.0));
    }
    if ((pc.flags & (DRAW_ALPHA_PASS | DRAW_ALPHA_FAIL)) != 0u) {
        bool passes = compare(bits(pc.tex, 2u, 3u), uint(f.a), bits(pc.tex, 8u, 8u));
        if (passes == ((pc.flags & DRAW_ALPHA_FAIL) != 0u)) {
            discard;
        }
    }
    float c = (bits(pc.tex, 18u, 2u) == 2u ? float(bits(pc.tex, 24u, 8u)) : f.a) / 128.0;
    float scale[4] = float[](0.0, 1.0, c, 1.0 - c);
    float alpha = (pc.flags & DRAW_FBA) != 0u ? float(uint(f.a) | 128u) : f.a;
    float ks = scale[bits(pc.tex, 16u, 2u)], kd = min(c, 1.0);
    if ((pc.flags & DRAW_PABE) != 0u) {
        kd = clamp(scale[bits(pc.tex, 20u, 2u)], 0.0, 1.0);
        if (f.a < 128.0) {
            ks = 1.0;
            kd = 0.0;
        }
    }
    out_colour = vec4(f.rgb * ks, alpha) / 255.0;
    out_factor = vec4(0.0, 0.0, 0.0, kd);
}

void surface_attributes() {
    v_rgba = v_whole == 1u ? v_whole_rgba : v_gs_rgba;
    v_stq = v_whole != 0u ? v_whole_stq : v_gs_stq;
    v_fog = v_whole == 1u ? v_whole_fog : v_gs_fog;
}
