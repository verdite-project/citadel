// The draws' push constants: scn_scene.h's DrawConstants (change both together)
layout(push_constant) uniform DrawConstants {
    vec2 target_size; // the surface's GS pixels
    vec2 tex_size;    // the texture's texels (S/Q and T/Q are in units of it)
    vec2 image_inv;   // 1 / the image's texels
    float scale_x;    // the renderer's scale across
    uint flags;
    uint tex;         // TFX 0-1, ATST 2-4, AREF 8-15, the blend's source scale 16-17, C 18-19,
                      // its destination factor 20-21, FIX 24-31
    uint fogcol;
    uvec2 dimx;
    float depth_scale;
    uint texa;        // TA0 0-7, TA1 8-15, AEM 16
    float scale_y;    // and down
    uint image_index;
} pc;

const uint DRAW_TEXTURE = 1u << 0, DRAW_UV = 1u << 1, DRAW_FOG = 1u << 2, DRAW_TCC = 1u << 3, DRAW_FBA = 1u << 4,
           DRAW_16BIT = 1u << 5, DRAW_DITHER = 1u << 6, DRAW_ALPHA_PASS = 1u << 7, DRAW_ALPHA_FAIL = 1u << 8,
           DRAW_REPEAT_U = 1u << 9, DRAW_REPEAT_V = 1u << 10, DRAW_TEX_ALPHA24 = 1u << 11,
           DRAW_TEX_ALPHA16 = 1u << 12, DRAW_LINEAR = 1u << 13, DRAW_CLAMP_U = 1u << 14, DRAW_CLAMP_V = 1u << 15,
           DRAW_BLEND_DOWN = 1u << 16, DRAW_BLEND_UP = 1u << 17, DRAW_FILTER_UNIT = 1u << 18,
           DRAW_GRAZING = 1u << 19, DRAW_MODEL_MATERIAL = 1u << 20, DRAW_SCREEN_LAYER = 1u << 21, DRAW_SCREEN_CLEAR = 1u << 22, DRAW_PABE = 1u << 23;
