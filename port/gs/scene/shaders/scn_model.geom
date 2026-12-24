#version 450
// Lighting and fog are linear across the projected polygon. When an edge
// crosses the game's frustum it first acquires a new lit corner in 3D.
// Vulkan's noperspective alone would extrapolate through the original
// corner, even when it is behind the camera. Keep texture coordinates
// perspective-correct. The corners come in the order of their places in the
// model (scn_model.vert's corner_in_order), so a face drawn twice is clipped
// and cut into the same fan both times, and has the same depth. The fan's
// diagonal can differ from the original strip's: light and fog across a
// clipped face then differ by a few levels.
layout(triangles) in;
layout(triangle_strip, max_vertices = 21) out;

in gl_PerVertex {
    vec4 gl_Position;
    float gl_ClipDistance[7];
} gl_in[];
out gl_PerVertex { vec4 gl_Position; };

layout(location = 3) in vec4 colour[];
layout(location = 4) in vec3 texcoord[];
layout(location = 5) in float fog[];
layout(location = 7) flat in vec4 fog_range[];
layout(location = 8) flat in uint float_fog[];

layout(location = 0) noperspective out vec4 v_rgba;
layout(location = 1) noperspective out vec3 v_stq;
layout(location = 2) noperspective out float v_fog;
layout(location = 3) smooth out vec4 v_whole_rgba;
layout(location = 4) smooth out vec3 v_whole_stq;
layout(location = 5) smooth out float v_whole_fog;
layout(location = 6) flat out uint v_whole;

void corner(vec3 b) {
    gl_Position = gl_in[0].gl_Position * b.x + gl_in[1].gl_Position * b.y + gl_in[2].gl_Position * b.z;
    v_whole_stq = texcoord[0] * b.x + texcoord[1] * b.y + texcoord[2] * b.z;
    v_rgba = colour[0] * b.x + colour[1] * b.y + colour[2] * b.z;
    v_fog = dot(vec3(fog[0], fog[1], fog[2]), b);
    if (all(lessThan(b, vec3(1.0)))) {
        vec4 f = fog_range[0];
        float value = min(max((f.y - gl_Position.w) * f.z, f.w), f.x);
        // No-fog values can be much larger than the visible ramp.
        v_fog = value >= 524287.96875 ? 255.0 : value <= -524288.0 ? 0.0 :
                float_fog[0] != 0u && value >= 0.0 ? min(mod(value * 512.0, 256.0), 255.0) :
                mod(floor(trunc(value * 4096.0) / 8.0), 256.0);
    }
    v_whole = 2u;
    v_whole_rgba = v_rgba;
    v_whole_fog = v_fog;
    v_stq = v_whole_stq;
    EmitVertex();
}

void main() {
    if (gl_in[0].gl_ClipDistance[6] < 0.0) return; // strip restart or fog cull
    // Clip barycentric coordinates. Each plane adds at most one corner.
    vec3 polygon[9], clipped[9];
    polygon[0] = vec3(1,0,0);
    polygon[1] = vec3(0,1,0);
    polygon[2] = vec3(0,0,1);
    int count = 3;
    for (int i = 0; i < 6; ++i) {
        int plane = (i + 4) % 6; // near and far before the sides
        vec3 dist = vec3(gl_in[0].gl_ClipDistance[plane], gl_in[1].gl_ClipDistance[plane],
                         gl_in[2].gl_ClipDistance[plane]);
        if (all(greaterThanEqual(dist, vec3(0)))) continue;
        if (all(lessThan(dist, vec3(0)))) return;
        int n = 0;
        for (int j = 0; j < count; ++j) {
            vec3 a = polygon[j], b = polygon[j + 1 == count ? 0 : j + 1];
            float da = dot(dist, a), db = dot(dist, b);
            if (da >= 0.0 && n < 9) clipped[n++] = a;
            if (((da < 0.0 && db > 0.0) || (db < 0.0 && da > 0.0)) && n < 9)
                clipped[n++] = (a * db - b * da) / (db - da);
        }
        if (n < 3) return;
        count = n;
        for (int j = 0; j < n; ++j) polygon[j] = clipped[j];
    }
    for (int i = 2; i < count; ++i) {
        corner(polygon[0]);
        corner(polygon[i - 1]);
        corner(polygon[i]);
        EndPrimitive();
    }
}
