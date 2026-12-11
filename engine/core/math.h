#pragma once

#include <cmath>
#include <cstddef>

namespace ose {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kEpsilon = 1.0e-6f;

// Minimal, dependency-free 3D vector used by the simulation core.
// Rendering may later use GLM; the simulation stays on this type so it remains
// headless, testable and free of graphics dependencies.
struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr Vec3() = default;
    constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}

    [[nodiscard]] constexpr float operator[](std::size_t i) const {
        return i == 0 ? x : (i == 1 ? y : z);
    }

    [[nodiscard]] constexpr float& operator[](std::size_t i) {
        return i == 0 ? x : (i == 1 ? y : z);
    }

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
};

// Outward-facing half-space: the solid interior satisfies dot(normal, point) <= distance.
struct Plane {
    Vec3 normal{};
    float distance = 0.0f;
};

[[nodiscard]] constexpr Vec3 operator+(Vec3 a, const Vec3& b) {
    return a += b;
}
[[nodiscard]] constexpr Vec3 operator-(Vec3 a, const Vec3& b) {
    return a -= b;
}
[[nodiscard]] constexpr Vec3 operator-(const Vec3& a) {
    return {-a.x, -a.y, -a.z};
}
[[nodiscard]] constexpr Vec3 operator*(Vec3 a, float s) {
    return a *= s;
}
[[nodiscard]] constexpr Vec3 operator*(float s, Vec3 a) {
    return a *= s;
}
[[nodiscard]] constexpr Vec3 operator/(Vec3 a, float s) {
    return a *= (1.0f / s);
}

[[nodiscard]] constexpr float dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

[[nodiscard]] constexpr Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

[[nodiscard]] inline float length_squared(const Vec3& v) {
    return dot(v, v);
}
[[nodiscard]] inline float length(const Vec3& v) {
    return std::sqrt(length_squared(v));
}
[[nodiscard]] inline float length_2d(const Vec3& v) {
    return std::sqrt(v.x * v.x + v.y * v.y);
}
[[nodiscard]] inline float length_squared_2d(const Vec3& v) {
    return v.x * v.x + v.y * v.y;
}

[[nodiscard]] inline Vec3 normalized(const Vec3& v) {
    const float len = length(v);
    if (len <= kEpsilon) {
        return {};
    }
    return v / len;
}

[[nodiscard]] inline Vec3 normalized_2d(const Vec3& v) {
    const float len = length_2d(v);
    if (len <= kEpsilon) {
        return {};
    }
    return {v.x / len, v.y / len, 0.0f};
}

[[nodiscard]] constexpr float clamp(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

[[nodiscard]] inline bool is_finite(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

} // namespace ose
