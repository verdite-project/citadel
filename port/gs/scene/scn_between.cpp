// Pictures between game frames: each mesh batch found in the frame before and moved (scn_between.h)
#include "scn_between.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <unordered_map>

namespace scn {
namespace {

// A 4x4 matrix in doubles, column after column as the scene keeps them: m[at(column, row)]
using Matrix = std::array<double, 16>;

constexpr size_t at(size_t column, size_t row) {
    return column * 4 + row;
}

Matrix widen(const float m[16]) {
    Matrix out;
    for (size_t i = 0; i < 16; i++) {
        out[i] = m[i];
    }
    return out;
}

Matrix multiply(const Matrix &a, const Matrix &b) {
    Matrix out{};
    for (size_t column = 0; column < 4; column++) {
        for (size_t row = 0; row < 4; row++) {
            double sum = 0.0;
            for (size_t k = 0; k < 4; k++) {
                sum += a[at(k, row)] * b[at(column, k)];
            }
            out[at(column, row)] = sum;
        }
    }
    return out;
}

// The inverse by Gauss-Jordan elimination with partial pivoting; false when m has none (a pivot under 1e-12 of the
// largest entry)
bool invert(const Matrix &m, Matrix &out) {
    double a[4][8];
    double largest = 0.0;

    for (size_t row = 0; row < 4; row++) {
        for (size_t column = 0; column < 4; column++) {
            a[row][column] = m[at(column, row)];
            a[row][column + 4] = row == column ? 1.0 : 0.0;
            largest = std::max(largest, std::fabs(a[row][column]));
        }
    }
    if (largest == 0.0) {
        return false;
    }
    for (size_t column = 0; column < 4; column++) {
        size_t pivot = column;
        for (size_t row = column + 1; row < 4; row++) {
            if (std::fabs(a[row][column]) > std::fabs(a[pivot][column])) {
                pivot = row;
            }
        }
        if (std::fabs(a[pivot][column]) < largest * 1e-12) {
            return false;
        }
        for (size_t k = 0; k < 8; k++) {
            std::swap(a[column][k], a[pivot][k]);
        }
        double scale = 1.0 / a[column][column];
        for (size_t k = 0; k < 8; k++) {
            a[column][k] *= scale;
        }
        for (size_t row = 0; row < 4; row++) {
            if (row == column || a[row][column] == 0.0) {
                continue;
            }
            double f = a[row][column];
            for (size_t k = 0; k < 8; k++) {
                a[row][k] -= f * a[column][k];
            }
        }
    }
    for (size_t row = 0; row < 4; row++) {
        for (size_t column = 0; column < 4; column++) {
            out[at(column, row)] = a[row][column + 4];
        }
    }
    return true;
}

struct ScreenPlace {
    double x, y; // GS pixels
};

// Where the matrices put the batch's origin on the screen; none when it is out of view (outside the clip volume: near
// the eye's plane it is no measure, the divide by a small w throws it far)
std::optional<ScreenPlace> origin_on_screen(const MeshMatrices &m) {
    double cw = m.clip[15];
    if (!(cw > 0.0) || std::fabs(m.clip[12]) > cw || std::fabs(m.clip[13]) > cw || std::fabs(m.clip[14]) > cw ||
        !(m.screen[15] > 0.0f)) {
        return std::nullopt;
    }
    double w = m.screen[15];
    return ScreenPlace{m.screen[12] / w, m.screen[13] / w};
}

// How far the batch's origin is from the eye (in the batch's own units: the world's, for a batch not scaled); none when
// the matrix cannot say. A turn of the camera leaves it as it is, so between two game frames it changes only by how
// far the camera and the batch moved. Clip space is a projection P times a rigid move A (rows a0, a1, a2, translation
// t): its w row is c a2, its x row kx a0 + px a2 (y alike), so the x row less its part along the w row is kx a0, and
// t = ((x - px w / c) / kx, (y - py w / c) / ky, w / c), each row's length taken out.
std::optional<double> eye_distance(const MeshMatrices &m) {
    auto row = [&](size_t r) { return std::array<double, 3>{m.clip[at(0, r)], m.clip[at(1, r)], m.clip[at(2, r)]}; };
    auto dot = [](const std::array<double, 3> &a, const std::array<double, 3> &b) {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    };
    const std::array<double, 3> w_row = row(3);
    const double w_length2 = dot(w_row, w_row);
    if (!(w_length2 > 0.0)) {
        return std::nullopt;
    }
    const double w = m.clip[at(3, 3)];
    double sum = w * w / w_length2;
    for (size_t r = 0; r < 2; r++) {
        std::array<double, 3> own = row(r);
        const double along = dot(own, w_row) / w_length2;
        for (size_t k = 0; k < 3; k++) {
            own[k] -= along * w_row[k];
        }
        const double length2 = dot(own, own);
        if (!(length2 > 0.0)) {
            return std::nullopt;
        }
        const double across = m.clip[at(3, r)] - along * w;
        sum += across * across / length2;
    }
    return std::sqrt(sum);
}

// How far two clip matrices are apart: the sum of their entries' differences
double distance(const float a[16], const float b[16]) {
    double sum = 0.0;
    for (int i = 0; i < 16; i++) {
        sum += std::fabs(static_cast<double>(a[i]) - static_cast<double>(b[i]));
    }
    return sum;
}

uint32_t first_used(uint32_t used) {
    for (uint32_t k = 0; k < 4; k++) {
        if (used & (1u << k)) {
            return k;
        }
    }
    return 0;
}

// Whether any matrix the batch uses jumped from a's to b's
bool batch_cut(const FrameMeshes &before, const MeshInstance &a, const Scene &frame, const MeshInstance &b) {
    for (uint32_t k = 0; k < 4; k++) {
        if ((b.used & (1u << k)) &&
            is_cut(before.matrices[a.matrices + k], frame.mesh_matrices[b.matrices + k])) {
            return true;
        }
    }
    return false;
}

} // namespace

void matrix_between(const float a[16], const float b[16], float t, float out[16]) {
    for (int i = 0; i < 16; i++) {
        out[i] = a[i] + (b[i] - a[i]) * t;
    }
}

bool is_cut(const MeshMatrices &a, const MeshMatrices &b) {
    Matrix inverse;
    if (!invert(widen(a.clip), inverse)) {
        return true;
    }
    // clip(b) clip(a)^-1 is the projection's view of the batch's rigid move: its trace is a rigid move's, 2 + 2 cos
    Matrix move = multiply(widen(b.clip), inverse);
    double trace = move[0] + move[5] + move[10] + move[15];
    double turn = std::acos(std::clamp((trace - 2.0) / 2.0, -1.0, 1.0));
    if (!(turn <= between_max_turn)) {
        return true;
    }
    std::optional<double> far_a = eye_distance(a), far_b = eye_distance(b);
    if (far_a && far_b && std::fabs(*far_b - *far_a) > between_max_approach) {
        return true;
    }
    std::optional<ScreenPlace> from = origin_on_screen(a), to = origin_on_screen(b);
    return from && to && std::hypot(to->x - from->x, to->y - from->y) > between_max_move_pixels;
}

std::vector<MeshMatrices> matrices_between(const FrameMeshes &before, const Scene &frame, float t,
                                           BetweenCount &count) {
    std::vector<MeshMatrices> out = frame.mesh_matrices;
    std::unordered_multimap<uint64_t, size_t> by_shape; // the frame before's batches by their shape
    by_shape.reserve(before.instances.size());
    for (size_t i = 0; i < before.instances.size(); i++) {
        const MeshInstance &a = before.instances[i];
        if (a.matrices + 4 <= before.matrices.size()) {
            by_shape.emplace(a.shape, i);
        }
    }
    // Where a shape is drawn more than once (the same pillar along a corridor), the nearest pairs are taken first, over
    // all of the frame's batches of that shape, not each batch in its drawing order the nearest left: one come into
    // view would take another's and leave it to pair with a third elsewhere, moved half way to it, gone from its place
    // for that picture
    struct Candidate {
        double distance;
        size_t frame_index, before_index;
    };
    std::vector<Candidate> candidates;
    for (size_t j = 0; j < frame.mesh_instances.size(); j++) {
        const MeshInstance &b = frame.mesh_instances[j];
        if (b.matrices + 4 > frame.mesh_matrices.size() || b.used == 0) {
            continue;
        }
        const uint32_t k0 = first_used(b.used);
        auto [first, last] = by_shape.equal_range(b.shape);
        for (auto it = first; it != last; ++it) {
            const MeshInstance &a = before.instances[it->second];
            candidates.push_back(
                {distance(before.matrices[a.matrices + k0].clip, frame.mesh_matrices[b.matrices + k0].clip), j,
                 it->second});
        }
    }
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const Candidate &x, const Candidate &y) { return x.distance < y.distance; });
    constexpr size_t none = std::numeric_limits<size_t>::max();
    std::vector<size_t> partner(frame.mesh_instances.size(), none);
    std::vector<bool> taken(before.instances.size(), false);
    for (const Candidate &c : candidates) {
        if (partner[c.frame_index] == none && !taken[c.before_index]) {
            partner[c.frame_index] = c.before_index;
            taken[c.before_index] = true;
        }
    }
    for (size_t j = 0; j < frame.mesh_instances.size(); j++) {
        const MeshInstance &b = frame.mesh_instances[j];
        if (b.matrices + 4 > frame.mesh_matrices.size() || b.used == 0) {
            continue;
        }
        if (partner[j] == none) {
            count.unpaired++;
            continue;
        }
        const MeshInstance &a = before.instances[partner[j]];
        if (batch_cut(before, a, frame, b)) {
            count.cut++;
            continue;
        }
        for (uint32_t k = 0; k < 4; k++) {
            if (!(b.used & (1u << k))) {
                continue;
            }
            const MeshMatrices &from = before.matrices[a.matrices + k];
            MeshMatrices &to = out[b.matrices + k];
            const MeshMatrices &at_frame = frame.mesh_matrices[b.matrices + k];
            matrix_between(from.screen, at_frame.screen, t, to.screen);
            matrix_between(from.clip, at_frame.clip, t, to.clip);
        }
        count.moved++;
    }
    return out;
}

