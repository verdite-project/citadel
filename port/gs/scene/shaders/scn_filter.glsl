// The GS's bilinear (Holyland's read_level): the four texels around a point, weighted by its 4 bits of fraction, the
// sum truncated. The GPU's own filter weighs by more bits and rounds, a level or so brighter here and there. Two ways
// to the same texel, both from a point in the image's texels (its centre at + 0.5), the sampler's edge kept or wrapped:
// - gs_bilinear_fetch4: the four texels fetched and weighed here (any GPU);
// - gs_bilinear_unit: the point moved to its 4 bits of fraction (and 1/1024 of a texel on, inside the GPU's own
//   sub-texel bits whether it truncates or rounds), where the GPU's filter weighs as the GS does, and the sum, a whole
//   multiple of 1/256 of a level, truncated: one sample. Exact only where the GPU's filter keeps that much of the sum
//   (RADV's does, llvmpipe's rounds to the level): the scene renderer checks it at the start (scn_filter_check.comp)
//   and uses it only where it is exact.

// A texel of the image, its edge kept to (clamp) or wrapped as the draw's sampler would
uvec4 gs_image_texel(sampler2D image, ivec2 i, ivec2 size, bool clamp_u, bool clamp_v) {
    i.x = clamp_u ? clamp(i.x, 0, size.x - 1) : ((i.x % size.x) + size.x) % size.x;
    i.y = clamp_v ? clamp(i.y, 0, size.y - 1) : ((i.y % size.y) + size.y) % size.y;
    return uvec4(round(texelFetch(image, i, 0) * 255.0));
}

uvec4 gs_bilinear_fetch4(sampler2D image, vec2 p, bool clamp_u, bool clamp_v) {
    ivec2 size = textureSize(image, 0);
    ivec2 i = ivec2(floor(p));
    vec2 f = floor(fract(p) * 16.0) / 16.0;
    vec4 a = vec4(gs_image_texel(image, i, size, clamp_u, clamp_v));
    vec4 b = vec4(gs_image_texel(image, i + ivec2(1, 0), size, clamp_u, clamp_v));
    vec4 c = vec4(gs_image_texel(image, i + ivec2(0, 1), size, clamp_u, clamp_v));
    vec4 d = vec4(gs_image_texel(image, i + ivec2(1, 1), size, clamp_u, clamp_v));
    return uvec4(floor(mix(mix(a, b, f.x), mix(c, d, f.x), f.y)));
}

uvec4 gs_bilinear_unit(sampler2D image, vec2 p, bool clamp_u, bool clamp_v) {
    ivec2 size = textureSize(image, 0);
    ivec2 i = ivec2(floor(p));
    vec2 f = floor(fract(p) * 16.0) / 16.0;
    // the texel found as fetch4 finds it (wrapped, or kept to just outside the image where clamped, where the sampler
    // takes the edge): the GPU's sampler wraps and clamps a coordinate in its own few bits, wrong for the far-off ones
    // a sliver of a triangle can reach
    i.x = clamp_u ? clamp(i.x, -1, size.x) : ((i.x % size.x) + size.x) % size.x;
    i.y = clamp_v ? clamp(i.y, -1, size.y) : ((i.y % size.y) + size.y) % size.y;
    vec2 at = vec2(i) + f + (0.5 + 1.0 / 1024.0);
    vec4 v = textureLod(image, at / vec2(size), 0.0) * 255.0;
    return uvec4(floor(v + 1.0 / 512.0));
}
