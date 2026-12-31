// The automap's drawing as triangles (automap_chart.hpp). The look is the first automap's: a grey floor, lighter
// along its walls, ice blue lines, dimmer greys for the floors above and below (stats.rcss's palette).
#include "automap_chart.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>

namespace ui {
namespace {

// (opaque: as they looked over the glass #0b0d10)
constexpr uint32_t FLOOR = 0x747b86ff;  // the player's floor
constexpr uint32_t WALLED = 0x9fa7b4ff; // along its walls
constexpr uint32_t ABOVE = 0x3b404aff;  // a floor higher than the player's
constexpr uint32_t BELOW = 0x262b34ff;  // a floor lower
constexpr uint32_t EDGE = 0xa8c4e8ff;   // a wall's line (ice)
constexpr float LEVEL = 300.0f;         // a floor this near in height is the player's own
constexpr float OTHER = 700.0f;         // from here on it is another

constexpr float SQUARE = 200.0f;     // ChartGrid's
constexpr float SAME_HEIGHT = 160.0f; // the floor goes on over a step this high
constexpr float STEP = 25.0f;        // an edge is looked at this often
constexpr float PIECE = 200.0f;      // a line's pieces, at most: the fog is read at their ends
constexpr float RIM = 120.0f;        // the light rim's width
constexpr float RIM_SQUARES[] = {50.0f, 100.0f}; // its pieces, fine and coarse (SQUARE is made of whole ones)
constexpr size_t FINE_MOST = 20000;              // ... unless the areas in view have more of them (every area shown)
constexpr float FINE_FROM = 0.07f;               // pixels a world unit from which the fine ones are drawn
constexpr float WALL_HIGH = 120.0f;  // a wall lower than this is a step

struct Rgb {
    float r, g, b;
};

constexpr Rgb rgb(uint32_t c) {
    return {static_cast<float>(c >> 24), static_cast<float>((c >> 16) & 0xff), static_cast<float>((c >> 8) & 0xff)};
}

Rgb mix(Rgb a, Rgb b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }

float smooth(float from, float to, float x) {
    const float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

uint8_t byte(float v) { return static_cast<uint8_t>(std::clamp(v + 0.5f, 0.0f, 255.0f)); }

ChartVertex vertex(float x, float y, Rgb c, float alpha) {
    alpha = std::clamp(alpha, 0.0f, 1.0f);
    return {x, y, byte(c.r * alpha), byte(c.g * alpha), byte(c.b * alpha), byte(255 * alpha)};
}

// The height of the floor triangle at (x, z), when it is there
bool height_at(const PortAutomapTriangle &t, float x, float z, float *y) {
    const float (*p)[3] = t.p;
    const float d = (p[1][2] - p[2][2]) * (p[0][0] - p[2][0]) + (p[2][0] - p[1][0]) * (p[0][2] - p[2][2]);
    if (std::fabs(d) < 1e-3f) {
        return false;
    }
    const float u = ((p[1][2] - p[2][2]) * (x - p[2][0]) + (p[2][0] - p[1][0]) * (z - p[2][2])) / d;
    const float v = ((p[2][2] - p[0][2]) * (x - p[2][0]) + (p[0][0] - p[2][0]) * (z - p[2][2])) / d;
    const float w = 1 - u - v;
    if (u < -1e-4f || v < -1e-4f || w < -1e-4f) {
        return false;
    }
    *y = u * p[0][1] + v * p[1][1] + w * p[2][1];
    return true;
}

float distance_to(float x, float z, float ax, float az, float bx, float bz) {
    const float dx = bx - ax, dz = bz - az, l2 = dx * dx + dz * dz;
    const float t = l2 > 0 ? std::clamp(((x - ax) * dx + (z - az) * dz) / l2, 0.0f, 1.0f) : 0.0f;
    return std::hypot(x - ax - t * dx, z - az - t * dz);
}

// Where the triangle meets the height y, as a segment
bool slice(const PortAutomapTriangle &t, float y, ChartPoint *a, ChartPoint *b) {
    ChartPoint found[3];
    int n = 0;
    for (int e = 0; e < 3; e++) {
        const float *p = t.p[e], *q = t.p[(e + 1) % 3];
        if ((p[1] < y) != (q[1] < y)) {
            const float k = (y - p[1]) / (q[1] - p[1]);
            found[n++] = {p[0] + (q[0] - p[0]) * k, y, p[2] + (q[2] - p[2]) * k};
        }
    }
    if (n != 2) {
        return false;
    }
    *a = found[0];
    *b = found[1];
    return true;
}

// A convex polygon with a value carried at each corner, cut by half planes
struct Corner {
    float x, z, y, value;
};
using Polygon = std::vector<Corner>;

// keeps where a * x + b * z + c >= 0
void cut(Polygon &in, Polygon &out, float a, float b, float c) {
    out.clear();
    for (size_t i = 0; i < in.size(); i++) {
        const Corner &p = in[i], &q = in[(i + 1) % in.size()];
        const float dp = a * p.x + b * p.z + c, dq = a * q.x + b * q.z + c;
        if (dp >= 0) {
            out.push_back(p);
        }
        if ((dp >= 0) != (dq >= 0)) {
            const float t = dp / (dp - dq);
            out.push_back({p.x + (q.x - p.x) * t, p.z + (q.z - p.z) * t, p.y + (q.y - p.y) * t,
                           p.value + (q.value - p.value) * t});
        }
    }
    in.swap(out);
}

// a wall triangle as high as one that stops the player, standing up
bool tall(const PortAutomapTriangle &t) {
    const float top = std::min({t.p[0][1], t.p[1][1], t.p[2][1]}), bottom = std::max({t.p[0][1], t.p[1][1], t.p[2][1]});
    return !t.floor && bottom - top >= WALL_HIGH;
}

// The walls that break, and the floors under them cut along them (so that what was seen ends there)
void find_breakables(AreaChart &chart) {
    chart.breakables.clear();
    for (const PortAutomapTriangle &t : chart.triangles) {
        const float top = std::min({t.p[0][1], t.p[1][1], t.p[2][1]}), bottom = std::max({t.p[0][1], t.p[1][1], t.p[2][1]});
        ChartPoint a, b;
        // (low down and high up: a triangle standing on its point is narrow at one of them)
        for (float at : {0.02f, 0.98f}) {
            if (t.breakable && tall(t) && slice(t, top + (bottom - top) * at, &a, &b) &&
                std::hypot(b.x - a.x, b.z - a.z) > 4.0f) {
                chart.breakables.push_back({a.x, a.z, b.x, b.z, top, bottom});
            }
        }
    }
    std::vector<PortAutomapTriangle> out;
    Polygon sides[2], spare;
    for (const ChartBreakable &w : chart.breakables) {
        const float length = std::hypot(w.bx - w.ax, w.bz - w.az), nx = (w.bz - w.az) / length, nz = (w.ax - w.bx) / length;
        const float c = -(nx * w.ax + nz * w.az);
        out.clear();
        for (const PortAutomapTriangle &t : chart.triangles) {
            const float (*p)[3] = t.p;
            float least = 0, most = 0;
            for (int k = 0; k < 3; k++) {
                const float d = nx * p[k][0] + nz * p[k][2] + c;
                least = std::min(least, d), most = std::max(most, d);
            }
            if (!t.floor || least > -1 || most < 1 ||
                std::max({p[0][0], p[1][0], p[2][0]}) < std::min(w.ax, w.bx) - 1 ||
                std::min({p[0][0], p[1][0], p[2][0]}) > std::max(w.ax, w.bx) + 1 ||
                std::max({p[0][2], p[1][2], p[2][2]}) < std::min(w.az, w.bz) - 1 ||
                std::min({p[0][2], p[1][2], p[2][2]}) > std::max(w.az, w.bz) + 1) {
                out.push_back(t);
                continue;
            }
            for (int side = 0; side < 2; side++) {
                const float sign = side == 0 ? 1.0f : -1.0f;
                Polygon &piece = sides[side];
                piece.clear();
                for (int k = 0; k < 3; k++) {
                    piece.push_back({p[k][0], p[k][2], p[k][1], 0});
                }
                cut(piece, spare, sign * nx, sign * nz, sign * c);
                for (size_t n = 2; n < piece.size(); n++) {
                    PortAutomapTriangle part = t;
                    int k = 0;
                    for (const Corner *q : {&piece[0], &piece[n - 1], &piece[n]}) {
                        part.p[k][0] = q->x, part.p[k][1] = q->y, part.p[k][2] = q->z;
                        k++;
                    }
                    out.push_back(part);
                }
            }
        }
        chart.triangles.swap(out);
    }
}

// a wall that breaks stands between two places on the floor at y
bool breakable_between(std::span<const ChartBreakable> breakables, float x0, float z0, float x1, float z1, float y) {
    for (const ChartBreakable &w : breakables) {
        if (y <= w.top || y >= w.bottom + SAME_HEIGHT) {
            continue;
        }
        const auto side = [](float ax, float az, float bx, float bz, float x, float z) {
            return (bx - ax) * (z - az) - (bz - az) * (x - ax);
        };
        if ((side(w.ax, w.az, w.bx, w.bz, x0, z0) > 0) != (side(w.ax, w.az, w.bx, w.bz, x1, z1) > 0) &&
            (side(x0, z0, x1, z1, w.ax, w.az) > 0) != (side(x0, z0, x1, z1, w.bx, w.bz) > 0)) {
            return true;
        }
    }
    return false;
}

// A wall rising past (x, z) from the floor at y, within `near` of it
bool wall_at(const AreaChart &chart, float x, float z, float y, float near) {
    for (uint32_t n : chart.walls.at(x, z)) {
        const PortAutomapTriangle &t = chart.triangles[n];
        ChartPoint a, b;
        if (tall(t) && slice(t, y - WALL_HIGH * 0.5f, &a, &b) && distance_to(x, z, a.x, a.z, b.x, b.z) <= near) {
            return true;
        }
    }
    return false;
}

// The edges of the floor triangles past which there is no floor
void find_edges(AreaChart &chart) {
    for (const PortAutomapTriangle &t : chart.triangles) {
        if (!t.floor) {
            continue;
        }
        const float area = (t.p[1][0] - t.p[0][0]) * (t.p[2][2] - t.p[0][2]) -
                           (t.p[2][0] - t.p[0][0]) * (t.p[1][2] - t.p[0][2]);
        if (std::fabs(area) < 1.0f) {
            continue;
        }
        for (int e = 0; e < 3; e++) {
            const float *p = t.p[e], *q = t.p[(e + 1) % 3];
            const float dx = q[0] - p[0], dz = q[2] - p[2], length = std::hypot(dx, dz);
            if (length < 1.0f) {
                continue;
            }
            const float side = area > 0 ? 1.0f : -1.0f;
            const float nx = side * dz / length, nz = -side * dx / length; // outward
            const int steps = std::max(1, static_cast<int>(std::ceil(length / STEP)));
            auto point = [&](float k) {
                return ChartPoint{p[0] + dx * k, p[1] + (q[1] - p[1]) * k, p[2] + dz * k};
            };
            enum { NOTHING, WALL, DROP };
            auto look = [&](float k) {
                const ChartPoint at = point(k);
                for (float out : {4.0f, 20.0f}) {
                    if (chart.floor_at(at.x + nx * out, at.z + nz * out, at.y, SAME_HEIGHT)) {
                        return NOTHING;
                    }
                }
                return wall_at(chart, at.x, at.z, at.y, 30.0f) ? WALL : DROP;
            };
            int kind = NOTHING;
            float from = 0;
            auto end = [&](float to) {
                if (kind != NOTHING && (to - from) * length > 2.0f) {
                    const int pieces = std::max(1, static_cast<int>(std::ceil((to - from) * length / PIECE)));
                    for (int n = 0; n < pieces; n++) {
                        const float k0 = from + (to - from) * static_cast<float>(n) / static_cast<float>(pieces);
                        const float k1 = from + (to - from) * static_cast<float>(n + 1) / static_cast<float>(pieces);
                        chart.lines.push_back({point(k0), point(k1), nx, nz, kind == WALL});
                    }
                }
            };
            for (int s = 0; s < steps; s++) {
                const int now = look((static_cast<float>(s) + 0.5f) / static_cast<float>(steps));
                if (now != kind) {
                    // where it changed, between the middles of the two steps
                    float lo = std::max(0.0f, (static_cast<float>(s) - 0.5f) / static_cast<float>(steps));
                    float hi = (static_cast<float>(s) + 0.5f) / static_cast<float>(steps);
                    if (s == 0) {
                        hi = 0;
                    } else {
                        for (int b = 0; b < 4; b++) {
                            const float mid = (lo + hi) * 0.5f;
                            (look(mid) == kind ? lo : hi) = mid;
                        }
                    }
                    end(hi);
                    kind = now;
                    from = hi;
                }
            }
            end(1.0f);
        }
    }
}

// The walls that stand on a floor going on behind them, and the bare floor's ends just behind those, taken away
void find_inner_walls(AreaChart &chart) {
    const size_t edges = chart.lines.size();
    std::vector<ChartLine> inner;
    for (const PortAutomapTriangle &t : chart.triangles) {
        if (!tall(t)) {
            continue;
        }
        const float ux = t.p[1][0] - t.p[0][0], uy = t.p[1][1] - t.p[0][1], uz = t.p[1][2] - t.p[0][2];
        const float vx = t.p[2][0] - t.p[0][0], vy = t.p[2][1] - t.p[0][1], vz = t.p[2][2] - t.p[0][2];
        const float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        const float flat = std::hypot(nx, nz);
        if (flat < 1.0f || std::fabs(ny) > flat) {
            continue;
        }
        const float ax = nx / flat, az = nz / flat;
        const float top = std::min({t.p[0][1], t.p[1][1], t.p[2][1]}), bottom = std::max({t.p[0][1], t.p[1][1], t.p[2][1]});
        const float mx = (t.p[0][0] + t.p[1][0] + t.p[2][0]) / 3, mz = (t.p[0][2] + t.p[1][2] + t.p[2][2]) / 3;
        // a floor beside it, that it rises from: each height once
        std::array<float, 4> tried{};
        size_t tries = 0;
        for (float side : {30.0f, -30.0f}) {
            const float x = mx + ax * side, z = mz + az * side;
            for (uint32_t n : chart.floors.at(x, z)) {
                float y;
                if (!height_at(chart.triangles[n], x, z, &y) || y < top + WALL_HIGH || y > bottom + SAME_HEIGHT ||
                    tries == tried.size() ||
                    std::any_of(tried.begin(), tried.begin() + static_cast<ptrdiff_t>(tries),
                                [&](float o) { return std::fabs(o - y) < SAME_HEIGHT; })) {
                    continue;
                }
                tried[tries++] = y;
                ChartPoint a, b;
                if (!slice(t, std::min(y, bottom) - 40.0f, &a, &b)) {
                    continue;
                }
                const float length = std::hypot(b.x - a.x, b.z - a.z);
                const int pieces = std::max(1, static_cast<int>(std::ceil(length / (STEP * 2))));
                if (length < 4.0f) {
                    continue;
                }
                float from = -1;
                auto end = [&](float to) {
                    if (from >= 0) {
                        inner.push_back({{a.x + (b.x - a.x) * from, y, a.z + (b.z - a.z) * from},
                                         {a.x + (b.x - a.x) * to, y, a.z + (b.z - a.z) * to}, 0, 0, true});
                    }
                    from = -1;
                };
                for (int k = 0; k < pieces; k++) {
                    const float at = (static_cast<float>(k) + 0.5f) / static_cast<float>(pieces);
                    const float px = a.x + (b.x - a.x) * at, pz = a.z + (b.z - a.z) * at;
                    const bool both = chart.floor_at(px + ax * 25, pz + az * 25, y, SAME_HEIGHT) &&
                                      chart.floor_at(px - ax * 25, pz - az * 25, y, SAME_HEIGHT);
                    const float start = static_cast<float>(k) / static_cast<float>(pieces);
                    if (both && from < 0) {
                        from = start;
                    } else if (!both) {
                        end(start);
                    }
                    if (from >= 0 && (start - from) * length > PIECE) {
                        end(start);
                        from = start;
                    }
                }
                end(1.0f);
            }
        }
    }
    chart.lines.insert(chart.lines.end(), inner.begin(), inner.end());
    // (a floor's end with a wall standing just this side of it is hidden by the wall)
    std::vector<ChartLine> kept;
    for (size_t i = 0; i < chart.lines.size(); i++) {
        const ChartLine &line = chart.lines[i];
        if (i < edges && !line.wall) {
            const float x = (line.a.x + line.b.x) / 2, z = (line.a.z + line.b.z) / 2, y = (line.a.y + line.b.y) / 2;
            bool behind = false;
            for (float in = 20.0f; in <= 120.0f && !behind; in += 20.0f) {
                behind = wall_at(chart, x - line.nx * in, z - line.nz * in, y, 12.0f);
            }
            if (behind) {
                continue;
            }
        }
        kept.push_back(line);
    }
    chart.lines.swap(kept);
}

// The light rim: the floors near a wall's line cut into small squares, each corner as strong as it is near the wall
void add_rims(AreaChart &chart, float side, std::vector<ChartRim> &rims) {
    // the walls' lines by square, as flat triangles
    std::vector<PortAutomapTriangle> flat;
    std::vector<const ChartLine *> of;
    for (const ChartLine &line : chart.lines) {
        if (line.wall) {
            flat.push_back({{{line.a.x, line.a.y, line.a.z}, {line.b.x, line.b.y, line.b.z}, {line.b.x, line.b.y, line.b.z}},
                            1, 0, 0});
            of.push_back(&line);
        }
    }
    ChartGrid near;
    near.build(flat, true, RIM);
    const auto strength = [&](const Corner &c) {
        float least = RIM;
        for (uint32_t n : near.at(c.x, c.z)) {
            const ChartLine &line = *of[n];
            if (std::fabs((line.a.y + line.b.y) / 2 - c.y) < SAME_HEIGHT) {
                least = std::min(least, distance_to(c.x, c.z, line.a.x, line.a.z, line.b.x, line.b.z));
            }
        }
        return 1 - least / RIM;
    };
    const auto square = [side](float v) { return static_cast<int>(std::floor(v / side)); };
    Polygon row, piece, spare;
    for (const PortAutomapTriangle &t : chart.triangles) {
        if (!t.floor) {
            continue;
        }
        const float (*p)[3] = t.p;
        const int j0 = square(std::min({p[0][2], p[1][2], p[2][2]})), j1 = square(std::max({p[0][2], p[1][2], p[2][2]}));
        for (int j = j0; j <= j1; j++) {
            const float z = static_cast<float>(j) * side;
            row.clear();
            for (int k = 0; k < 3; k++) {
                row.push_back({p[k][0], p[k][2], p[k][1], 0});
            }
            cut(row, spare, 0, 1, -z);
            cut(row, spare, 0, -1, z + side);
            if (row.size() < 3) {
                continue;
            }
            float x0 = row[0].x, x1 = row[0].x;
            for (const Corner &c : row) {
                x0 = std::min(x0, c.x), x1 = std::max(x1, c.x);
            }
            for (int i = square(x0); i <= square(x1); i++) {
                const float x = static_cast<float>(i) * side;
                if (near.at(x + side / 2, z + side / 2).empty()) {
                    continue;
                }
                piece = row;
                cut(piece, spare, 1, 0, -x);
                cut(piece, spare, -1, 0, x + side);
                float most = 0;
                for (Corner &c : piece) {
                    c.value = strength(c);
                    most = std::max(most, c.value);
                }
                if (most < 0.02f) {
                    continue;
                }
                for (size_t n = 2; n < piece.size(); n++) {
                    ChartRim rim;
                    int k = 0;
                    for (const Corner *c : {&piece[0], &piece[n - 1], &piece[n]}) {
                        rim.p[k] = {c->x, c->y, c->z};
                        rim.strength[k++] = c->value;
                    }
                    rims.push_back(rim);
                }
            }
        }
    }
}

} // namespace

void ChartGrid::build(std::span<const PortAutomapTriangle> triangles, bool floors, float reach) {
    float x1 = 0, z1 = 0;
    bool any = false;
    for (const PortAutomapTriangle &t : triangles) {
        for (const float *p : {t.p[0], t.p[1], t.p[2]}) {
            x0_ = any ? std::min(x0_, p[0]) : p[0], x1 = any ? std::max(x1, p[0]) : p[0];
            z0_ = any ? std::min(z0_, p[2]) : p[2], z1 = any ? std::max(z1, p[2]) : p[2];
            any = true;
        }
    }
    x0_ -= reach, z0_ -= reach;
    width_ = any ? static_cast<int>((x1 + reach - x0_) / SQUARE) + 1 : 0;
    height_ = any ? static_cast<int>((z1 + reach - z0_) / SQUARE) + 1 : 0;
    from_.assign(static_cast<size_t>(width_) * static_cast<size_t>(height_) + 1, 0);
    auto each = [&](auto &&fn) {
        for (size_t n = 0; n < triangles.size(); n++) {
            const float (*p)[3] = triangles[n].p;
            if ((triangles[n].floor != 0) != floors) {
                continue;
            }
            const int i0 = static_cast<int>((std::min({p[0][0], p[1][0], p[2][0]}) - reach - x0_) / SQUARE);
            const int i1 = static_cast<int>((std::max({p[0][0], p[1][0], p[2][0]}) + reach - x0_) / SQUARE);
            const int j0 = static_cast<int>((std::min({p[0][2], p[1][2], p[2][2]}) - reach - z0_) / SQUARE);
            const int j1 = static_cast<int>((std::max({p[0][2], p[1][2], p[2][2]}) + reach - z0_) / SQUARE);
            for (int j = std::max(j0, 0); j <= std::min(j1, height_ - 1); j++) {
                for (int i = std::max(i0, 0); i <= std::min(i1, width_ - 1); i++) {
                    fn(static_cast<size_t>(j) * static_cast<size_t>(width_) + static_cast<size_t>(i),
                       static_cast<uint32_t>(n));
                }
            }
        }
    };
    each([&](size_t square, uint32_t) { from_[square + 1]++; });
    for (size_t i = 1; i < from_.size(); i++) {
        from_[i] += from_[i - 1];
    }
    list_.resize(from_.back());
    std::vector<uint32_t> next(from_.begin(), from_.end());
    each([&](size_t square, uint32_t n) { list_[next[square]++] = n; });
}

std::span<const uint32_t> ChartGrid::at(float x, float z) const {
    const int i = static_cast<int>(std::floor((x - x0_) / SQUARE)), j = static_cast<int>(std::floor((z - z0_) / SQUARE));
    if (i < 0 || j < 0 || i >= width_ || j >= height_) {
        return {};
    }
    const size_t square = static_cast<size_t>(j) * static_cast<size_t>(width_) + static_cast<size_t>(i);
    return std::span(list_).subspan(from_[square], from_[square + 1] - from_[square]);
}

bool AreaChart::floor_at(float x, float z, float y, float most) const {
    for (uint32_t n : floors.at(x, z)) {
        float at;
        if (height_at(triangles[n], x, z, &at) && std::fabs(at - y) <= most) {
            return true;
        }
    }
    return false;
}

void AreaChart::build(const PortAutomapShape &shape) {
    map = shape.map;
    version = shape.version;
    triangles.assign(shape.triangles, shape.triangles + shape.triangle_count);
    find_breakables(*this);
    lines.clear();
    rims.clear();
    coarse_rims.clear();
    bool any = false;
    for (const PortAutomapTriangle &t : triangles) {
        for (const float *p : {t.p[0], t.p[1], t.p[2]}) {
            if (t.floor) {
                x_min = any ? std::min(x_min, p[0]) : p[0], x_max = any ? std::max(x_max, p[0]) : p[0];
                z_min = any ? std::min(z_min, p[2]) : p[2], z_max = any ? std::max(z_max, p[2]) : p[2];
                any = true;
            }
        }
    }
    floors.build(triangles, true, 0);
    walls.build(triangles, false, 40);
    find_edges(*this);
    find_inner_walls(*this);
    add_rims(*this, RIM_SQUARES[0], rims);
    add_rims(*this, RIM_SQUARES[1], coarse_rims);
}

namespace {

// 1 seen, 0 not, -1 no floor of that height in the cell
int cell_seen(const PortAutomapPlan &plan, int i, int j, float y) {
    if (i < 0 || j < 0 || i >= plan.width || j >= plan.height) {
        return -1;
    }
    const size_t c = static_cast<size_t>(j) * static_cast<size_t>(plan.width) + static_cast<size_t>(i);
    const PortAutomapLayer *layers = &plan.layers[c * PORT_AUTOMAP_LAYERS];
    int best = -1;
    float best_d = 2 * SAME_HEIGHT;
    for (int k = 0; k < PORT_AUTOMAP_LAYERS && layers[k].y != PORT_AUTOMAP_NO_Y; k++) {
        const float d = std::fabs(static_cast<float>(layers[k].y) - y);
        if (d < best_d) {
            best_d = d;
            best = k;
        }
    }
    return best < 0 ? -1 : (plan.seen[c] >> best) & 1;
}

} // namespace

float chart_seen(const PortAutomapPlan &plan, float x, float z, float y, std::span<const ChartBreakable> breakables) {
    if (plan.layers == nullptr || plan.seen == nullptr) {
        return 0;
    }
    // between the middles of the four cells about it; a cell without this floor, or past a wall that breaks, has no say
    const float fi = (x - plan.x0) / PORT_AUTOMAP_CELL - 0.5f, fj = (z - plan.z0) / PORT_AUTOMAP_CELL - 0.5f;
    const int i = static_cast<int>(std::floor(fi)), j = static_cast<int>(std::floor(fj));
    const float u = fi - static_cast<float>(i), v = fj - static_cast<float>(j);
    float sum = 0, weight = 0;
    for (int n = 0; n < 4; n++) {
        const int seen = cell_seen(plan, i + (n & 1), j + (n >> 1), y);
        const float w = ((n & 1) != 0 ? u : 1 - u) * ((n >> 1) != 0 ? v : 1 - v) + 1e-3f;
        if (seen >= 0 && !breakable_between(breakables, x, z, plan.x0 + (static_cast<float>(i + (n & 1)) + 0.5f) * PORT_AUTOMAP_CELL,
                                            plan.z0 + (static_cast<float>(j + (n >> 1)) + 0.5f) * PORT_AUTOMAP_CELL, y)) {
            weight += w;
            sum += seen != 0 ? w : 0;
        }
    }
    return weight > 0 ? sum / weight : 0;
}

void ChartMesh::polygon(std::span<const float> xy, uint32_t rgba) {
    const int first = static_cast<int>(vertices.size());
    for (size_t i = 0; i + 1 < xy.size(); i += 2) {
        vertices.push_back(vertex(xy[i], xy[i + 1], rgb(rgba), static_cast<float>(rgba & 0xff) / 255));
    }
    for (int i = 2; i < static_cast<int>(xy.size() / 2); i++) {
        indices.insert(indices.end(), {first, first + i - 1, first + i});
    }
}

void ChartMesh::line(float ax, float ay, float bx, float by, float width, uint32_t rgba_a, uint32_t rgba_b) {
    const float length = std::hypot(bx - ax, by - ay);
    const float ux = length > 0 ? (bx - ax) / length : 1, uy = length > 0 ? (by - ay) / length : 0;
    const float half = width / 2, inner = std::max(half - 0.5f, 0.0f), outer = half + 0.5f;
    const float strong = std::min(1.0f, width); // (thinner than a pixel: fainter)
    const int first = static_cast<int>(vertices.size());
    ax -= ux * half * 0.35f, ay -= uy * half * 0.35f, bx += ux * half * 0.35f, by += uy * half * 0.35f; // (joints closed)
    for (const float side : {-outer, -inner, inner, outer}) {
        const float alpha = std::fabs(side) == outer ? 0.0f : strong;
        vertices.push_back(vertex(ax - uy * side, ay + ux * side, rgb(rgba_a),
                                  alpha * static_cast<float>(rgba_a & 0xff) / 255));
        vertices.push_back(vertex(bx - uy * side, by + ux * side, rgb(rgba_b),
                                  alpha * static_cast<float>(rgba_b & 0xff) / 255));
    }
    for (int s = 0; s < 3; s++) {
        const int v = first + s * 2;
        indices.insert(indices.end(), {v, v + 1, v + 2, v + 2, v + 1, v + 3});
    }
}

namespace {

constexpr int BUCKETS = 12;
constexpr float BUCKET = 150.0f;

class Painter {
  public:
    Painter(const ChartArea &area, std::span<const ChartArea> all, const ChartLook &look, ChartMesh &mesh)
        : area_(area), all_(all), look_(look), mesh_(mesh) {}

