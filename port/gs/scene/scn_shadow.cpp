// The game's shadow parts found among the primitives (scn_shadow.h)
#include "scn_shadow.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

extern "C" {
#include "gs_swizzle.h"
#include "port/savestate.h"
}

namespace scn {

namespace {

uint32_t field(uint64_t v, int lo, int bits) {
    return static_cast<uint32_t>((v >> lo) & ((1ull << bits) - 1));
}

bool is_depth_format(uint32_t psm) {
    return psm == GS_PSMZ32 || psm == GS_PSMZ24 || psm == GS_PSMZ16 || psm == GS_PSMZ16S;
}

bool is_16bit_colour(uint32_t psm) {
    return psm == GS_PSMCT16 || psm == GS_PSMCT16S;
}

// ALPHA's A, B, C and D (FIX aside)
constexpr uint32_t blend_add = 0x68u;      // Cs * FIX + Cd
constexpr uint32_t blend_subtract = 0xA1u; // (Cd - Cs) * FIX
constexpr uint32_t blend_darken = 0x44u;   // (Cs - Cd) * As + Cd

float texel(uint32_t uv, int shift) {
    return static_cast<float>((uv >> shift) & 0x3FFFu) / 16.0f;
}

} // namespace

ShadowBox shadow_box(std::span<const Vertex> volumes, const int32_t scissor[4]) {
    constexpr float nearest_w = 1.0f, far_off = 1e6f; // (far_off: any picture's pixels, whole in an int32_t)
    float lx = far_off, hx = -far_off, ly = far_off, hy = -far_off;
    auto take = [&](float x, float y, float w) {
        x = std::clamp(x / w, -far_off, far_off);
        y = std::clamp(y / w, -far_off, far_off);
        lx = std::min(lx, x);
        hx = std::max(hx, x);
        ly = std::min(ly, y);
        hy = std::max(hy, y);
    };
    for (size_t first = 0; first + 3 <= volumes.size(); first += 3) {
        for (size_t k = 0; k < 3; k++) {
            const Vertex &a = volumes[first + k], &b = volumes[first + (k + 1) % 3];
            if (a.q >= nearest_w) {
                take(a.x, a.y, a.q);
            }
            if ((a.q >= nearest_w) != (b.q >= nearest_w)) {
                const float t = (nearest_w - a.q) / (b.q - a.q);
                take(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, nearest_w);
            }
        }
    }
    if (lx > hx) {
        return ShadowBox{};
    }
    ShadowBox box;
    box.x0 = std::max({static_cast<int32_t>(std::floor(lx)) - 2, scissor[0], 0});
    box.y0 = std::max({static_cast<int32_t>(std::floor(ly)) - 2, scissor[1], 0});
    box.x1 = std::min(static_cast<int32_t>(std::ceil(hx)) + 2, scissor[2]);
    box.y1 = std::min(static_cast<int32_t>(std::ceil(hy)) + 2, scissor[3]);
    return box;
}

float shadow_nearer_z(float z, float bias_z, float bias_ref) {
    if (!(z > 0)) {
        return 0;
    }
    if (bias_ref > 0) {
        // Z is 2^20 / w: the bias a distance off w
        const float rest = 1 - z * (bias_z / (bias_ref * bias_ref));
        if (!(rest > 0)) {
            return std::numeric_limits<float>::infinity();
        }
        if (z / rest > bias_ref) {
            return z / rest;
        }
    }
    return (z + std::sqrt(z * z + 4 * z * bias_z)) / 2; // about bias_z levels; the two meet at bias_ref
}

void write_prism(const ShadowPrism::Points &points, std::span<Vertex> out) {
    // the cap, the far end, and each side's two; an edge two faces share is walked both ways
    static constexpr uint8_t corner[ShadowPrism::vertices] = {0, 1, 2, 3, 5, 4, 0, 3, 4, 0, 4, 1,
                                                              1, 4, 5, 1, 5, 2, 2, 5, 3, 2, 3, 0};
    for (size_t i = 0; i < ShadowPrism::vertices; i++) {
        const auto &p = points[corner[i]];
        Vertex v{};
        v.x = p[0];
        v.y = p[1];
        v.z = p[2];
        v.q = p[3];
        out[i] = v;
    }
}

ShadowWatch::Part ShadowWatch::see(const GsPrim &p) {
    if (depth_copy(p)) {
        return Part::depth_copy;
    }
    if (volume(p)) {
        return Part::volume;
    }
    if (stretch(p)) {
        return Part::stretch;
    }
    return Part::none;
}

void ShadowWatch::begin(const PortGsShadowPass &pass, const GsPrim &state) {
    DepthCopy copy;
    copy.valid = pass.width != 0 && pass.height != 0;
    copy.target_base = field(state.ctx.frame, 0, 9) * 32;
    copy.depth_base = pass.depth_base;
    copy.depth_width_64 = pass.depth_width_64;
    copy.depth_psm = pass.depth_psm;
    copy.x0 = 1728.0f - state.xyoffset[0] / 16.0f;
    copy.y0 = 1824.0f - state.xyoffset[1] / 16.0f;
    copy.x1 = copy.x0 + static_cast<float>(pass.width);
    copy.y1 = copy.y0 + static_cast<float>(pass.height);
    copy.u1 = 640.0f;
    copy.v1 = 448.0f;
    copy_ = copy;
    explicit_pass_ = copy.valid;
    count_base_ = 0;
    volumes_.clear();
    prisms_.clear();
}

bool ShadowWatch::end(const PortGsShadowPass &pass, const GsPrim &state) {
    if (!explicit_pass_) {
        return false;
    }
    finish(state, pass.rgba, 128);
    return true;
}

// A sprite reading a depth buffer as its texture into a buffer of another place: the frame's depth copied down
bool ShadowWatch::depth_copy(const GsPrim &p) {
    if (explicit_pass_ || p.type != GS_SPRITE ||
        (p.flags & (GS_PRIM_TME | GS_PRIM_FST)) != (GS_PRIM_TME | GS_PRIM_FST)) {
        return false;
    }
    const uint64_t tex0 = p.ctx.tex0;
    const uint32_t tbp = field(tex0, 0, 14), tpsm = field(tex0, 20, 6);
    const uint32_t fbp = field(p.ctx.frame, 0, 9) * 32;
    if (!is_depth_format(tpsm) || fbp == tbp) {
        return false;
    }
    DepthCopy c;
    c.valid = true;
    c.target_base = fbp;
    c.depth_base = tbp;
    c.depth_width_64 = field(tex0, 14, 6);
    c.depth_psm = tpsm;
    c.x0 = static_cast<float>(p.v[0].x) / 16.0f;
    c.y0 = static_cast<float>(p.v[0].y) / 16.0f;
    c.x1 = static_cast<float>(p.v[1].x) / 16.0f;
    c.y1 = static_cast<float>(p.v[1].y) / 16.0f;
    c.u0 = texel(p.v[0].uv, 0);
    c.v0 = texel(p.v[0].uv, 16);
    c.u1 = texel(p.v[1].uv, 0);
    c.v1 = texel(p.v[1].uv, 16);
    if (c.x1 == c.x0 || c.y1 == c.y0) {
        return false;
    }
    copy_ = c;
    volumes_.clear();
    prisms_.clear();
    count_base_ = 0;
    return true;
}

namespace {
using Point = std::array<float, 4>;

Point transform(const PortDrawMatrix &matrix, const Point &p) {
    Point result{};
    for (int i = 0; i < 4; ++i) {
        result[i] = matrix[0][i] * p[0] + matrix[1][i] * p[1] + matrix[2][i] * p[2] + matrix[3][i] * p[3];
    }
    return result;
}

bool away_from_light(const Point &a, const Point &b, const Point &c, const float *extrusion) {
    float x = b[0] - a[0], y = b[1] - a[1], z = b[2] - a[2];
    float u = c[0] - a[0], v = c[1] - a[1], w = c[2] - a[2];
    return (y * w - z * v) * extrusion[0] + (z * u - x * w) * extrusion[1] + (x * v - y * u) * extrusion[2] < 0;
}

} // namespace

// Model shadow records replace the volume triangles at the same point between the depth copy and stretch.
// Each KAGG triangle turned from the light forms a prism, placed on the frame in float, homogeneous. The game's own
// (VU1's 0x678) leaves out a triangle with a corner off the picture and ends each edge at the first clip plane it
// crosses: at the picture's edge a body's shadow comes apart there, and a prism's ends move with the view.
void ShadowWatch::volume(const PortGsShadow &shadow, const GsPrim &state) {
    if (!copy_.valid || field(state.ctx.zbuf, 0, 9) * 32 != copy_.target_base ||
        !is_16bit_colour(field(state.ctx.frame, 24, 6))) {
        return;
    }
    const uint32_t base = field(state.ctx.frame, 0, 9) * 32;
    if (count_base_ != base) {
        count_base_ = base;
        volumes_.clear();
        prisms_.clear();
    }
    const float sx = (copy_.u1 - copy_.u0) / (copy_.x1 - copy_.x0);
    const float sy = (copy_.v1 - copy_.v0) / (copy_.y1 - copy_.y0);
    // the sum's x and y as linear ones of the homogeneous point: ((x / w - 1728) * scale + 1728 - XYOFFSET - x0) * sx + u0
    const float at_x = 1728 * (1 - shadow.scale[0]) - state.xyoffset[0] / 16.0f - copy_.x0;
    const float at_y = 1824 * (1 - shadow.scale[1]) - state.xyoffset[1] / 16.0f - copy_.y0;
    auto place = [&](const Point &p, std::array<float, 4> &out) {
        const Point s = transform(shadow.screen, transform(shadow.clip, p));
        out = {(s[0] * shadow.scale[0] + at_x * s[3]) * sx + copy_.u0 * s[3],
               (s[1] * shadow.scale[1] + at_y * s[3]) * sy + copy_.v0 * s[3], s[2], s[3]};
        return std::all_of(out.begin(), out.end(), [](float v) { return std::isfinite(v); });
    };
    for (uint32_t i = 0; i < shadow.count; ++i) {
        Point world[3];
        for (uint32_t j = 0; j < 3; ++j) {
            const auto &v = shadow.vertices[3 * i + j];
            world[j] = transform(shadow.bones[v.bone], {v.position[0], v.position[1], v.position[2], 1});
        }
        ShadowPrism prism{{shadow.identity, shadow.mesh, shadow.batch, i}, {}, ShadowPrism::faces_light};
        bool placed = true;
        for (int j = 0; j < 3; ++j) {
            Point carried = world[j];
            for (int axis = 0; axis < 3; ++axis) {
                carried[axis] += shadow.extrusion[axis];
            }
            placed = place(world[j], prism.points[j]) && place(carried, prism.points[j + 3]) && placed;
        }
        if (!placed) {
            continue;
        }
        if (away_from_light(world[0], world[1], world[2], shadow.extrusion)) {
            prism.first = static_cast<uint32_t>(volumes_.size());
            volumes_.resize(volumes_.size() + ShadowPrism::vertices);
            write_prism(prism.points, std::span(volumes_).last(ShadowPrism::vertices));
        }
        prisms_.push_back(prism);
    }
}

// A triangle counted into a 16-bit buffer against the copy (ZTST greater or equal, or greater), adding or subtracting
bool ShadowWatch::volume(const GsPrim &p) {
    if (!copy_.valid || p.type != GS_TRIANGLE || (p.flags & GS_PRIM_ABE) == 0 || (p.flags & GS_PRIM_TME) != 0) {
        return false;
    }
    const uint64_t test = p.ctx.test, zbuf = p.ctx.zbuf, frame = p.ctx.frame;
    const uint32_t ztst = field(test, 17, 2);
    if (field(test, 16, 1) == 0 || (ztst != 2 && ztst != 3) || field(zbuf, 0, 9) * 32 != copy_.target_base ||
        !is_16bit_colour(field(frame, 24, 6))) {
        return false;
    }
    const uint32_t blend = field(p.ctx.alpha, 0, 8);
    if (blend != blend_add && blend != blend_subtract) {
        return false;
    }
    const uint32_t fbp = field(frame, 0, 9) * 32;
    if (count_base_ != fbp) {
        count_base_ = fbp;
        volumes_.clear();
        prisms_.clear();
    }
    // the copy's pixel (x, y) holds the depth at its sprite's texel: the volume placed on the frame there
    const float sx = (copy_.u1 - copy_.u0) / (copy_.x1 - copy_.x0);
    const float sy = (copy_.v1 - copy_.v0) / (copy_.y1 - copy_.y0);
    const float sign = blend == blend_add ? 1.0f : -1.0f;
    for (int i = 0; i < 3; i++) {
        Vertex v{};
        v.x = copy_.u0 + (static_cast<float>(p.v[i].x) / 16.0f - copy_.x0) * sx;
        v.y = copy_.v0 + (static_cast<float>(p.v[i].y) / 16.0f - copy_.y0) * sy;
        v.z = static_cast<float>(p.v[i].z);
        v.s = sign;
        v.q = 1;
        volumes_.push_back(v);
    }
    return true;
}

// The count buffer, a 16-bit texture, darkening another buffer by its stored alpha bit
bool ShadowWatch::stretch(const GsPrim &p) {
    if (explicit_pass_ || count_base_ == 0 || p.type != GS_SPRITE ||
        (p.flags & (GS_PRIM_TME | GS_PRIM_ABE)) != (GS_PRIM_TME | GS_PRIM_ABE)) {
        return false;
    }
    const uint64_t tex0 = p.ctx.tex0;
    const uint32_t fbp = field(p.ctx.frame, 0, 9) * 32;
    if (field(tex0, 0, 14) != count_base_ || !is_16bit_colour(field(tex0, 20, 6)) || fbp == count_base_ ||
        field(p.ctx.alpha, 0, 8) != blend_darken) {
        return false;
    }
    // modulated by the vertex, the texture's alpha used: As is TA1 * the vertex's alpha where the bit is set and TA0's
    // where not; only a mask that leaves the unshadowed alone (TA0 0, AEM off) is the PC's to draw. Cs is the vertex's
    // colour times the mask's texel where in shadow: a count below 0 (bit 15 set) whose 5-bit colours are all but
    // always 31 (248 expanded), so the vertex's colour times 248 / 128. The game means it black (Enemies_DrawAll sets
    // only its alpha; patches/game/enemy.patch zeroes the rest, which on the PC were whatever the stack held: a dark
    // blue on Windows, 0, 0, 16); any colour is taken, the shadow moved toward it as the GS would
    const uint32_t rgba = p.v[1].rgba;
    const uint32_t ta0 = field(p.texa, 0, 8), aem = field(p.texa, 15, 1), ta1 = field(p.texa, 32, 8);
    if (field(tex0, 35, 2) != 0 || field(tex0, 34, 1) == 0 || ta0 != 0 || aem != 0) {
        return false;
    }
    finish(p, rgba, ta1);
    return true;
}

void ShadowWatch::finish(const GsPrim &p, uint32_t rgba, uint32_t ta1) {
    const uint32_t as = (ta1 * (rgba >> 24)) >> 7;
    for (int i = 0; i < 3; i++) {
        found_.tint[i] = static_cast<float>(std::min((248u * field(rgba, i * 8, 8)) >> 7, 255u)) / 255.0f;
    }
    found_.frame = p.ctx.frame;
    found_.scissor = p.ctx.scissor;
    found_.depth_base = copy_.depth_base;
    found_.depth_width_64 = copy_.depth_width_64;
    found_.depth_psm = copy_.depth_psm;
    found_.prisms = prisms_;
    found_.volumes = volumes_;
    found_.darken = std::min(static_cast<float>(as) / 128.0f, 1.0f);
    found_.offset[0] = static_cast<float>(p.xyoffset[0]) / 16.0f;
    found_.offset[1] = static_cast<float>(p.xyoffset[1]) / 16.0f;
    copy_ = DepthCopy();
    explicit_pass_ = false;
    count_base_ = 0;
    volumes_.clear();
    prisms_.clear();
}

void ShadowHistory::capture(const Scene &scene) {
    known_.clear();
    for (const auto &pass : scene.shadows) {
        for (const auto &prism : pass.prisms) {
            if (!prism.key[0]) {
                continue;
            }
            auto [entry, unique] = known_.try_emplace(prism.key, Known{prism.points, 0});
            if (!unique) {
                entry->second.twice = 1;
            }
        }
    }
}

bool ShadowHistory::state(PortStateIo *io) {
    uint32_t count = static_cast<uint32_t>(known_.size());
    PORT_STATE(io, count);
    if (count > 65536) return false;
    if (io->loading) {
        known_.clear();
        for (uint32_t i = 0; i < count; ++i) {
            decltype(known_)::key_type key;
            PORT_STATE(io, key);
            PORT_STATE(io, known_[key]);
        }
    } else {
        for (auto &[id, known] : known_) {
            auto key = id;
            PORT_STATE(io, key);
            PORT_STATE(io, known);
        }
    }
    return true;
}

const ShadowPrism::Points *ShadowHistory::previous(const ShadowPrism &prism) const {
    auto at = known_.find(prism.key);
    return at == known_.end() || at->second.twice ? nullptr : &at->second.points;
}

} // namespace scn
