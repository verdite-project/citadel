#version 450
// VU1's mesh batches drawn from their vertices (--native-draw; port/include/port/gs_backend.h's PortGsMesh): what the
// mesh programs (port/platform/vu1_mesh.c) do to a vertex before they kick it, done here. The position by the
// batch's matrices (scn_scene.h's MeshMatrices, the vertex's in its fog's bits) to the GS's screen, divided by w;
// S T Q times 1 / w; Z as the GS takes it from XYZF2 (whole units); the fog as the program works it out, by the clip
// space's w (MSCAL 0x096) or the screen's (0x372). Where 0x096 leaves a triangle to its clipper, the GPU clips it
// against the same planes. The VU's are |x|, |y|, |z| at most |w|: what lies behind the eye inside them is kept, and
// the GS draws it mirrored through the eye (the game's lit passes rely on it). That part is the triangle with its
// clip coordinates negated (the same points on the screen) cut by the GPU's planes, so a clipped draw has a second
// instance, the mirror, that draws it so; its other triangles it leaves out. Then as scn_draw.vert: to the surface's
// image, every attribute interpolated in screen space.
#extension GL_GOOGLE_include_directive : require
#include "scn_constants.glsl"

struct MeshMatrices {
    mat4 screen;
    mat4 clip;
    vec4 fog; // x the most, y where it starts, z its scale, w the least
    vec2 offset;
    uint clip_test;
    uint flags; // bit 0: turned by instant mouse look (scn_scene.h's mesh_turned)
};
layout(std430, set = 0, binding = 0) readonly buffer Matrices { MeshMatrices matrices[]; };

layout(location = 0) in vec3 in_pos;
layout(location = 1) in uvec4 in_rgba;
layout(location = 2) in vec4 in_stqm;

layout(location = 0) noperspective out vec4 v_rgba;
layout(location = 1) noperspective out vec3 v_stq;
layout(location = 2) noperspective out float v_fog;
// A triangle the GPU clips: its attributes interpolated in its own space (S T Q before the divide), not on the
// screen as the GS does. A corner behind the eye has no place on the screen to interpolate from, and the part in
// front came out dark, tinted or black (between_check: area 70's lit passes, area 63); so interpolated, the part
// drawn is right, and S/Q T/Q are the GS's anyway (S/w Q/w on the screen, their ratio)
layout(location = 3) smooth out vec4 v_whole_rgba;
layout(location = 4) smooth out vec3 v_whole_stq;
layout(location = 5) smooth out float v_whole_fog;
layout(location = 6) flat out uint v_whole;

out gl_PerVertex {
    vec4 gl_Position;
    float gl_ClipDistance[6];
};

void main() {
    uint index_bits = floatBitsToUint(in_stqm.w);
    MeshMatrices m = matrices[index_bits & 0x7FFFFFFFu];
    // (scn_scene.h's mesh_clipped_bit: VU1 left this triangle to its clipper, or it lies wholly off the picture; the
    // GPU clips it. The rest are inside the clip volume as the VU tests it, by |w|: a triangle wholly behind the camera
    // passes and the GS draws it mirrored, so they are placed as the GS reads XYZF2 and not clipped.)
    // A batch turned by instant mouse look (mesh_turned) is clipped whole by the GPU: VU1 tested its triangles in the
    // view before the turn, and a vertex the turn took behind the eye, placed as the GS reads it, would throw the
    // triangle across the screen. Without VU1's clip matrix (0x372) only the eye's plane, by the screen's w.
    bool turned = (m.flags & 1u) != 0u;
    bool gpu_clips = turned || (index_bits & 0x80000000u) != 0u;
    float side = gl_InstanceIndex == 0 ? 1.0 : -1.0; // (the mirror's: the clip coordinates negated)
    vec4 object = vec4(in_pos, 1.0);
    vec4 screen = m.screen * object;
    vec4 clip = m.clip * object;
    float q = 1.0 / screen.w;

    float z = floor(screen.z * q);
    if (gpu_clips) {
        vec2 window = screen.xy * q - m.offset;
        vec2 at = (window * vec2(pc.scale_x, pc.scale_y) + 0.5) / (pc.target_size * vec2(pc.scale_x, pc.scale_y));
        // (times w: the GPU's clipping and its divide give back the same place)
        gl_Position = vec4(at * 2.0 - 1.0, z * pc.depth_scale, 1.0) * (screen.w * side);
    } else {
        // Not clipped by the VU (0x372 clips nothing; 0x096 passed it by |w|): a vertex behind the camera (w <= 0) is
        // placed all the same, and the GS draws the triangle where XYZF2 puts it: X and Y in 1/16 pixel (FTOI4,
        // saturating), their low 16 bits. So here: by that place, with w 1, nothing clipped.
        vec2 sixteenths = clamp(screen.xy * q * 16.0, -2147483648.0, 2147483520.0);
        vec2 gs_xy = vec2(uvec2(ivec2(sixteenths)) & 0xFFFFu) / 16.0;
        vec2 at = ((gs_xy - m.offset) * vec2(pc.scale_x, pc.scale_y) + 0.5) / (pc.target_size * vec2(pc.scale_x, pc.scale_y));
        gl_Position = vec4(at * 2.0 - 1.0, z * pc.depth_scale, 1.0);
    }

    vec4 sided = clip * side;
    if (!gpu_clips && side < 0.0) {
        for (int i = 0; i < 6; i++) {
            gl_ClipDistance[i] = -1.0; // (the mirror draws only what the GPU clips)
        }
    } else if (gpu_clips && m.clip_test == 0u) {
        gl_ClipDistance[0] = screen.w * side;
        for (int i = 1; i < 6; i++) {
            gl_ClipDistance[i] = 1.0;
        }
    } else if (gpu_clips) {
        gl_ClipDistance[0] = sided.w - sided.x;
        gl_ClipDistance[1] = sided.w + sided.x;
        gl_ClipDistance[2] = sided.w - sided.y;
        gl_ClipDistance[3] = sided.w + sided.y;
        gl_ClipDistance[4] = sided.w - sided.z;
        gl_ClipDistance[5] = sided.w + sided.z;
    } else {
        for (int i = 0; i < 6; i++) {
            gl_ClipDistance[i] = 1.0;
        }
    }

    // (the constants as the VU's, no NaN or Inf: scn_build.cpp's vu_float. A product past the largest float is the
    // host's Inf where the VU's clamps; max and min then give the same, and FTOI12 saturates as the VU's does.)
    float fog_w = m.clip_test != 0u ? clip.w : screen.w;
    float fog = min(max((m.fog.y - fog_w) * m.fog.z, m.fog.w), m.fog.x);
    float fixed_f = fog * 4096.0;
    uint fixed_fog = fixed_f >= 2147483648.0 ? 0xFFFFu : fixed_f <= -2147483648.0 ? 0u
                                                                                  : uint(int(fixed_f)) & 0xFFFFu;
    v_fog = float((fixed_fog >> 3) & 0xFFu); // (VU1's FTOI12, its low 16 bits; the GS's F their bits 3 to 10)

    v_rgba = vec4(in_rgba);
    v_stq = in_stqm.xyz * q;
    v_whole = gpu_clips ? 1u : 0u;
    v_whole_rgba = v_rgba;
    v_whole_stq = in_stqm.xyz;
    v_whole_fog = v_fog;
}