    static int bucket(float y, float floor_y) {
        return std::min(BUCKETS - 1, static_cast<int>(std::fabs(y - floor_y) / BUCKET));
    }
    bool near(float x0, float x1, float z0, float z1) const {
        return any_shows(x0, x1, z0, z1) && x1 + area_.x >= look_.x - look_.reach_x && x0 + area_.x <= look_.x + look_.reach_x &&
               z1 + area_.z >= look_.z - look_.reach_z && z0 + area_.z <= look_.z + look_.reach_z;
    }
    float seen(float x, float z, float y) const {
        return look_.reveal ? shows(x, z, y) : shows(x, z, y) * chart_seen(*area_.plan, x, z, y, area_.chart->breakables);
    }
    float shows(float x, float z, float y) const { return area_.whole >= 1 ? 1.0f : chart_shows(area_, x, z, y); }
    // whether any of it can show: something this wide (its own frame)
    bool any_shows(float x0, float x1, float z0, float z1) const {
        return area_.whole > 0 || std::any_of(area_.openings.begin(), area_.openings.end(), [&](const ChartPoint &o) {
                   return x1 > o.x - STRETCH_REACH && x0 < o.x + STRETCH_REACH && z1 > o.z - STRETCH_REACH &&
                          z0 < o.z + STRETCH_REACH;
               });
    }
    // ... at a corner of something whose middle is (mx, mz): a corner on a wall that breaks goes by its own side of it
    float seen_from(float mx, float mz, float x, float z, float y) const {
        if (look_.reveal) {
            return shows(x, z, y);
        }
        const float d = std::hypot(mx - x, mz - z);
        const float k = area_.chart->breakables.empty() || d < 1e-3f ? 0.0f : std::min(4.0f / d, 0.5f);
        return seen(x + (mx - x) * k, z + (mz - z) * k, y);
    }

