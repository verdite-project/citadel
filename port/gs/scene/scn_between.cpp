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
    records_between(before, frame, t, out, count);
    return out;
}

namespace {

// A matrix's linear part split into a rotation r and the rest s (m = r s: r's columns the first column's direction,
// the second's square to it, their cross; s = r^T m, so a mirror is s's), r[row][column]; false when a column is
// nothing or not finite (Holyland's part_moves.cpp split)
bool split(const double m[16], double r[3][3], double s[3][3]) {
    double c[3][3]; // (columns)
    for (int j = 0; j < 3; j++) {
        for (int i = 0; i < 3; i++) {
            c[j][i] = m[at(j, i)];
        }
    }
    double n0 = std::sqrt(c[0][0] * c[0][0] + c[0][1] * c[0][1] + c[0][2] * c[0][2]);
    if (!(n0 > 1e-12) || !std::isfinite(n0)) {
        return false;
    }
    double r0[3] = {c[0][0] / n0, c[0][1] / n0, c[0][2] / n0};
    double d = r0[0] * c[1][0] + r0[1] * c[1][1] + r0[2] * c[1][2];
    double u[3] = {c[1][0] - d * r0[0], c[1][1] - d * r0[1], c[1][2] - d * r0[2]};
    double n1 = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    if (!(n1 > 1e-12 * n0) || !std::isfinite(n1)) {
        return false;
    }
    double r1[3] = {u[0] / n1, u[1] / n1, u[2] / n1};
    double r2[3] = {r0[1] * r1[2] - r0[2] * r1[1], r0[2] * r1[0] - r0[0] * r1[2], r0[0] * r1[1] - r0[1] * r1[0]};
    const double *rc[3] = {r0, r1, r2};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            r[i][j] = rc[j][i];
            s[i][j] = rc[i][0] * c[j][0] + rc[i][1] * c[j][1] + rc[i][2] * c[j][2];
            if (!std::isfinite(s[i][j])) {
                return false;
            }
        }
    }
    return true;
}

// The turn q (a rotation, q[row][column]) as an axis and an angle (0 to pi), the shorter way round; false when not
// finite
bool axis_angle(const double q[3][3], double axis[3], double &angle) {
    double w, x, y, z, tr = q[0][0] + q[1][1] + q[2][2];
    if (tr > 0.0) {
        double f = std::sqrt(tr + 1.0) * 2.0;
        w = f / 4.0, x = (q[2][1] - q[1][2]) / f, y = (q[0][2] - q[2][0]) / f, z = (q[1][0] - q[0][1]) / f;
    } else if (q[0][0] > q[1][1] && q[0][0] > q[2][2]) {
        double f = std::sqrt(1.0 + q[0][0] - q[1][1] - q[2][2]) * 2.0;
        w = (q[2][1] - q[1][2]) / f, x = f / 4.0, y = (q[0][1] + q[1][0]) / f, z = (q[0][2] + q[2][0]) / f;
    } else if (q[1][1] > q[2][2]) {
        double f = std::sqrt(1.0 + q[1][1] - q[0][0] - q[2][2]) * 2.0;
        w = (q[0][2] - q[2][0]) / f, x = (q[0][1] + q[1][0]) / f, y = f / 4.0, z = (q[1][2] + q[2][1]) / f;
    } else {
        double f = std::sqrt(1.0 + q[2][2] - q[0][0] - q[1][1]) * 2.0;
        w = (q[1][0] - q[0][1]) / f, x = (q[0][2] + q[2][0]) / f, y = (q[1][2] + q[2][1]) / f, z = f / 4.0;
    }
    if (w < 0.0) {
        w = -w, x = -x, y = -y, z = -z;
    }
    double length = std::sqrt(x * x + y * y + z * z);
    angle = 2.0 * std::atan2(length, w);
    if (!std::isfinite(angle)) {
        return false;
    }
    if (length > 1e-12) {
        axis[0] = x / length, axis[1] = y / length, axis[2] = z / length;
    } else {
        axis[0] = 1.0, axis[1] = 0.0, axis[2] = 0.0, angle = 0.0;
    }
    return true;
}

// The turn by `angle` about the unit `axis` (Rodrigues' formula), out[row][column]
void turn_about(const double axis[3], double angle, double out[3][3]) {
    double c = std::cos(angle), s = std::sin(angle), v = 1.0 - c;
    double x = axis[0], y = axis[1], z = axis[2];
    out[0][0] = c + x * x * v, out[0][1] = x * y * v - z * s, out[0][2] = x * z * v + y * s;
    out[1][0] = y * x * v + z * s, out[1][1] = c + y * y * v, out[1][2] = y * z * v - x * s;
    out[2][0] = z * x * v - y * s, out[2][1] = z * y * v + x * s, out[2][2] = c + z * z * v;
}

