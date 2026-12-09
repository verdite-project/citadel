// The compute entry the screen shaders share (screen.glsl): screen_main for each pixel of the pass's target
// (screen.rect), its result stored; the target's right column and bottom row once more past it, as scn_scan.comp's.
void main() {
    uvec2 p = gl_GlobalInvocationID.xy;
    uvec2 size = uvec2(screen.rect.zw);
    if (p.x > size.x || p.y > size.y) {
        return;
    }
    frag_coord = vec4(vec2(min(p, size - 1u)) + 0.5 + screen.rect.xy, 0.0, 1.0);
    out_color = vec4(0.0, 0.0, 0.0, 1.0);
    screen_main();
    imageStore(screen_target, ivec2(p), vec4(out_color.rgb, 1.0));
}