    void floor(const PortAutomapTriangle &t) {
        const float x0 = std::min({t.p[0][0], t.p[1][0], t.p[2][0]}), x1 = std::max({t.p[0][0], t.p[1][0], t.p[2][0]});
        const float z0 = std::min({t.p[0][2], t.p[1][2], t.p[2][2]}), z1 = std::max({t.p[0][2], t.p[1][2], t.p[2][2]});
        const float y0 = std::min({t.p[0][1], t.p[1][1], t.p[2][1]}), y1 = std::max({t.p[0][1], t.p[1][1], t.p[2][1]});
        const PortAutomapPlan &plan = *area_.plan;
        const int i0 = cell((x0 - plan.x0)), i1 = cell(x1 - plan.x0), j0 = cell(z0 - plan.z0), j1 = cell(z1 - plan.z0);
        // whole when all of it, and what is about it, was seen
        bool all = true, any = look_.reveal;
        for (int j = j0 - 1; j <= j1 + 1 && !look_.reveal && (all || !any); j++) {
            for (int i = i0 - 1; i <= i1 + 1; i++) {
                const int s = cell_seen(plan, i, j, (y0 + y1) / 2);
                all = all && s != 0;
                any = any || s > 0;
            }
        }
        if (!any && y1 - y0 < SAME_HEIGHT) {
            return;
        }
        shape_.clear();
        for (const float *p : {t.p[0], t.p[1], t.p[2]}) {
            shape_.push_back({p[0], p[2], p[1], 0});
        }
        if ((all || look_.reveal) && y1 - y0 < 2 * BUCKET && area_.whole >= 1) {
            fill(shape_);
            return;
        }
        for (int j = j0; j <= j1; j++) {
            row_ = shape_;
            const float z = plan.z0 + static_cast<float>(j) * PORT_AUTOMAP_CELL;
            cut(row_, spare_, 0, 1, -z);
            cut(row_, spare_, 0, -1, z + PORT_AUTOMAP_CELL);
            for (int i = i0; i <= i1 && row_.size() >= 3; i++) {
                piece_ = row_;
                const float x = plan.x0 + static_cast<float>(i) * PORT_AUTOMAP_CELL;
                cut(piece_, spare_, 1, 0, -x);
                cut(piece_, spare_, -1, 0, x + PORT_AUTOMAP_CELL);
                fill(piece_);
            }
        }
    }

