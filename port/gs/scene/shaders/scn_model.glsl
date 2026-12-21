// VU1's mesh programs as plain float maths, for the GPU: port/platform/model_maths.c line for line (its reference,
// checked against VU1's output vertex by vertex: STA_SCENE_RECORD_CHECK; port/include/port/model_maths.h). A model
// vertex (port/include/port/model_vertices.h's PortModelVertex) placed, coloured and fogged as a batch's pass draws
// it, from its record's set-up (PortModelSetup, made on the CPU once a record). STA_SCENE_MODEL_CHECK=1 runs this on
// the GPU at the start against the C (scn_model_check.comp).
//
// The buffers (set 0): binding 0 the records' set-ups, binding 1 the converted vertices, binding 2 the morph targets.
// The includer declares its own from binding 3.

// port/include/port/model_maths.h's PortModelSetup, as std430 lays it out (1840 bytes)
struct ModelSetup {
    mat4 screen[4];        // camera 0 times each bone: to the GS's screen, before the divide
    mat4 clip[4];          // camera 1 times each bone: the clip test's space
    mat4 inverse_bone[4];  // each bone turned back
    mat4 view;
    mat4 camera;
    mat4 wave_back;
    vec4 light_rows[16];   // bone * 4 + row
    vec4 light_bias;
    vec4 light_colour[4];
    vec4 ambient;
    vec4 default_light;
    vec4 extra_colour;
    vec4 point_position[12];
    vec4 point_colour[12];
    vec4 fog;              // x the most, y where it starts, z its scale, w the least
    vec4 morph_weights[2];
    vec4 ripple;           // phase, (pi), frequency / 512, amount * 512
    vec4 position_wave;
    uvec4 counts;          // bone_count, point_light_count, clip_test, vertex_format
    uvec4 morph;           // morph_count, morph_qwords, effects, unused
};

// PortModelVertex (64 bytes)
struct ModelVertex {
    vec3 position;
    uint bone;
    vec3 normal;
    uint flags; // MODEL_VERTEX_NO_KICK
    vec3 st;
    float unused;
    vec4 colour;
};

layout(std430, set = 0, binding = 0) readonly buffer ModelSetups { ModelSetup model_setups[]; };
layout(std430, set = 0, binding = 1) readonly buffer ModelVertices { ModelVertex model_vertices[]; };
layout(std430, set = 0, binding = 2) readonly buffer ModelTargets { vec4 model_targets[]; };

const uint MODEL_VERTEX_NO_KICK = 1u;
const uint MODEL_EFFECT_RIPPLE = 1u, MODEL_EFFECT_SCREEN_ST = 2u, MODEL_EFFECT_SCREEN_ST_WAVED = 4u,
           MODEL_EFFECT_POSITION_WAVE = 8u;
const uint MODEL_INSIDE = 0u, MODEL_LIT = 1u, MODEL_LIGHT_MAPPED = 2u; // PortModelPass
const uint MODEL_PLACED_NO_KICK = 1u, MODEL_PLACED_FOGGED_OUT = 2u;

// PortModelPlaced
struct ModelPlaced {
    vec4 screen;
    vec4 clip;
    vec3 stq;
    float fog;     // the GS's F, 0-255
    vec4 colour;   // 0-255
    uint flags;    // MODEL_PLACED_*
};

// A batch's morph targets: the first of them in model_targets, how many (port_model_vertices' morph_targets)
struct ModelTargetsAt {
    uint first;
    uint count;
};


// 0x5ED: S T from a point before the divide, off the screen's middle
vec3 model_screen_st(vec3 st, vec4 p) {
    return vec3((p.x - 1728.0 * p.w) * 0.8, (p.y - 1824.0 * p.w) * (8.0 / 7.0), st.z * p.w);
}

// VU1's FTOI of f with fraction_bits below the point (truncated, saturating), its low 16 bits (model_maths.c's
// fixed_low_bits)
uint model_fixed_low_bits(float f, int fraction_bits) {
    float fixed_f = ldexp(f, fraction_bits);
    int whole = fixed_f >= 2147483520.0 ? 2147483647 : fixed_f <= -2147483648.0 ? (-2147483647 - 1) : int(fixed_f);
    return uint(whole) & 0xFFFFu;
}