// Matrix a less b, element by element
Matrix less(const Matrix &a, const Matrix &b) {
    Matrix out;
    for (size_t i = 0; i < 16; i++) {
        out[i] = a[i] - b[i];
    }
    return out;
}

// m plus the change, back to floats
void add_change(float m[16], const Matrix &change) {
    for (size_t i = 0; i < 16; i++) {
        m[i] = static_cast<float>(static_cast<double>(m[i]) + change[i]);
    }
}

// A record's key: its identity and mesh
struct RecordKey {
    uint64_t identity;
    uint32_t mesh;
    bool operator==(const RecordKey &) const = default;
};
struct RecordKeyHash {
    size_t operator()(const RecordKey &k) const {
        return static_cast<size_t>((k.identity ^ (k.identity >> 29)) * 0x9E3779B97F4A7C15ull ^ k.mesh);
    }
};

// Whether any of the record's bones' matrices jumped from a's to b's (as a batch's: is_cut)
bool record_cut(const FrameMeshes &before, const RecordPlace &a, const std::vector<MeshMatrices> &frame_matrices,
                const RecordPlace &b) {
    for (uint32_t k = 0; k < b.bone_count; k++) {
        if (is_cut(before.matrices[a.matrices + k], frame_matrices[b.matrices + k])) {
            return true;
        }
    }
    return false;
}

// The record's world bones t of the way, into bones (false: one of them cannot be moved)
bool bones_between(const RecordPlace &a, const RecordPlace &b, double t, Matrix bones[4]) {
    for (uint32_t k = 0; k < b.bone_count; k++) {
        Matrix from = widen(a.bones[k]), to = widen(b.bones[k]);
        if (!bone_between(from.data(), to.data(), t, bones[k].data())) {
            return false;
        }
    }
    return true;
}

// A world record seen through its camera t of the way (camera_t: the frame's camera when it is not moved), its bones
// t of the way (bones; nullptr: where the frame has them)
void move_world_record(const SceneCamera &camera_b, const Matrix camera_t[2], const RecordPlace &b,
                       const Matrix *bones, MeshMatrices *out) {
    const Matrix camera_frame[2] = {widen(camera_b.matrices.screen), widen(camera_b.matrices.clip)};
    for (uint32_t k = 0; k < b.bone_count; k++) {
        const Matrix bone_b = widen(b.bones[k]);
        const Matrix &bone_t = bones != nullptr ? bones[k] : bone_b;
        add_change(out[k].screen, less(multiply(camera_t[0], bone_t), multiply(camera_frame[0], bone_b)));
        add_change(out[k].clip, less(multiply(camera_t[1], bone_t), multiply(camera_frame[1], bone_b)));
    }
}

// A record fixed to the view: its bones as the eye sees them (view times bone) t of the way, through the frame's
// projection (camera times view's inverse); false when they cannot be moved
bool move_eye_record(const SceneCamera &camera_a, const RecordPlace &a, const SceneCamera &camera_b,
                     const RecordPlace &b, double t, MeshMatrices *out) {
    Matrix view_inverse;
    if (!invert(widen(camera_b.view), view_inverse)) {
        return false;
    }
    const Matrix projection[2] = {multiply(widen(camera_b.matrices.screen), view_inverse),
                                  multiply(widen(camera_b.matrices.clip), view_inverse)};
    const Matrix view_a = widen(camera_a.view), view_b = widen(camera_b.view);
    Matrix change[4];
    for (uint32_t k = 0; k < b.bone_count; k++) {
        const Matrix eye_a = multiply(view_a, widen(a.bones[k])), eye_b = multiply(view_b, widen(b.bones[k]));
        Matrix eye_t;
        if (!bone_between(eye_a.data(), eye_b.data(), t, eye_t.data())) {
            return false;
        }
        change[k] = less(eye_t, eye_b);
    }
    for (uint32_t k = 0; k < b.bone_count; k++) {
        add_change(out[k].screen, multiply(projection[0], change[k]));
        add_change(out[k].clip, multiply(projection[1], change[k]));
    }
    return true;
}

} // namespace

