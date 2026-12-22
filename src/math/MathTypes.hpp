#pragma once

#include "core/MeshWorldLoader.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace hb::math {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    constexpr Vec2() = default;
    constexpr Vec2(float px, float py) : x(px), y(py) {}

    [[nodiscard]] constexpr Vec2 operator+(const Vec2& o) const { return {x + o.x, y + o.y}; }
    [[nodiscard]] constexpr Vec2 operator-(const Vec2& o) const { return {x - o.x, y - o.y}; }
    [[nodiscard]] constexpr Vec2 operator*(float s) const { return {x * s, y * s}; }
    [[nodiscard]] constexpr float length_sq() const { return x * x + y * y; }
    [[nodiscard]] float length() const { return std::sqrt(length_sq()); }
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr Vec3() = default;
    constexpr Vec3(float px, float py, float pz) : x(px), y(py), z(pz) {}
    constexpr explicit Vec3(const hb::core::Vec3& v) : x(v.x), y(v.y), z(v.z) {}

    [[nodiscard]] constexpr hb::core::Vec3 to_core() const { return {x, y, z}; }

    [[nodiscard]] constexpr Vec3 operator+(const Vec3& o) const {
        return {x + o.x, y + o.y, z + o.z};
    }
    [[nodiscard]] constexpr Vec3 operator-(const Vec3& o) const {
        return {x - o.x, y - o.y, z - o.z};
    }
    [[nodiscard]] constexpr Vec3 operator-() const { return {-x, -y, -z}; }
    [[nodiscard]] constexpr Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    [[nodiscard]] constexpr Vec3 operator/(float s) const { return {x / s, y / s, z / s}; }

    constexpr Vec3& operator+=(const Vec3& o) {
        x += o.x;
        y += o.y;
        z += o.z;
        return *this;
    }
    constexpr Vec3& operator-=(const Vec3& o) {
        x -= o.x;
        y -= o.y;
        z -= o.z;
        return *this;
    }
    constexpr Vec3& operator*=(float s) {
        x *= s;
        y *= s;
        z *= s;
        return *this;
    }

    [[nodiscard]] constexpr float dot(const Vec3& o) const {
        return x * o.x + y * o.y + z * o.z;
    }

    [[nodiscard]] constexpr Vec3 cross(const Vec3& o) const {
        return {
            y * o.z - z * o.y,
            z * o.x - x * o.z,
            x * o.y - y * o.x,
        };
    }

    [[nodiscard]] constexpr float length_sq() const { return x * x + y * y + z * z; }
    [[nodiscard]] float length() const { return std::sqrt(length_sq()); }

    [[nodiscard]] Vec3 normalized(const Vec3& fallback = {0.0f, 0.0f, 0.0f}) const {
        const float len = length();
        if (len <= 1e-6f) {
            return fallback;
        }
        return *this * (1.0f / len);
    }

    [[nodiscard]] static constexpr Vec3 min(const Vec3& a, const Vec3& b) {
        return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
    }

    [[nodiscard]] static constexpr Vec3 max(const Vec3& a, const Vec3& b) {
        return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
    }

    [[nodiscard]] static constexpr Vec3 lerp(const Vec3& a, const Vec3& b, float t) {
        return a + (b - a) * t;
    }
};

[[nodiscard]] constexpr Vec3 operator*(float s, const Vec3& v) {
    return v * s;
}

struct AABB {
    Vec3 min{0.0f, 0.0f, 0.0f};
    Vec3 max{0.0f, 0.0f, 0.0f};

    [[nodiscard]] constexpr bool overlaps(const AABB& o) const {
        return (min.x <= o.max.x && max.x >= o.min.x) &&
               (min.y <= o.max.y && max.y >= o.min.y) &&
               (min.z <= o.max.z && max.z >= o.min.z);
    }

    [[nodiscard]] constexpr bool contains_point(const Vec3& p) const {
        return p.x >= min.x && p.x <= max.x &&
               p.y >= min.y && p.y <= max.y &&
               p.z >= min.z && p.z <= max.z;
    }