    // a rim lights up only near the level looked at
    bool lit(const ChartRim &rim) const {
        return away(rim.p[0].y) < 1 || away(rim.p[1].y) < 1 || away(rim.p[2].y) < 1;
    }

    void rim(const ChartRim &rim) {
        const int first = static_cast<int>(mesh_.vertices.size());
        const float mx = (rim.p[0].x + rim.p[1].x + rim.p[2].x) / 3, mz = (rim.p[0].z + rim.p[1].z + rim.p[2].z) / 3;
        float most = 0;
        for (int k = 0; k < 3; k++) {
            const ChartPoint &p = rim.p[k];
            const float level = 1 - away(p.y);
            const float alpha = rim.strength[k] * level * seen_from(mx, mz, p.x, p.z, p.y) * look_.opacity;
            most = std::max(most, alpha);
            mesh_.vertices.push_back(vertex(px(p.x), py(p.z), rgb(WALLED), alpha));
        }
        if (most <= 0.004f) {
            mesh_.vertices.resize(static_cast<size_t>(first));
            return;
        }
        mesh_.indices.insert(mesh_.indices.end(), {first, first + 1, first + 2});
    }

    void line(const ChartLine &line) {
        float sa = 0, sb = 0;
        if (area_.chart->breakables.empty()) {
            sa = seen(line.a.x, line.a.z, line.a.y), sb = seen(line.b.x, line.b.z, line.b.y);
        } else {
            // from just beside it, on its floor's side, or on either when it stands on the floor
            const float dx = line.b.x - line.a.x, dz = line.b.z - line.a.z, length = std::max(std::hypot(dx, dz), 1e-3f);
            const bool inner = line.nx == 0 && line.nz == 0;
            const float nx = inner ? dz / length : -line.nx, nz = inner ? -dx / length : -line.nz;
            const float mx = (line.a.x + line.b.x) / 2, mz = (line.a.z + line.b.z) / 2;
            for (float side : {4.0f, inner ? -4.0f : 4.0f}) {
                const float ox = nx * side, oz = nz * side;
                sa = std::max(sa, seen_from(mx + ox, mz + oz, line.a.x + ox, line.a.z + oz, line.a.y));
                sb = std::max(sb, seen_from(mx + ox, mz + oz, line.b.x + ox, line.b.z + oz, line.b.y));
            }
        }
        if (sa + sb <= 0.01f) {
            return;
        }
        if (!line.wall && continued(line)) {
            return;
        }
        const float dim = (1 - 0.72f * away((line.a.y + line.b.y) / 2)) * (line.wall ? 1.0f : 0.6f) * look_.opacity;
        sa *= dim, sb *= dim;
        mesh_.line(px(line.a.x), py(line.a.z), px(line.b.x), py(line.b.z), line.wall ? look_.line : look_.line * 0.8f,
                   (EDGE & 0xffffff00u) | byte(sa * 255), (EDGE & 0xffffff00u) | byte(sb * 255));
    }

