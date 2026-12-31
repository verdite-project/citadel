#include "scn_ui_motion.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <unordered_map>

#include "port/ui_record.h"
#include "scn_scene.h"

namespace scn {
namespace {

constexpr float max_move_px = 128.0f;
// Neighbours in a line of text or a list row move alike to within this, or this part of the way they move: the menus'
// rings turn and their lists run along a curve, so the pieces on them go by somewhat different ways
constexpr float together_px = 2.0f;
constexpr float together_part = 0.5f;
constexpr float carried_px = 100.0f;  // how near a piece carries a new one along
constexpr size_t most_cells = size_t(1) << 21; // the alignment's table: past it the two frames are not aligned

bool valid(const UiInstance &ui, std::span<const Vertex> vertices) {
    return (ui.count == 3 || ui.count == 6) && ui.first <= vertices.size() && ui.count <= vertices.size() - ui.first;
}

std::span<const Vertex> corners(const UiInstance &ui, std::span<const Vertex> vertices) {
    return vertices.subspan(ui.first, ui.count);
}

// One frame's pieces, each with the key its counterpart must share
struct Pieces {
    std::span<const UiInstance> instances;
    std::span<const Vertex> vertices;
    std::vector<uint64_t> keys;
    std::unordered_map<uint64_t, uint32_t> uses; // of each key
    // the valid instances, in drawing order. A name used twice says no more than the picture: with the unnamed
    std::vector<uint32_t> named, unnamed;

    Pieces(std::span<const UiInstance> all, std::span<const Vertex> points)
        : instances(all), vertices(points), keys(all.size()) {
        for (uint32_t i = 0; i < all.size(); ++i) {
            if (!valid(all[i], points)) {
                continue;
            }
            keys[i] = key(all[i]);
            ++uses[keys[i]];
        }
        for (uint32_t i = 0; i < all.size(); ++i) {
            if (valid(all[i], points)) {
                (all[i].identity != 0 && unique(i) ? named : unnamed).push_back(i);
            }
        }
    }

    bool unique(uint32_t i) const { return uses.at(keys[i]) == 1; }

private:
    uint64_t key(const UiInstance &ui) const {
        uint64_t hash = 0xcbf29ce484222325ull;
        auto mix = [&hash](uint64_t value) {
            hash = (hash ^ value) * 0x9e3779b97f4a7c15ull;
            hash ^= hash >> 32;
        };
        mix(ui.identity);
        mix(ui.texture);
        mix(uint64_t(ui.variant) << 32 | ui.count);
        for (const Vertex &v : corners(ui, vertices)) {
            mix(uint64_t(std::bit_cast<uint32_t>(v.s)) << 32 | std::bit_cast<uint32_t>(v.t));
        }
        return hash;
    }
};

// The same picture (whatever the hash says), no corner further than a piece moves in a frame
bool same_piece(const Pieces &before, const Pieces &current, UiPair pair) {
    const UiInstance &a = before.instances[pair.before], &b = current.instances[pair.current];
    if (a.identity != b.identity || a.texture != b.texture || a.variant != b.variant || a.count != b.count) {
        return false;
    }
    const auto from = corners(a, before.vertices), to = corners(b, current.vertices);
    return std::equal(from.begin(), from.end(), to.begin(), [](const Vertex &p, const Vertex &q) {
        const float x = p.x - q.x, y = p.y - q.y;
        return x * x + y * y <= max_move_px * max_move_px && p.s == q.s && p.t == q.t && p.q == q.q;
    });
}

void pair_named(const Pieces &before, const Pieces &current, std::vector<UiPair> &out) {
    std::unordered_map<uint64_t, uint32_t> index;
    for (uint32_t i : before.named) {
        index.emplace(before.keys[i], i);
    }
    for (uint32_t i : current.named) {
        const auto match = index.find(current.keys[i]);
        if (match != index.end() && same_piece(before, current, {match->second, i})) {
            out.push_back({match->second, i});
        }
    }
}

struct Move {
    float x, y;
    float length() const { return std::hypot(x, y); }
    float apart(Move other) const { return std::hypot(x - other.x, y - other.y); }
};

Move move_of(const Pieces &before, const Pieces &current, UiPair pair) {
    const Vertex &from = before.vertices[before.instances[pair.before].first];
    const Vertex &to = current.vertices[current.instances[pair.current].first];
    return {to.x - from.x, to.y - from.y};
}

// The unnamed pieces of two frames laid along each other in drawing order: most pieces matched, and of those ways the
// one in the longest runs that move together, then the one with the least movement. A row scrolled in at one end of a
// list, or out at the other, so leaves the rows between matched to themselves.
class Alignment {
public:
    Alignment(const Pieces &before, const Pieces &current) : before_(before), current_(current) {}