    [[nodiscard]] constexpr Vec3 center() const { return (min + max) * 0.5f; }
    [[nodiscard]] constexpr Vec3 extents() const { return (max - min) * 0.5f; }

    /** Mirrors AABB_FromSphere (0x00477330): swept sphere bounds padded by radius + epsilon. */
    [[nodiscard]] static constexpr AABB from_swept_sphere(const Vec3& p0,
                                                          const Vec3& p1,
                                                          float radius,
                                                          float eps = 0.01f) {
        const float pad = radius + eps;
        const Vec3 pad_v{pad, pad, pad};
        return {Vec3::min(p0, p1) - pad_v, Vec3::max(p0, p1) + pad_v};
    }

    [[nodiscard]] static constexpr AABB from_triangle(const Vec3& a, const Vec3& b, const Vec3& c) {
        return {Vec3::min(Vec3::min(a, b), c), Vec3::max(Vec3::max(a, b), c)};
    }
};

/** Unit quaternion (w, x, y, z) for gimbal-lock-free ball rolling & hamster orientation. */
struct Quat {
    float w = 1.0f;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    [[nodiscard]] static constexpr Quat identity() { return {1.0f, 0.0f, 0.0f, 0.0f}; }

    [[nodiscard]] static Quat from_axis_angle(const Vec3& axis, float radians) {
        const Vec3 n = axis.normalized({0.0f, 1.0f, 0.0f});
        const float half = radians * 0.5f;
        const float s = std::sin(half);
        return {std::cos(half), n.x * s, n.y * s, n.z * s};
    }

    [[nodiscard]] Quat normalized() const {
        const float len = std::sqrt(w * w + x * x + y * y + z * z);
        if (len <= 1e-6f) {
            return identity();
        }
        const float inv = 1.0f / len;
        return {w * inv, x * inv, y * inv, z * inv};
    }

    [[nodiscard]] constexpr Quat operator*(const Quat& r) const {
        return {
            w * r.w - x * r.x - y * r.y - z * r.z,
            w * r.x + x * r.w + y * r.z - z * r.y,
            w * r.y - x * r.z + y * r.w + z * r.x,
            w * r.z + x * r.y - y * r.x + z * r.w,
        };
    }

    [[nodiscard]] Vec3 rotate(const Vec3& v) const {
        const Vec3 u{x, y, z};
        const Vec3 t = 2.0f * u.cross(v);
        return v + (w * t) + u.cross(t);
    }
};

/** Column-major 4x4 matrix compatible with OpenGL ES 3.0 uniform uploads. */
struct Mat4 {
    std::array<float, 16> m{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    };

    [[nodiscard]] static constexpr Mat4 identity() { return Mat4{}; }

    [[nodiscard]] constexpr float& at(size_t col, size_t row) { return m[col * 4 + row]; }
    [[nodiscard]] constexpr float at(size_t col, size_t row) const { return m[col * 4 + row]; }

    [[nodiscard]] Mat4 operator*(const Mat4& rhs) const {
        Mat4 out;
        for (size_t c = 0; c < 4; ++c) {
            for (size_t r = 0; r < 4; ++r) {
                out.at(c, r) =
                    at(0, r) * rhs.at(c, 0) +
                    at(1, r) * rhs.at(c, 1) +
                    at(2, r) * rhs.at(c, 2) +
                    at(3, r) * rhs.at(c, 3);
            }
        }
        return out;
    }

    [[nodiscard]] Vec3 transform_point(const Vec3& p) const {
        return {
            at(0, 0) * p.x + at(1, 0) * p.y + at(2, 0) * p.z + at(3, 0),
            at(0, 1) * p.x + at(1, 1) * p.y + at(2, 1) * p.z + at(3, 1),
            at(0, 2) * p.x + at(1, 2) * p.y + at(2, 2) * p.z + at(3, 2),
        };
    }

    [[nodiscard]] static Mat4 translate(const Vec3& t) {
        Mat4 out = identity();
        out.at(3, 0) = t.x;
        out.at(3, 1) = t.y;
        out.at(3, 2) = t.z;
        return out;
    }

