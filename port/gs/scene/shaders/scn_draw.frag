#version 450
// The GS's pixel pipeline as far as the shader does it (GS User's Manual 3.4): the texture and its function, fog,
// the alpha test, the source's part of the blend (scn_blend.h), dithering, a 16-bit buffer's precision and FBA.
// The depth test and the destination's part of the blend are the GPU's.
#extension GL_GOOGLE_include_directive : require
#include "scn_constants.glsl"

layout(set = 0, binding = 6) uniform sampler2D tex;

#include "scn_filter.glsl"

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

// compare's, on an alpha in float (DRAW_FLOAT's)
bool compare_float(uint test, float a, float ref) {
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

// A texel's alpha as TEXA makes it (GS User's Manual 3.4.6): a surface sampled as a 24- or 16-bit texture keeps no
// alpha of its own, only (16-bit) the stored bit
uvec4 texa_alpha(uvec4 t) {
    uint ta0 = bits(pc.texa, 0u, 8u), ta1 = bits(pc.texa, 8u, 8u);
    bool aem = bits(pc.texa, 16u, 1u) != 0u;
    if ((pc.flags & DRAW_TEX_ALPHA24) != 0u) {
        t.a = (aem && t.rgb == uvec3(0u)) ? 0u : ta0;
    } else if ((pc.flags & DRAW_TEX_ALPHA16) != 0u) {
        t.a = t.a >= 0x80u ? ta1 : ((aem && t.rgb == uvec3(0u)) ? 0u : ta0);
    }
    return t;
}

// The GS's bilinear of a texture whose alpha TEXA makes: each texel's alpha made before the four are weighed, as the
// GS does (the stored bit weighed and then tested made every edge of a filtered mask a hard step: the game's shadows,
// a 256x256 mask stretched over the picture). gs_bilinear_fetch4's weighing, in the GS's texels: such a surface's
// picture comes back through the GS's memory at its own size (the shadow mask's passes read its 16-bit buffers as
// depth), so above 1x its image holds a block of like pixels for each GS pixel, and weighed by the image's texels the
// mask's edges came out a third of a GS pixel soft at 3x: hard blocks. Each GS texel is its block's top-left pixel, as
// a spill takes it. p: in GS texels (a texel's centre at + 0.5).
uvec4 bilinear_texa(vec2 p, bool clamp_u, bool clamp_v) {
    ivec2 size = textureSize(tex, 0);
    ivec2 scale = ivec2(pc.scale_x, pc.scale_y);
    ivec2 i = ivec2(floor(p)) * scale;
    vec2 f = floor(fract(p) * 16.0) / 16.0;
    vec4 a = vec4(texa_alpha(gs_image_texel(tex, i, size, clamp_u, clamp_v)));
    vec4 b = vec4(texa_alpha(gs_image_texel(tex, i + ivec2(scale.x, 0), size, clamp_u, clamp_v)));
    vec4 c = vec4(texa_alpha(gs_image_texel(tex, i + ivec2(0, scale.y), size, clamp_u, clamp_v)));
    vec4 d = vec4(texa_alpha(gs_image_texel(tex, i + scale, size, clamp_u, clamp_v)));
    return uvec4(floor(mix(mix(a, b, f.x), mix(c, d, f.x), f.y)));
}

uvec4 sample_texture() {
    vec2 uv;
    if ((pc.flags & DRAW_UV) != 0u) {
        uv = v_stq.xy;
    } else {
        uv = v_stq.xy / v_stq.z * pc.tex_size;
    }
    if ((pc.flags & DRAW_GRAZING) != 0u) {
        // anisotropic (scn_vulkan.cpp's grazing reads): the GPU's own filter, along the pixel's footprint, at the level
        // it wants of the texture's levels (made by scn_levels.comp)
        vec2 at = uv * pc.image_inv;
        return uvec4(textureGrad(tex, at, dFdx(at), dFdy(at)) * 255.0 + 0.5);
    }
    if ((pc.flags & DRAW_REPEAT_U) != 0u) {
        uv.x = mod(uv.x, pc.tex_size.x);
    }
    if ((pc.flags & DRAW_REPEAT_V) != 0u) {
        uv.y = mod(uv.y, pc.tex_size.y);
    }
    if ((pc.flags & DRAW_LINEAR) == 0u) {
        return texa_alpha(uvec4(texture(tex, uv * pc.image_inv) * 255.0 + 0.5));
    }
    vec2 p = uv * pc.image_inv * vec2(textureSize(tex, 0)) - 0.5; // (in the image's texels)
    bool clamp_u = (pc.flags & DRAW_CLAMP_U) != 0u, clamp_v = (pc.flags & DRAW_CLAMP_V) != 0u;
    if ((pc.flags & (DRAW_TEX_ALPHA24 | DRAW_TEX_ALPHA16)) != 0u) {
        return bilinear_texa(uv * pc.image_inv * vec2(textureSize(tex, 0)) / vec2(pc.scale_x, pc.scale_y) - 0.5,
                             clamp_u, clamp_v);
    }
    return (pc.flags & DRAW_FILTER_UNIT) != 0u ? gs_bilinear_unit(tex, p, clamp_u, clamp_v)
                                               : gs_bilinear_fetch4(tex, p, clamp_u, clamp_v);
}

// A model batch drawn as the game chose it (DRAW_FLOAT, native renderer step 3c): the texture's function, the fog,
// the alpha test and the source's part of the blend in float, none of the GS's integer steps (its >> 7, its fog's
// rounding, its blend's truncation). 0x80 is 1, as the game's colours and alphas have it. Also the 2D drawn from its
// records (step 5b).
void main_float() {
    vec4 f = clamp(v_rgba, 0.0, 255.0);
    if ((pc.flags & DRAW_TEXTURE) != 0u) {
        vec4 t = vec4(sample_texture());
        bool tcc = (pc.flags & DRAW_TCC) != 0u;
        vec3 rgb;
        float a = f.a;
        switch (bits(pc.tex, 0u, 2u)) {
        case 0u: rgb = t.rgb * f.rgb / 128.0; a = tcc ? t.a * f.a / 128.0 : f.a; break;
        case 1u: rgb = t.rgb; a = tcc ? t.a : f.a; break;
        case 2u: rgb = t.rgb * f.rgb / 128.0 + f.a; a = tcc ? t.a + f.a : f.a; break;
        default: rgb = t.rgb * f.rgb / 128.0 + f.a; a = tcc ? t.a : f.a; break;
        }
        f = min(vec4(rgb, a), vec4(255.0));
    }
    if ((pc.flags & DRAW_FOG) != 0u) {
        vec3 fogcol = vec3(bits(pc.fogcol, 0u, 8u), bits(pc.fogcol, 8u, 8u), bits(pc.fogcol, 16u, 8u));
        f.rgb = mix(fogcol, f.rgb, clamp(v_fog, 0.0, 255.0) / 255.0);
    }
    if ((pc.flags & (DRAW_ALPHA_PASS | DRAW_ALPHA_FAIL)) != 0u) {
        // (the test's method on the alpha in float: a model batch's is GREATER, the 2D's any of them)
        bool passes = compare_float(bits(pc.tex, 2u, 3u), f.a, float(bits(pc.tex, 8u, 8u)));
        if (passes == ((pc.flags & DRAW_ALPHA_FAIL) != 0u)) {
            discard;
        }
    }
    uint csel = bits(pc.tex, 18u, 2u);
    float c = (csel == 2u ? float(bits(pc.tex, 24u, 8u)) : f.a) / 128.0;
    vec3 s = f.rgb;
    switch (bits(pc.tex, 16u, 2u)) {
    case 0u: s = vec3(0.0); break;
    case 1u: break;
    case 2u: s = s * c; break;
    default: s = s * (1.0 - c); break;
    }
    float a = (pc.flags & DRAW_FBA) != 0u && f.a < 128.0 ? f.a + 128.0 : f.a; // (FBA: the top bit set)
    out_colour = vec4(s / 255.0, a / 255.0);
    out_factor = vec4(0.0, 0.0, 0.0, min(c, 1.0));
}

void main() {
    v_rgba = v_whole != 0u ? v_whole_rgba : v_gs_rgba;
    v_stq = v_whole != 0u ? v_whole_stq : v_gs_stq;
    v_fog = v_whole != 0u ? v_whole_fog : v_gs_fog;
    if ((pc.flags & DRAW_FLOAT) != 0u) {
        main_float();
        return;
    }
    uvec4 f = uvec4(clamp(floor(v_rgba), 0.0, 255.0));
    if ((pc.flags & DRAW_TEXTURE) != 0u) {
        uvec4 t = sample_texture();
        bool tcc = (pc.flags & DRAW_TCC) != 0u;
        uvec3 rgb;
        uint a = f.a;
        switch (bits(pc.tex, 0u, 2u)) {
        case 0u: rgb = min((t.rgb * f.rgb) >> 7, uvec3(255u)); a = tcc ? min((t.a * f.a) >> 7, 255u) : f.a; break;
        case 1u: rgb = t.rgb; a = tcc ? t.a : f.a; break;
        case 2u: rgb = min(((t.rgb * f.rgb) >> 7) + f.a, uvec3(255u)); a = tcc ? min(t.a + f.a, 255u) : f.a; break;
        default: rgb = min(((t.rgb * f.rgb) >> 7) + f.a, uvec3(255u)); a = tcc ? t.a : f.a; break;
        }
        f = uvec4(rgb, a);
    }
    if ((pc.flags & DRAW_FOG) != 0u) {
        // (as paraLLEl-GS and Holyland have it: F rounded, the fog colour plus (C - FOGCOL) * F / 256 rounded, so that
        // F 255 leaves a colour as it is; truncated, every fogged pixel came out a step darker)
        int fog = int(roundEven(clamp(v_fog, 0.0, 255.0)));
        ivec3 fogcol = ivec3(bits(pc.fogcol, 0u, 8u), bits(pc.fogcol, 8u, 8u), bits(pc.fogcol, 16u, 8u));
        f.rgb = uvec3(fogcol + (((ivec3(f.rgb) - fogcol) * fog + 128) >> 8));
    }
    if ((pc.flags & (DRAW_ALPHA_PASS | DRAW_ALPHA_FAIL)) != 0u) {
        bool passes = compare(bits(pc.tex, 2u, 3u), f.a, bits(pc.tex, 8u, 8u));
        if (passes == ((pc.flags & DRAW_ALPHA_FAIL) != 0u)) {
            discard;
        }
    }
    // the blend's C (As or FIX, 0x80 is 1) and the source's part
    uint csel = bits(pc.tex, 18u, 2u);
    float c = float(csel == 2u ? bits(pc.tex, 24u, 8u) : f.a) / 128.0;
    vec3 s = vec3(f.rgb);
    switch (bits(pc.tex, 16u, 2u)) {
    case 0u: s = vec3(0.0); break;
    case 1u: break;
    case 2u: s = s * c; break;
    default: s = s * (1.0 - c); break;
    }
    if ((pc.flags & DRAW_DITHER) != 0u) {
        uvec2 p = uvec2(gl_FragCoord.xy / vec2(pc.scale_x, pc.scale_y)) & 3u;
        uint at = p.y * 16u + p.x * 4u;
        uint raw = at < 32u ? bits(pc.dimx.x, at, 3u) : bits(pc.dimx.y, at - 32u, 3u);
        s += float(int(raw) - (raw >= 4u ? 8 : 0));
    }
    uint a = f.a;
    if ((pc.flags & DRAW_FBA) != 0u) {
        a |= 0x80u;
    }
    if ((pc.flags & DRAW_16BIT) != 0u) {
        s = vec3(uvec3(clamp(s, 0.0, 255.0)) & 0xF8u);
        a = a >= 0x80u ? 0x80u : 0u;
    }
    // (the GS's blend truncates its sum, (A - B) * C >> 7 + D, where the blend unit rounds to the nearest level. Where
    // the destination's factor is 0 or 1 (C 0 or 1 included) its part is whole levels: the source's made whole here,
    // down or up, the sum then exact whatever the unit's precision. Otherwise just under half a level off the sum
    // makes the one the other, on a unit that keeps 0.484 of a level apart from the half; NVIDIA's (RTX 5080) does
    // not: its sums of whole levels moved so came out a level under, and the game's 16-bit shadow count, a level of
    // 8, lost each volume that adds. Up where the unit subtracts the source.)
    const float half_level = 0.5 - 1.0 / 64.0;
    uint dest = bits(pc.tex, 20u, 2u);
    float kd = dest == 0u ? 0.0 : dest == 1u ? 1.0 : dest == 2u ? min(c, 1.0) : 1.0 - min(c, 1.0);
    bool whole = kd == 0.0 || kd == 1.0;
    if ((pc.flags & DRAW_BLEND_DOWN) != 0u) {
        s = whole ? floor(s) : s - half_level;
    } else if ((pc.flags & DRAW_BLEND_UP) != 0u) {
        s = whole ? ceil(s) : s + half_level;
    }
    out_colour = vec4(s / 255.0, float(a) / 255.0);
    out_factor = vec4(0.0, 0.0, 0.0, min(c, 1.0));
}