bool bone_between(const double a[16], const double b[16], double t, double out[16]) {
    const double move[3] = {b[12] - a[12], b[13] - a[13], b[14] - a[14]};
    if (!(move[0] * move[0] + move[1] * move[1] + move[2] * move[2] <= bone_max_move * bone_max_move)) {
        return false;
    }
    double ra[3][3], sa[3][3], rb[3][3], sb[3][3];
    if (!split(a, ra, sa) || !split(b, rb, sb)) {
        return false;
    }
    // the turn q from ra to rb in ra's frame (rb = ra q), t of the way: ra q(t)
    double q[3][3];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            q[i][j] = ra[0][i] * rb[0][j] + ra[1][i] * rb[1][j] + ra[2][i] * rb[2][j];
        }
    }
    double axis[3], angle;
    if (!axis_angle(q, axis, angle) || angle > 3.0) {
        return false;
    }
    double qt[3][3], rt[3][3];
    turn_about(axis, angle * t, qt);
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            rt[i][j] = ra[i][0] * qt[0][j] + ra[i][1] * qt[1][j] + ra[i][2] * qt[2][j];
        }
    }
    for (int column = 0; column < 3; column++) {
        for (int row = 0; row < 3; row++) {
            double sum = 0.0;
            for (int k = 0; k < 3; k++) {
                sum += rt[row][k] * (sa[k][column] + (sb[k][column] - sa[k][column]) * t);
            }
            out[at(column, row)] = sum;
        }
        out[at(column, 3)] = a[at(column, 3)] + (b[at(column, 3)] - a[at(column, 3)]) * t;
    }
    for (int row = 0; row < 4; row++) {
        out[at(3, row)] = a[at(3, row)] + (b[at(3, row)] - a[at(3, row)]) * t;
    }
    return true;
}

void records_between(const FrameMeshes &before, const Scene &frame, float t, std::vector<MeshMatrices> &out,
                     BetweenCount &count) {
    const double td = t;
    // the cameras by their number in the frame: t of the way where the frame before's is there and did not jump
    std::vector<std::array<Matrix, 2>> camera_t(frame.cameras.size());
    for (size_t i = 0; i < frame.cameras.size(); i++) {
        const MeshMatrices &b = frame.cameras[i].matrices;
        camera_t[i] = {widen(b.screen), widen(b.clip)};
        if (i >= before.cameras.size() || is_cut(before.cameras[i].matrices, b)) {
            continue;
        }
        const MeshMatrices &a = before.cameras[i].matrices;
        for (size_t e = 0; e < 16; e++) {
            camera_t[i][0][e] = a.screen[e] + (static_cast<double>(b.screen[e]) - a.screen[e]) * td;
            camera_t[i][1][e] = a.clip[e] + (static_cast<double>(b.clip[e]) - a.clip[e]) * td;
        }
    }
    // the frame before's records by key, in their order
    std::unordered_map<RecordKey, std::vector<uint32_t>, RecordKeyHash> by_key;
    by_key.reserve(before.records.size());
    for (size_t i = 0; i < before.records.size(); i++) {
        const RecordPlace &a = before.records[i];
        if (a.matrices + 4 <= before.matrices.size() && a.camera < before.cameras.size()) {
            by_key[RecordKey{a.identity, a.mesh}].push_back(static_cast<uint32_t>(i));
        }
    }
    std::unordered_map<RecordKey, uint32_t, RecordKeyHash> seen;
    for (const RecordPlace &b : frame.records) {
        if (b.matrices + 4 > out.size() || b.camera >= frame.cameras.size()) {
            continue;
        }
        const RecordKey key{b.identity, b.mesh};
        const uint32_t n = seen[key]++;
        const RecordPlace *a = nullptr;
        if (auto it = by_key.find(key); it != by_key.end() && n < it->second.size()) {
            a = &before.records[it->second[n]];
            if (a->bone_count != b.bone_count || a->view_fixed != b.view_fixed) {
                a = nullptr;
            }
        }
        if (a == nullptr) {
            count.unpaired++;
        } else if (record_cut(before, *a, frame.mesh_matrices, b)) {
            count.cut++;
            a = nullptr;
        }
        MeshMatrices *m = &out[b.matrices];
        const SceneCamera &camera_b = frame.cameras[b.camera];
        if (b.view_fixed) {
            if (a != nullptr) {
                if (move_eye_record(before.cameras[a->camera], *a, camera_b, b, td, m)) {
                    count.moved++;
                } else {
                    count.cut++;
                }
            }
            continue;
        }
        Matrix bones[4];
        if (a != nullptr && !bones_between(*a, b, td, bones)) {
            count.cut++;
            a = nullptr;
        } else if (a != nullptr) {
            count.moved++;
        }
        move_world_record(camera_b, camera_t[b.camera].data(), b, a != nullptr ? bones : nullptr, m);
    }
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
