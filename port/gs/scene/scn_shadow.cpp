// The game's shadow parts found among the primitives (scn_shadow.h)
#include "scn_shadow.h"

#include <algorithm>
#include <array>
#include <cmath>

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
    if (volumes.empty()) {
        return ShadowBox{};
    }
    float lx = volumes[0].x, hx = lx, ly = volumes[0].y, hy = ly;
    for (const Vertex &v : volumes) {
        lx = std::min(lx, v.x);
        hx = std::max(hx, v.x);
        ly = std::min(ly, v.y);
        hy = std::max(hy, v.y);
    }
    ShadowBox box;
    box.x0 = std::max({static_cast<int32_t>(std::floor(lx)) - 2, scissor[0], 0});
    box.y0 = std::max({static_cast<int32_t>(std::floor(ly)) - 2, scissor[1], 0});
    box.x1 = std::min(static_cast<int32_t>(std::ceil(hx)) + 2, scissor[2]);
    box.y1 = std::min(static_cast<int32_t>(std::ceil(hy)) + 2, scissor[3]);
    return box;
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

// Keep the game's rule that all three starting corners lie in view. End each edge at the first
// clip plane it crosses, retaining the cap at those three endpoints to close the volume.
bool clip_edge(const Point &a, Point &b) {
    float end = 1.0f;
    for (int i = 0; i < 3; ++i) {
        for (float sign : {-1.0f, 1.0f}) {
            float from = a[3] + sign * a[i], to = b[3] + sign * b[i];
            if (from < 0) {
                return false;
            }
            if (to < 0) {
                end = std::min(end, from / (from - to));
            }
        }
    }
    for (int i = 0; i < 4; ++i) {
        b[i] = a[i] + (b[i] - a[i]) * end;
    }
    return a[3] > 0 && b[3] > 0;
}

float winding(const Vertex &a, const Vertex &b, const Vertex &c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x) < 0 ? -1.0f : 1.0f;
}
} // namespace

// Model shadow records replace the volume triangles at the same point between the depth copy and stretch.
// Each KAGG triangle forms a prism. Project its caps and sides directly into the frame in float, keeping
// the sign of each face (the two GS blending contexts chosen by 0x678).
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
    auto project = [&](const Point &p, Vertex &result) {
        Point s = transform(shadow.screen, p);
        if (!(s[3] > 0)) {
            return false;
        }
        const float x = (s[0] / s[3] - 1728) * shadow.scale[0] + 1728 - state.xyoffset[0] / 16.0f;
        const float y = (s[1] / s[3] - 1824) * shadow.scale[1] + 1824 - state.xyoffset[1] / 16.0f;
        result.x = copy_.u0 + (x - copy_.x0) * sx;
        result.y = copy_.v0 + (y - copy_.y0) * sy;
        result.z = s[2] / s[3];
        return std::isfinite(result.x) && std::isfinite(result.y) && std::isfinite(result.z);
    };
    auto triangle = [&](Vertex a, Vertex b, Vertex c, float sign) {
        a.s = b.s = c.s = sign;
        volumes_.push_back(a);
        volumes_.push_back(b);
        volumes_.push_back(c);
    };
    for (uint32_t i = 0; i < shadow.count; ++i) {
        Point world[3];
        for (uint32_t j = 0; j < 3; ++j) {
            const auto &v = shadow.vertices[3 * i + j];
            world[j] = transform(shadow.bones[v.bone], {v.position[0], v.position[1], v.position[2], 1});
        }
        if (!away_from_light(world[0], world[1], world[2], shadow.extrusion)) {
            continue;
        }
        Vertex front[3]{}, back[3]{};
        bool visible = true;
        for (int j = 0; j < 3; ++j) {
            Point endpoint = world[j];
            for (int axis = 0; axis < 3; ++axis) {
                endpoint[axis] += shadow.extrusion[axis];
            }
            Point p = transform(shadow.clip, world[j]), q = transform(shadow.clip, endpoint);
            if (!clip_edge(p, q) || !project(p, front[j]) || !project(q, back[j])) {
                visible = false;
                break;
            }
        }
        if (!visible) {
            continue;
        }
        prisms_.push_back({{shadow.identity, shadow.mesh, shadow.batch, i}, static_cast<uint32_t>(volumes_.size())});
        const auto &[a, b, c] = front;
        const auto &[aa, bb, cc] = back;
        // The strip B C A A' B B' C C' A' B'. The seam C-A spans both ends of the strip.
        triangle(b, c, a, winding(a, b, c));
        triangle(c, a, aa, winding(c, cc, a));
        triangle(a, aa, b, winding(a, aa, b));
        triangle(aa, b, bb, winding(a, aa, b));
        triangle(b, bb, c, winding(b, bb, c));
        triangle(bb, c, cc, winding(b, bb, c));
        triangle(c, cc, aa, winding(c, cc, a));
        triangle(cc, aa, bb, winding(cc, bb, aa));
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
            auto [entry, unique] = known_.try_emplace(prism.key);
            if (unique) {
                auto at = scene.vertices.begin() + pass.first_vertex + prism.first;
                std::copy_n(at, ShadowPrism::vertices, entry->second.begin());
            } else {
                // More than one projection of the same face. Zero is never a face sign.
                entry->second.front().s = 0;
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
        for (auto &[id, vertices] : known_) {
            auto key = id;
            PORT_STATE(io, key);
            PORT_STATE(io, vertices);
        }
    }
    return true;
}

bool ShadowHistory::previous(const ShadowPass &pass, std::span<Vertex> vertices) const {
    bool moved = false;
    for (const auto &prism : pass.prisms) {
        auto at = known_.find(prism.key);
        if (at == known_.end() || at->second.front().s == 0) {
            continue;
        }
        auto to = vertices.subspan(prism.first, ShadowPrism::vertices);
        std::copy(at->second.begin(), at->second.end(), to.begin());
        moved = true;
    }
    return moved;
}

} // namespace scn