  private:
    static int cell(float d) { return static_cast<int>(std::floor(d / PORT_AUTOMAP_CELL)); }
    float px(float x) const { return map_right(x + area_.x - look_.x) * look_.pixels_per_unit; }
    float py(float z) const { return (z + area_.z - look_.z) * look_.pixels_per_unit; }
    // 0 on the player's level, 1 on another
    float away(float y) const { return smooth(LEVEL, OTHER, std::fabs(y + area_.y - look_.floor_y)); }

    // the floor goes on in another area that is drawn
    bool continued(const ChartLine &line) const {
        const float x = (line.a.x + line.b.x) / 2 + line.nx * 20 + area_.x;
        const float z = (line.a.z + line.b.z) / 2 + line.nz * 20 + area_.z;
        const float y = (line.a.y + line.b.y) / 2 + area_.y;
        for (const ChartArea &other : all_) {
            if (other.chart != area_.chart && other.chart->floor_at(x - other.x, z - other.z, y - other.y, SAME_HEIGHT) &&
                (look_.reveal || chart_seen(*other.plan, x - other.x, z - other.z, y - other.y, other.chart->breakables) > 0.3f)) {
                return true;
            }
        }
        return false;
    }

    void fill(const Polygon &shape) {
        if (shape.size() < 3) {
            return;
        }
        const int first = static_cast<int>(mesh_.vertices.size());
        float most = 0, mx = 0, mz = 0;
        for (const Corner &c : shape) {
            mx += c.x / static_cast<float>(shape.size()), mz += c.z / static_cast<float>(shape.size());
        }
        for (const Corner &c : shape) {
            const float dy = c.y + area_.y - look_.floor_y;
            const Rgb colour = mix(rgb(FLOOR), rgb(dy < 0 ? ABOVE : BELOW), away(c.y));
            const float alpha = seen_from(mx, mz, c.x, c.z, c.y) * look_.opacity;
            most = std::max(most, alpha);
            mesh_.vertices.push_back(vertex(px(c.x), py(c.z), colour, alpha));
        }
        if (most <= 0.004f) {
            mesh_.vertices.resize(static_cast<size_t>(first));
            return;
        }
        for (int i = 2; i < static_cast<int>(shape.size()); i++) {
            mesh_.indices.insert(mesh_.indices.end(), {first, first + i - 1, first + i});
        }
    }