    // Pairs of positions in the unnamed lists, in order
    std::vector<UiPair> pairs() {
        size_t start = 0, a_end = before_.unnamed.size(), b_end = current_.unnamed.size();
        const size_t a_size = a_end;
        // what is drawn first and last without having moved (most of a menu, most of the time) needs no search
        for (; start < a_end && start < b_end && still(start, start); ++start) {
            add(start, start);
        }
        while (a_end > start && b_end > start && still(a_end - 1, b_end - 1)) {
            --a_end;
            --b_end;
        }
        search(start, a_end - start, b_end - start);
        for (size_t k = 0; a_end + k < a_size; ++k) {
            add(a_end + k, b_end + k);
        }
        return std::move(out_);
    }

private:
    // The score: a match first of all, then going on from the last match the way it moved, then nearness
    static constexpr uint32_t matched = 8000, run_on = 2400, apart_a_px = 8;
    struct Best {
        uint32_t apart, joined; // from here on, the pieces before not matched to each other, or matched
    };

    const Pieces &before_, &current_;
    std::vector<UiPair> out_;

    void add(size_t i, size_t j) { out_.push_back({static_cast<uint32_t>(i), static_cast<uint32_t>(j)}); }
    bool alike(size_t i, size_t j) const {
        return before_.keys[before_.unnamed[i]] == current_.keys[current_.unnamed[j]];
    }
    Move move(size_t i, size_t j) const {
        return move_of(before_, current_, {before_.unnamed[i], current_.unnamed[j]});
    }
    bool still(size_t i, size_t j) const { return alike(i, j) && move(i, j).length() == 0.0f; }

    uint32_t match_score(size_t i, size_t j) const { // (0: no match)
        const float far = alike(i, j) ? move(i, j).length() : max_move_px + 1;
        return far <= max_move_px ? matched - static_cast<uint32_t>(far) : 0;
    }
    uint32_t run_score(size_t i, size_t j) const { // (for the pieces before matched to each other)
        if (i == 0 || j == 0) {
            return 0;
        }
        const float apart = move(i, j).apart(move(i - 1, j - 1)) * apart_a_px;
        return apart < run_on ? run_on - static_cast<uint32_t>(apart) : 0;
    }