// Some materials produce signed alpha (the ferryman's face covering in area 22).
// The packed vertex carries the low byte of the truncated result: -7 becomes 249.
// Preserve fractional positive alpha for native filtering and blending.
float model_draw_alpha(float alpha) {
    return alpha < 0.0 ? float(model_fixed_low_bits(alpha, 0) & 255u) : alpha;
}

// The fog in 1/4096ths, its low 16 bits (model_maths.c's fog_fixed)
uint model_fog_fixed(float fog) {
    return model_fixed_low_bits(fog, 12);
}

// sin^2 of the wave at a, times its amount, in VU1's steps of 1/32768 (model_maths.c's wave_at)
float model_wave_at(vec4 wave, float a) {
    uint low = model_fixed_low_bits(a * wave.z + wave.x, 15);
    uint magnitude = (low & 0x8000u) != 0u ? (0x10000u - low) & 0xFFFFu : low;
    float angle = float(bitfieldExtract(int((magnitude - 0x4000u) & 0xFFFFu), 0, 16)) * (1.0 / 32768.0);
    float sine = sin(angle * 3.14159265);
    return sine * sine * wave.w;
}

ModelPlaced model_place(uint s, vec4 material[3], uint pass, ModelVertex vertex, uint index, ModelTargetsAt targets) {
    vec4 position = vec4(vertex.position, 1.0);
    vec4 normal = vec4(vertex.normal, 0.0);
    vec4 st = vec4(vertex.st, 0.0);
    vec4 colour = vertex.colour;
    uint vertex_bone = vertex.bone & 3u;
    uint effects = model_setups[s].morph.z;

    if (pass != MODEL_INSIDE) {
        // 0x26C / 0x2C0 / 0x325: the morphs
        uint morph_count = model_setups[s].morph.x, morph_qwords = model_setups[s].morph.y;
        uint weights = (morph_count & 4u) != 0u ? 8u : 4u;
        for (uint j = 0u; j < morph_qwords && j < 4u; j++) {
            vec3 q = j == 0u ? position.xyz : j == 1u ? normal.xyz : j == 2u ? st.xyz : colour.xyz;
            uint first = (index * morph_qwords + j) * morph_count;
            vec3 blended = q * model_setups[s].morph_weights[0].x;
            for (uint k = 0u; k + 1u < weights; k++) {
                float weight = model_setups[s].morph_weights[(k + 1u) / 4u][(k + 1u) % 4u];
                uint t = first + k;
                if (t < targets.count) {
                    blended += model_targets[targets.first + t].xyz * weight;
                }
            }
            if (j == 0u) {
                position.xyz = blended;
            } else if (j == 1u) {
                normal.xyz = blended;
            } else if (j == 2u) {
                st.xyz = blended;
            } else {
                colour.xyz = blended;
            }
        }
        // 0x0B3-0x0D3: the effects
        if ((effects & MODEL_EFFECT_RIPPLE) != 0u) {
            float moved = model_wave_at(model_setups[s].ripple, st.x + st.y);
            st.xy += vec2(moved);
        }
        if ((effects & MODEL_EFFECT_SCREEN_ST) != 0u) {
            st.xyz = model_screen_st(st.xyz, model_setups[s].screen[0] * vec4(position.xyz, 1.0));
        } else if ((effects & MODEL_EFFECT_SCREEN_ST_WAVED) != 0u) {
            vec4 p = model_setups[s].inverse_bone[0] * vec4(position.xyz, 1.0);
            float moved = model_wave_at(model_setups[s].ripple, p.x + p.y + p.z);
            st.xyz = model_screen_st(st.xyz, model_setups[s].camera * vec4(p.xyz + vec3(moved), 1.0));
        }
        if ((effects & MODEL_EFFECT_POSITION_WAVE) != 0u) {
            vec4 p = model_setups[s].inverse_bone[0] * vec4(position.xyz, 1.0);
            float moved = model_wave_at(model_setups[s].position_wave, p.x + p.y + p.z);
            position.xyz = (model_setups[s].wave_back * vec4(p.xyz + vec3(moved), 1.0)).xyz;
        }
    }
    if (pass == MODEL_LIGHT_MAPPED) {
        // 0x75D: S T from the normal turned to the view
        vec4 turned = model_setups[s].inverse_bone[vertex_bone] * vec4(normal.xyz, 0.0);
        vec4 n = model_setups[s].view * vec4(turned.xyz, 0.0);
        float inverse_length = 1.0 / sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        st.xyz = vec3((n.x * inverse_length * 0.5 + 0.5) * 512.0, (n.y * inverse_length * 0.5 + 0.5) * 512.0, 512.0);
    }

    // 0x12B / 0x17C / 0x382: the transform by the vertex's bone (0x372: the first); the fog
    uint bone = pass == MODEL_INSIDE || vertex_bone >= model_setups[s].counts.x ? 0u : vertex_bone;
    vec4 screen = model_setups[s].screen[bone] * vec4(position.xyz, 1.0);
    vec4 clip = model_setups[s].clip[bone] * vec4(position.xyz, 1.0);
    vec4 f = model_setups[s].fog;
    float fog_w = pass != MODEL_INSIDE && model_setups[s].counts.z != 0u ? clip.w : screen.w;
    float fog = min(max((f.y - fog_w) * f.z, f.w), f.x);
    uint fixed_fog = model_fog_fixed(fog);
    float gs_fog = float((fixed_fog >> 3) & 0xFFu);
#ifdef SCN_MODEL_DRAW
    // Visibility still uses the game's carry. In the visible ramp keep the
    // fraction for fog and the light map, including between game frames.
    if ((pc.flags & DRAW_MODEL_MATERIAL) != 0u && fog >= 0.0 && fog < 524287.96875)
        gs_fog = min(mod(fog * 512.0, 256.0), 255.0);
#endif

    vec4 a = model_setups[s].ambient, d = model_setups[s].default_light;
    vec4 rgba;
    if (pass == MODEL_LIGHT_MAPPED) {
        // 0x231: white; the alpha without the lights, by the fog's F / 255
        float lit_part = material[0].w * d.x + colour.w * d.y;
        float extra_part = model_setups[s].extra_colour.w * (material[1].w * a.x + colour.w * a.y);
        float base = material[2].w * a.z + colour.w * a.w;
        float alpha = min(base + extra_part + lit_part, 255.0);
        rgba = vec4(255.0, 255.0, 255.0, alpha * gs_fog / 255.0);
    } else {
        // 0x1B5: the four lights by the normal
        vec4 intensity = model_setups[s].light_rows[bone * 4u] * normal.x +
                         model_setups[s].light_rows[bone * 4u + 1u] * normal.y +
                         model_setups[s].light_rows[bone * 4u + 2u] * normal.z + model_setups[s].light_bias;
        intensity = max(intensity, vec4(0.0));
        vec4 lit = model_setups[s].light_colour[0] * intensity.x + model_setups[s].light_colour[1] * intensity.y +
                   model_setups[s].light_colour[2] * intensity.z + model_setups[s].light_colour[3] * intensity.w;
        // 0x1D4: the point lights
        for (uint i = 0u; i < model_setups[s].counts.y; i++) {
            vec4 p = model_setups[s].point_position[i], c = model_setups[s].point_colour[i];
            vec3 to_light = p.xyz - position.xyz;
            float distance2 = dot(to_light, to_light);
            float near = max(1.0 + p.w * distance2, 0.0);
            float facing = max(c.w + dot(to_light, normal.xyz) / sqrt(distance2), 0.0);
            lit.xyz += c.xyz * (facing * (near * near) * (near * near));
        }
        // 0x207: the material's colours and the vertex's, at most 255
        vec4 lit_part = material[0] * d.x + colour * d.y;
        vec4 extra_part = model_setups[s].extra_colour * (material[1] * a.x + colour * a.y);
        vec4 base = material[2] * a.z + colour * a.w;
        rgba = min(base + (extra_part + lit_part * lit), vec4(255.0));
    }

    ModelPlaced placed;
    placed.screen = screen;
    placed.clip = clip;
    placed.stq = st.xyz;
    placed.fog = gs_fog;
    placed.colour = rgba;
    // (0x17C, without the clip test, drops the kick bit: model_maths.c)
    bool kicks = pass == MODEL_INSIDE || model_setups[s].counts.z != 0u;
    placed.flags = ((vertex.flags & MODEL_VERTEX_NO_KICK) != 0u && kicks ? MODEL_PLACED_NO_KICK : 0u) |
                   ((fixed_fog & 0x4000u) != 0u ? MODEL_PLACED_FOGGED_OUT : 0u);
    return placed;
}