    [[nodiscard]] static Mat4 scale(float sx, float sy, float sz) {
        Mat4 out = identity();
        out.at(0, 0) = sx;
        out.at(1, 1) = sy;
        out.at(2, 2) = sz;
        return out;
    }

    [[nodiscard]] static Mat4 scale(float uniform_s) {
        return scale(uniform_s, uniform_s, uniform_s);
    }

    [[nodiscard]] static Mat4 from_quat(const Quat& q_in) {
        const Quat q = q_in.normalized();
        const float xx = q.x * q.x;
        const float yy = q.y * q.y;
        const float zz = q.z * q.z;
        const float xy = q.x * q.y;
        const float xz = q.x * q.z;
        const float yz = q.y * q.z;
        const float wx = q.w * q.x;
        const float wy = q.w * q.y;
        const float wz = q.w * q.z;

        Mat4 out = identity();
        out.at(0, 0) = 1.0f - 2.0f * (yy + zz);
        out.at(0, 1) = 2.0f * (xy + wz);
        out.at(0, 2) = 2.0f * (xz - wy);

        out.at(1, 0) = 2.0f * (xy - wz);
        out.at(1, 1) = 1.0f - 2.0f * (xx + zz);
        out.at(1, 2) = 2.0f * (yz + wx);

        out.at(2, 0) = 2.0f * (xz + wy);
        out.at(2, 1) = 2.0f * (yz - wx);
        out.at(2, 2) = 1.0f - 2.0f * (xx + yy);
        return out;
    }

    [[nodiscard]] static Mat4 rotate_x(float radians) {
        return from_quat(Quat::from_axis_angle({1.0f, 0.0f, 0.0f}, radians));
    }

    [[nodiscard]] static Mat4 rotate_y(float radians) {
        return from_quat(Quat::from_axis_angle({0.0f, 1.0f, 0.0f}, radians));
    }

    [[nodiscard]] static Mat4 rotate_z(float radians) {
        return from_quat(Quat::from_axis_angle({0.0f, 0.0f, 1.0f}, radians));
    }

    /**
     * Left-Handed LookAt matrix matching Direct3D 8 Hamsterball world space
     * (+X right, +Y up, +Z forward) from SPEC_M1.md §3.
     */
    [[nodiscard]] static Mat4 look_at_lh(const Vec3& eye, const Vec3& target, const Vec3& up) {
        const Vec3 z_axis = (target - eye).normalized({0.0f, 0.0f, 1.0f});
        const Vec3 x_axis = up.cross(z_axis).normalized({1.0f, 0.0f, 0.0f});
        const Vec3 y_axis = z_axis.cross(x_axis);

        Mat4 out = identity();
        out.at(0, 0) = x_axis.x;
        out.at(1, 0) = x_axis.y;
        out.at(2, 0) = x_axis.z;
        out.at(3, 0) = -x_axis.dot(eye);

        out.at(0, 1) = y_axis.x;
        out.at(1, 1) = y_axis.y;
        out.at(2, 1) = y_axis.z;
        out.at(3, 1) = -y_axis.dot(eye);

        out.at(0, 2) = z_axis.x;
        out.at(1, 2) = z_axis.y;
        out.at(2, 2) = z_axis.z;
        out.at(3, 2) = -z_axis.dot(eye);
        return out;
    }

    /**
     * Left-Handed Perspective Projection mapping LH view space (+Z forward)
     * into OpenGL ES NDC depth [-1, +1] (SPEC_M1.md §3.3).
     */
    [[nodiscard]] static Mat4 perspective_lh_gl(float fov_y_rad,
                                                float aspect,
                                                float z_near,
                                                float z_far) {
        const float f = 1.0f / std::tan(fov_y_rad * 0.5f);
        Mat4 out{};
        out.m.fill(0.0f);
        out.at(0, 0) = f / std::max(aspect, 1e-4f);
        out.at(1, 1) = f;
        out.at(2, 2) = (z_far + z_near) / (z_far - z_near);
        out.at(2, 3) = 1.0f;
        out.at(3, 2) = (-2.0f * z_far * z_near) / (z_far - z_near);
        return out;
    }
};

}  // namespace hb::math
