#include "scn_pose.h"

#include <algorithm>
#include <cmath>

namespace scn {
namespace {

constexpr double flat = 1e-8;

double dot(const Vec3 &a, const Vec3 &b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

Vec3 cross(const Vec3 &a, const Vec3 &b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

Vec3 scaled(const Vec3 &v, double factor) {
    return {v[0] * factor, v[1] * factor, v[2] * factor};
}

Vec3 less(const Vec3 &a, const Vec3 &b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

Vec3 mix(const Vec3 &a, const Vec3 &b, double t) {
    return {std::lerp(a[0], b[0], t), std::lerp(a[1], b[1], t), std::lerp(a[2], b[2], t)};
}

// a's three columns times v
Vec3 turned(const Affine &a, const Vec3 &v) {
    Vec3 out;
    for (size_t r = 0; r < 3; ++r) {
        out[r] = a[0][r] * v[0] + a[1][r] * v[1] + a[2][r] * v[2];
    }
    return out;
}

// The quaternion of three right-handed unit axes (Shepperd's method: divided by its largest part)
std::array<double, 4> quaternion(const Vec3 &x, const Vec3 &y, const Vec3 &z) {
    const std::array<double, 4> squares = {1 + x[0] - y[1] - z[2], 1 - x[0] + y[1] - z[2], 1 - x[0] - y[1] + z[2],
                                           1 + x[0] + y[1] + z[2]};
    const auto largest = std::max_element(squares.begin(), squares.end()) - squares.begin();
    const double twice = 2.0 * std::sqrt(squares[static_cast<size_t>(largest)]);
    const double yz = y[2] - z[1], zx = z[0] - x[2], xy = x[1] - y[0];
    switch (largest) {
    case 0: return {twice / 4, (y[0] + x[1]) / twice, (z[0] + x[2]) / twice, yz / twice};
    case 1: return {(y[0] + x[1]) / twice, twice / 4, (z[1] + y[2]) / twice, zx / twice};
    case 2: return {(z[0] + x[2]) / twice, (z[1] + y[2]) / twice, twice / 4, xy / twice};
    default: return {yz / twice, zx / twice, xy / twice, twice / 4};
    }
}

} // namespace

std::optional<Affine> affine_of(const PortDrawMatrix &m) {
    Affine out;
    for (size_t c = 0; c < 4; ++c) {
        if (m[c][3] != (c == 3 ? 1.0f : 0.0f)) {
            return std::nullopt;
        }
        for (size_t r = 0; r < 3; ++r) {
            if (!std::isfinite(m[c][r])) {
                return std::nullopt;
            }
            out[c][r] = m[c][r];
        }
    }
    return out;
}

void matrix_of(const Affine &a, PortDrawMatrix &out) {
    for (size_t c = 0; c < 4; ++c) {
        for (size_t r = 0; r < 3; ++r) {
            out[c][r] = static_cast<float>(a[c][r]);
        }
        out[c][3] = c == 3 ? 1.0f : 0.0f;
    }
}

Affine times(const Affine &a, const Affine &b) {
    Affine out;
    for (size_t c = 0; c < 4; ++c) {
        out[c] = turned(a, b[c]);
    }
    for (size_t r = 0; r < 3; ++r) {
        out[3][r] += a[3][r];
    }
    return out;
}

std::optional<Affine> inverse(const Affine &a) {
    const std::array<Vec3, 3> rows = {cross(a[1], a[2]), cross(a[2], a[0]), cross(a[0], a[1])};
    const double volume = dot(a[0], rows[0]);
    if (!(std::abs(volume) > flat * flat * flat)) {
        return std::nullopt;
    }
    Affine out;
    for (size_t c = 0; c < 3; ++c) {
        for (size_t r = 0; r < 3; ++r) {
            out[c][r] = rows[r][c] / volume;
        }
    }
    out[3] = {0, 0, 0};
    out[3] = scaled(turned(out, a[3]), -1.0);
    return out;
}

std::optional<Pose> pose_of(const Affine &a) {
    Pose out{};
    const double x_length = std::sqrt(dot(a[0], a[0]));
    if (!(x_length > flat)) {
        return std::nullopt;
    }
    const Vec3 x = scaled(a[0], 1.0 / x_length);
    const double y_along_x = dot(x, a[1]);
    Vec3 y = less(a[1], scaled(x, y_along_x));
    const double y_length = std::sqrt(dot(y, y));
    if (!(y_length > flat)) {
        return std::nullopt;
    }
    y = scaled(y, 1.0 / y_length);
    const Vec3 z = cross(x, y);
    const double z_length = dot(z, a[2]);
    if (!(std::abs(z_length) > flat)) {
        return std::nullopt;
    }
    out.turn = quaternion(x, y, z);
    out.stretch = {Vec3{x_length, 0, 0}, Vec3{y_along_x, y_length, 0}, Vec3{dot(x, a[2]), dot(y, a[2]), z_length}};
    out.place = a[3];
    return out;
}

Affine affine_of(const Pose &pose) {
    const auto [x, y, z, w] = pose.turn;
    const Affine axes = {Vec3{1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)},
                         Vec3{2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)},
                         Vec3{2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)}, Vec3{}};
    return {turned(axes, pose.stretch[0]), turned(axes, pose.stretch[1]), turned(axes, pose.stretch[2]), pose.place};
}

std::optional<Pose> between(const Pose &a, const Pose &b, double t, const PoseLimits &limits) {
    double cosine = 0;
    for (size_t i = 0; i < 4; ++i) {
        cosine += a.turn[i] * b.turn[i];
    }
    const double way = cosine < 0 ? -1.0 : 1.0; // (q and -q are one turn: the nearer of the two)
    const double half = std::acos(std::min(std::abs(cosine), 1.0));
    const Vec3 moved = less(b.place, a.place);
    if (2 * half > limits.turn_rad || dot(moved, moved) > limits.move * limits.move ||
        a.stretch[2][2] * b.stretch[2][2] < 0) {
        return std::nullopt;
    }
    // (a turn too small for the sines to divide is straight)
    const bool small = half < 1e-6;
    const double from = small ? 1 - t : std::sin((1 - t) * half) / std::sin(half);
    const double to = way * (small ? t : std::sin(t * half) / std::sin(half));
    Pose out;
    double length2 = 0;
    for (size_t i = 0; i < 4; ++i) {
        out.turn[i] = from * a.turn[i] + to * b.turn[i];
        length2 += out.turn[i] * out.turn[i];
    }
    for (double &part : out.turn) {
        part /= std::sqrt(length2);
    }
    for (size_t c = 0; c < 3; ++c) {
        out.stretch[c] = mix(a.stretch[c], b.stretch[c], t);
    }
    out.place = mix(a.place, b.place, t);
    return out;
}

} // namespace scn