    void search(size_t start, size_t rows, size_t columns) {
        const size_t stride = columns + 1;
        if (rows == 0 || columns == 0 || stride > most_cells / (rows + 1)) {
            return;
        }
        std::vector<Best> best((rows + 1) * stride);
        auto at = [&](size_t i, size_t j) -> Best & { return best[i * stride + j]; };
        for (size_t i = rows; i-- > 0;) {
            for (size_t j = columns; j-- > 0;) {
                const uint32_t skip = std::max(at(i + 1, j).apart, at(i, j + 1).apart);
                const uint32_t score = match_score(start + i, start + j);
                if (score == 0) {
                    at(i, j) = {skip, skip};
                    continue;
                }
                const uint32_t match = score + at(i + 1, j + 1).joined;
                at(i, j) = {std::max(skip, match), std::max(skip, match + run_score(start + i, start + j))};
            }
        }
        bool joined = false;
        for (size_t i = 0, j = 0; i < rows && j < columns;) {
            const uint32_t skip = std::max(at(i + 1, j).apart, at(i, j + 1).apart);
            const uint32_t score = match_score(start + i, start + j);
            const uint32_t run = joined && score != 0 ? run_score(start + i, start + j) : 0;
            joined = score != 0 && score + run + at(i + 1, j + 1).joined >= skip;
            if (joined) {
                add(start + i++, start + j++);
            } else if (at(i + 1, j).apart >= at(i, j + 1).apart) {
                ++i;
            } else {
                ++j;
            }
        }
    }
};

// A letter is drawn many times over, so an aligned pair may still be two different letters alike. It is believed where
// it has not moved, the piece drawn just before or after moved with it, or its picture is the only one and it is still
// drawn next to the same piece (a cursor; a letter that a new word happens to share with the old is not).
void pair_unnamed(const Pieces &before, const Pieces &current, std::vector<UiPair> &out) {
    const std::vector<UiPair> aligned = Alignment(before, current).pairs();
    auto instances = [&](size_t k) {
        return UiPair{before.unnamed[aligned[k].before], current.unnamed[aligned[k].current]};
    };
    auto adjoin = [&](size_t next) { // aligned[next - 1] and aligned[next], drawn one after the other in both
        return next > 0 && next < aligned.size() && aligned[next].before == aligned[next - 1].before + 1 &&
               aligned[next].current == aligned[next - 1].current + 1;
    };
    auto moved_together = [&](size_t next) { // (likewise)
        const Move m = move_of(before, current, instances(next - 1)), n = move_of(before, current, instances(next));
        return m.apart(n) <= std::max(together_px, together_part * std::max(m.length(), n.length()));
    };
    for (size_t k = 0; k < aligned.size(); ++k) {
        const UiPair pair = instances(k);
        if (!same_piece(before, current, pair)) {
            continue;
        }
        const bool still = move_of(before, current, pair).length() == 0.0f;
        const bool alone = before.unnamed.size() == 1 && current.unnamed.size() == 1;
        const bool only = before.unique(pair.before) && current.unique(pair.current);
        if (still || alone || (only && (adjoin(k) || adjoin(k + 1))) || (adjoin(k) && moved_together(k)) ||
            (adjoin(k + 1) && moved_together(k + 1))) {
            out.push_back(pair);
        }
    }
}

// The pieces not paired. Those drawn one after another came in together (a row's plates, its text) and go one way, as the
// paired piece nearest any of them moved: one of their own list where it has any, and whatever is by them where not.
std::vector<UiCarried> carry(const Pieces &before, const Pieces &current, std::span<const UiPair> pairs) {
    const uint32_t count = static_cast<uint32_t>(current.instances.size());
    std::vector<bool> paired(count);
    for (const UiPair &pair : pairs) {
        paired[pair.current] = true;
    }
    auto list_of = [&](uint32_t i) { return port_ui_list_of(current.instances[i].identity); };
    auto is_new = [&](uint32_t i) { return !paired[i] && valid(current.instances[i], current.vertices); };
    auto apart_px = [&](uint32_t i, uint32_t j) {
        const Vertex &a = current.vertices[current.instances[i].first], &b = current.vertices[current.instances[j].first];
        return Move{a.x - b.x, a.y - b.y}.length();
    };
    std::vector<UiCarried> out;
    for (uint32_t first = 0, end = 0; first < count; first = end) {
        end = first + 1;
        if (!is_new(first)) {
            continue;
        }
        const uint32_t list = list_of(first);
        while (end < count && is_new(end) && list_of(end) == list) {
            ++end;
        }
        const bool listed = list != PORT_UI_LIST_NONE && std::ranges::any_of(pairs, [&](const UiPair &pair) {
            return list_of(pair.current) == list;
        });
        float nearest = listed ? std::numeric_limits<float>::max() : carried_px;
        Move move{};
        for (const UiPair &pair : pairs) {
            if (listed && list_of(pair.current) != list) {
                continue;
            }
            for (uint32_t i = first; i < end; ++i) {
                if (const float far = apart_px(i, pair.current); far < nearest) {
                    nearest = far;
                    move = move_of(before, current, pair);
                }
            }
        }
        for (uint32_t i = first; i < end && move.length() != 0.0f; ++i) {
            out.push_back({i, move.x, move.y});
        }
    }
    return out;
}

uint32_t blend(uint32_t from, uint32_t to, float t) {
    uint32_t out = 0;
    for (uint32_t shift = 0; shift < 32; shift += 8) {
        const float a = static_cast<float>((from >> shift) & 0xFFu), b = static_cast<float>((to >> shift) & 0xFFu);
        out |= static_cast<uint32_t>(std::lerp(a, b, t) + 0.5f) << shift;
    }
    return out;
}

} // namespace

FrameUi keep_ui_motion(std::span<const UiInstance> instances, std::span<const Vertex> vertices) {
    FrameUi frame;
    frame.instances.reserve(instances.size());
    for (UiInstance ui : instances) {
        if (valid(ui, vertices)) {
            const auto points = corners(ui, vertices);
            ui.first = static_cast<uint32_t>(frame.vertices.size());
            frame.instances.push_back(ui);
            frame.vertices.insert(frame.vertices.end(), points.begin(), points.end());
        }
    }
    return frame;
}

UiMotion find_ui_motion(const FrameUi &before, std::span<const UiInstance> instances,
                        std::span<const Vertex> vertices) {
    UiMotion motion;
    if (before.instances.empty() || instances.empty()) {
        return motion;
    }
    const Pieces a(before.instances, before.vertices), b(instances, vertices);
    pair_named(a, b, motion.pairs);
    pair_unnamed(a, b, motion.pairs);
    motion.carried = carry(a, b, motion.pairs);
    return motion;
}

uint32_t apply_ui_motion(const FrameUi &before, const UiMotion &motion, std::span<const UiInstance> instances,
                         std::span<Vertex> vertices, float t) {
    if (!(t >= 0.0f && t < 1.0f)) {
        return 0;
    }
    uint32_t moved = static_cast<uint32_t>(motion.carried.size());
    for (const UiCarried &piece : motion.carried) {
        for (Vertex &v : vertices.subspan(instances[piece.current].first, instances[piece.current].count)) {
            v.x -= piece.x * (1.0f - t);
            v.y -= piece.y * (1.0f - t);
        }
    }
    for (const UiPair &pair : motion.pairs) {
        const auto from = corners(before.instances[pair.before], before.vertices);
        const auto to = vertices.subspan(instances[pair.current].first, instances[pair.current].count);
        bool changed = false;
        for (size_t i = 0; i < to.size(); ++i) {
            const Vertex &a = from[i];
            Vertex &b = to[i];
            changed |= a.x != b.x || a.y != b.y || a.rgba != b.rgba;
            b.x = std::lerp(a.x, b.x, t);
            b.y = std::lerp(a.y, b.y, t);
            b.rgba = blend(a.rgba, b.rgba, t);
        }
        moved += changed;
    }
    return moved;
}

} // namespace scn