    const ChartArea &area_;
    std::span<const ChartArea> all_;
    const ChartLook &look_;
    ChartMesh &mesh_;
    Polygon shape_, row_, piece_, spare_;
};

} // namespace

float chart_shows(const ChartArea &area, float x, float z, float y) {
    float stretch = 0;
    for (const ChartPoint &o : area.openings) {
        if (std::fabs(y - o.y) < STRETCH_HEIGHT) {
            stretch = std::max(stretch, 1 - smooth(STRETCH_REACH * 0.4f, STRETCH_REACH, std::hypot(x - o.x, z - o.z)));
        }
    }
    return area.whole + (1 - area.whole) * stretch * STRETCH_STRENGTH;
}

void chart_mesh(std::span<const ChartArea> areas, const ChartLook &look, ChartMesh &mesh) {
    struct Item {
        uint32_t index;
        uint8_t kind; // 0 floor, 1 rim, 2 line
        uint8_t area;
    };
    std::array<std::vector<Item>, BUCKETS> items[3];
    std::vector<Painter> painters;
    painters.reserve(areas.size());
    bool fine = look.pixels_per_unit >= FINE_FROM;
    mesh.clear();
    for (const ChartArea &area : areas) {
        painters.emplace_back(area, areas, look, mesh);
    }
    if (look.reveal) { // (the whole game in one view)
        size_t rims = 0;
        for (size_t n = 0; n < areas.size(); n++) {
            const AreaChart &chart = *areas[n].chart;
            rims += painters[n].near(chart.x_min, chart.x_max, chart.z_min, chart.z_max) ? chart.rims.size() : 0;
        }
        fine = fine && rims <= FINE_MOST;
    }
    for (size_t n = std::min<size_t>(areas.size(), 255); n-- > 0;) { // (the first area last: on top)
        const ChartArea &area = areas[n];
        const AreaChart &chart = *area.chart;
        const Painter &painter = painters[n];
        if (area.plan == nullptr || area.plan->layers == nullptr ||
            !painter.near(chart.x_min, chart.x_max, chart.z_min, chart.z_max)) {
            continue;
        }
        // A floor goes by its farthest corner, a rim or a line by its nearest and one step nearer still, so that no
        // floor it stands on is drawn after it
        const auto add = [&](size_t index, int kind, std::initializer_list<float> heights) {
            if (look.levels_apart > 0 && n != 0 && std::all_of(heights.begin(), heights.end(), [&](float y) {
                    return std::fabs(y + area.y - look.floor_y) > look.levels_apart;
                })) {
                return;
            }
            int step = kind == 0 ? 0 : BUCKETS;
            for (float y : heights) {
                const int at = Painter::bucket(y + area.y, look.floor_y);
                step = kind == 0 ? std::max(step, at) : std::min(step, at);
            }
            step = kind == 0 ? step : std::max(step - 1, 0);
            items[kind][static_cast<size_t>(step)].push_back(
                {static_cast<uint32_t>(index), static_cast<uint8_t>(kind), static_cast<uint8_t>(n)});
        };
        for (size_t i = 0; i < chart.triangles.size(); i++) {
            const PortAutomapTriangle &t = chart.triangles[i];
            if (t.floor && painter.near(std::min({t.p[0][0], t.p[1][0], t.p[2][0]}),
                                        std::max({t.p[0][0], t.p[1][0], t.p[2][0]}),
                                        std::min({t.p[0][2], t.p[1][2], t.p[2][2]}),
                                        std::max({t.p[0][2], t.p[1][2], t.p[2][2]}))) {
                add(i, 0, {t.p[0][1], t.p[1][1], t.p[2][1]});
            }
        }
        const std::vector<ChartRim> &rims = fine ? chart.rims : chart.coarse_rims;
        for (size_t i = 0; i < rims.size(); i++) {
            const ChartRim &r = rims[i];
            if (painter.lit(r) &&
                painter.near(std::min({r.p[0].x, r.p[1].x, r.p[2].x}), std::max({r.p[0].x, r.p[1].x, r.p[2].x}),
                             std::min({r.p[0].z, r.p[1].z, r.p[2].z}), std::max({r.p[0].z, r.p[1].z, r.p[2].z}))) {
                add(i, 1, {r.p[0].y, r.p[1].y, r.p[2].y});
            }
        }
        for (size_t i = 0; i < chart.lines.size(); i++) {
            const ChartLine &l = chart.lines[i];
            if (painter.near(std::min(l.a.x, l.b.x), std::max(l.a.x, l.b.x), std::min(l.a.z, l.b.z),
                             std::max(l.a.z, l.b.z))) {
                add(i, 2, {l.a.y, l.b.y});
            }
        }
    }
    for (size_t b = BUCKETS; b-- > 0;) {
        for (auto &kind : items) {
            for (const Item &item : kind[b]) {
                Painter &painter = painters[item.area];
                const AreaChart &chart = *areas[item.area].chart;
                if (item.kind == 0) {
                    painter.floor(chart.triangles[item.index]);
                } else if (item.kind == 1) {
                    painter.rim((fine ? chart.rims : chart.coarse_rims)[item.index]);
                } else {
                    painter.line(chart.lines[item.index]);
                }
            }
        }
    }
}

} // namespace ui