namespace {

// m times c (libvu0's layout, m[row * 4 + col]: a point is p m, then c)
void times(float m[16], const float c[4][4]) {
    float out[16];
    for (int row = 0; row < 4; row++) {
        for (int col = 0; col < 4; col++) {
            double sum = 0;
            for (int k = 0; k < 4; k++) {
                sum += static_cast<double>(m[row * 4 + k]) * c[k][col];
            }
            out[row * 4 + col] = static_cast<float>(sum);
        }
    }
    std::memcpy(m, out, sizeof(out));
}

} // namespace

LeadCount turn_ahead(std::vector<MeshMatrices> &matrices, const MouseLeadFrame &frame, MouseTurn ahead) {
    LeadCount count;
    float screen_turn[2][4][4], clip_turn[2][4][4];
    bool can[2];
    for (int which = 0; which < 2; which++) {
        can[which] = mouse_lead_clip_turn(frame.view_screen[which], frame.view, ahead, screen_turn[which]) != 0 &&
                     mouse_lead_clip_turn(frame.view_clip[which], frame.view, ahead, clip_turn[which]) != 0;
    }
    for (MeshMatrices &m : matrices) {
        if (std::all_of(std::begin(m.screen), std::end(m.screen), [](float f) { return f == 0.0f; })) {
            continue; // (a slot no vertex uses)
        }
        if (m.flags & mesh_view_fixed) {
            count.view_fixed++;
            continue;
        }
        int which = mouse_lead_projection_of(&frame, m.screen, m.clip_test != 0 ? m.clip : nullptr);
        if (which < 0 || !can[which]) {
            count.other++;
            continue;
        }
        times(m.screen, screen_turn[which]);
        times(m.clip, clip_turn[which]);
        m.flags |= mesh_turned;
        count.turned++;
    }
    return count;
}

bool turn_points(std::span<std::array<float, 4>> points, const MouseLeadFrame &frame, MouseTurn ahead,
                 const float offset[2]) {
    float c[4][4];
    if (mouse_lead_clip_turn(frame.view_screen[0], frame.view, ahead, c) == 0) {
        return false;
    }
    for (auto &p : points) {
        const double from[4] = {p[0] + static_cast<double>(offset[0]) * p[3], p[1] + static_cast<double>(offset[1]) * p[3],
                                p[2], p[3]};
        double out[4];
        for (int col = 0; col < 4; col++) {
            out[col] = from[0] * c[0][col] + from[1] * c[1][col] + from[2] * c[2][col] + from[3] * c[3][col];
        }
        p = {static_cast<float>(out[0] - offset[0] * out[3]), static_cast<float>(out[1] - offset[1] * out[3]),
             static_cast<float>(out[2]), static_cast<float>(out[3])};
    }
    return true;
}

bool turn_screen_points(std::span<Vertex> points, const MouseLeadFrame &frame, MouseTurn ahead, const float offset[2],
                        PointTexture texture) {
    float c[4][4];
    if (mouse_lead_clip_turn(frame.view_screen[0], frame.view, ahead, c) == 0) {
        return false;
    }
    // (x, y, z, 1) is the point's place through view_screen up to its w: times C, the turned place up to its own
    // (out's w: the turned point's w over the frame's, which S T Q, divided by the frame's, are divided by too)
    for (size_t first = 0; first + 3 <= points.size(); first += 3) {
        bool behind = false;
        Vertex turned[3];
        for (int k = 0; k < 3; k++) {
            const Vertex &v = points[first + k];
            const double p[4] = {static_cast<double>(v.x) + offset[0], static_cast<double>(v.y) + offset[1],
                                 static_cast<double>(v.z), 1.0};
            double out[4];
            for (int col = 0; col < 4; col++) {
                out[col] = p[0] * c[0][col] + p[1] * c[1][col] + p[2] * c[2][col] + p[3] * c[3][col];
            }
            behind = behind || !(out[3] > 0);
            turned[k] = v;
            turned[k].x = static_cast<float>(out[0] / out[3] - offset[0]);
            turned[k].y = static_cast<float>(out[1] / out[3] - offset[1]);
            turned[k].z = static_cast<float>(out[2] / out[3]);
            if (texture == PointTexture::perspective) {
                turned[k].s = static_cast<float>(v.s / out[3]);
                turned[k].t = static_cast<float>(v.t / out[3]);
                turned[k].q = static_cast<float>(v.q / out[3]);
            }
        }
        const Vertex left_out = points[first]; // (a point where the triangle was: no area, and a finite place)
        for (int k = 0; k < 3; k++) {
            // a triangle with a corner turned behind the eye is out of the turned view's sight: left out
            points[first + k] = behind ? left_out : turned[k];
        }
    }
    return true;
}

MeshInstance mesh_instance(std::span<const PortGsMeshVertex> vertices, uint32_t matrices) {
    // FNV-1a over 32-bit words: the position's bits and the matrix index of each vertex
    uint64_t h = 0xCBF29CE484222325ull;
    uint32_t used = 0;

    for (const PortGsMeshVertex &v : vertices) {
        uint32_t words[4];
        std::memcpy(&words[0], &v.x, 4);
        std::memcpy(&words[1], &v.y, 4);
        std::memcpy(&words[2], &v.z, 4);
        words[3] = v.matrix;
        for (uint32_t w : words) {
            h = (h ^ w) * 0x100000001B3ull;
        }
        used |= 1u << (v.matrix & 3u);
    }
    MeshInstance m;
    m.shape = h;
    m.matrices = matrices;
    m.used = used;
    return m;
}

} // namespace scn
