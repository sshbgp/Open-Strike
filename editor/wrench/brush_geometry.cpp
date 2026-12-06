#include "editor/wrench/brush_geometry.h"

#include <algorithm>
#include <cmath>

namespace ose::editor {
namespace {

constexpr float kInsideEpsilon = 1.0e-3f;
constexpr float kMergeEpsilon = 1.0e-3f;

[[nodiscard]] bool near_point(const Vec3& a, const Vec3& b, float eps) {
    return length_squared(a - b) <= eps * eps;
}

[[nodiscard]] bool same_plane(const Plane& a, const Plane& b) {
    return dot(a.normal, b.normal) > 1.0f - 1.0e-4f &&
           std::abs(a.distance - b.distance) <= kMergeEpsilon * (1.0f + std::abs(a.distance));
}

[[nodiscard]] bool inside(const std::vector<Plane>& planes, const Vec3& p, float eps) {
    for (const Plane& plane : planes) {
        if (dot(plane.normal, p) > plane.distance + eps) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] float scale_eps(const std::vector<Plane>& planes) {
    float extent = 1.0f;
    for (const Plane& plane : planes) {
        extent = std::max(extent, std::abs(plane.distance));
    }
    return kInsideEpsilon * extent;
}

[[nodiscard]] std::optional<Plane> make_plane(Vec3 normal, float distance) {
    const float len = length(normal);
    if (!(len > kEpsilon) || !std::isfinite(distance)) {
        return std::nullopt;
    }
    return Plane{normal / len, distance / len};
}

} // namespace

std::vector<Vec3> convex_vertices(const std::vector<Plane>& planes) {
    std::vector<Vec3> points;
    const float eps = scale_eps(planes);
    const std::size_t n = planes.size();
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 1; j < n; ++j) {
            for (std::size_t k = j + 1; k < n; ++k) {
                const Plane& a = planes[i];
                const Plane& b = planes[j];
                const Plane& c = planes[k];
                const Vec3 bc = cross(b.normal, c.normal);
                const float det = dot(a.normal, bc);
                if (std::abs(det) < 1.0e-6f) {
                    continue;
                }
                const Vec3 p = (bc * a.distance + cross(c.normal, a.normal) * b.distance +
                                cross(a.normal, b.normal) * c.distance) /
                               det;
                if (!is_finite(p) || !inside(planes, p, eps)) {
                    continue;
                }
                if (std::none_of(points.begin(), points.end(),
                                 [&](const Vec3& q) { return near_point(p, q, eps); })) {
                    points.push_back(p);
                }
            }
        }
    }
    return points.size() >= 4 ? points : std::vector<Vec3>{};
}

std::vector<Vec3> convex_face(const std::vector<Plane>& planes, std::size_t face_index) {
    if (face_index >= planes.size()) {
        return {};
    }
    const Plane& face = planes[face_index];
    const float eps = scale_eps(planes);
    std::vector<Vec3> points;
    for (const Vec3& p : convex_vertices(planes)) {
        if (std::abs(dot(face.normal, p) - face.distance) <= eps) {
            points.push_back(p);
        }
    }
    if (points.size() < 3) {
        return {};
    }
    Vec3 center{};
    for (const Vec3& p : points) {
        center += p;
    }
    center = center / static_cast<float>(points.size());
    const Vec3 axis_u = normalized(points.front() - center);
    const Vec3 axis_v = cross(face.normal, axis_u);
    std::sort(points.begin(), points.end(), [&](const Vec3& a, const Vec3& b) {
        return std::atan2(dot(a - center, axis_v), dot(a - center, axis_u)) <
               std::atan2(dot(b - center, axis_v), dot(b - center, axis_u));
    });
    return points;
}

std::optional<Aabb> convex_bounds(const std::vector<Plane>& planes) {
    const std::vector<Vec3> points = convex_vertices(planes);
    if (points.empty()) {
        return std::nullopt;
    }
    Aabb box{points.front(), points.front()};
    for (const Vec3& p : points) {
        for (std::size_t axis = 0; axis < 3; ++axis) {
            box.min[axis] = std::min(box.min[axis], p[axis]);
            box.max[axis] = std::max(box.max[axis], p[axis]);
        }
    }
    for (std::size_t axis = 0; axis < 3; ++axis) {
        if (box.max[axis] - box.min[axis] <= kInsideEpsilon) {
            return std::nullopt;
        }
    }
    return box;
}

std::vector<Plane> hull_planes(const std::vector<Vec3>& points) {
    // Brute force: brushes have few vertices, and this is exact and easy to verify.
    std::vector<Plane> planes;
    float extent = 1.0f;
    for (const Vec3& p : points) {
        extent = std::max({extent, std::abs(p.x), std::abs(p.y), std::abs(p.z)});
    }
    const float eps = kInsideEpsilon * extent;
    const std::size_t n = points.size();
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 1; j < n; ++j) {
            for (std::size_t k = j + 1; k < n; ++k) {
                const Vec3 normal = cross(points[j] - points[i], points[k] - points[i]);
                if (length(normal) <= eps * eps) {
                    continue;
                }
                const Vec3 nn = normalized(normal);
                const float d = dot(nn, points[i]);
                bool any_above = false;
                bool any_below = false;
                for (const Vec3& p : points) {
                    const float s = dot(nn, p) - d;
                    any_above = any_above || s > eps;
                    any_below = any_below || s < -eps;
                }
                if (any_above && any_below) {
                    continue;
                }
                const Plane plane = any_above ? Plane{-nn, -d} : Plane{nn, d};
                if (std::none_of(planes.begin(), planes.end(),
                                 [&](const Plane& q) { return same_plane(plane, q); })) {
                    planes.push_back(plane);
                }
            }
        }
    }
    return planes.size() >= 4 ? planes : std::vector<Plane>{};
}

std::vector<Plane> box_planes(const Aabb& box) {
    return {{{1, 0, 0}, box.max.x},   {{-1, 0, 0}, -box.min.x}, {{0, 1, 0}, box.max.y},
            {{0, -1, 0}, -box.min.y}, {{0, 0, 1}, box.max.z},   {{0, 0, -1}, -box.min.z}};
}

std::vector<Plane> planes_to_local(const std::vector<Plane>& world, const Aabb& box) {
    // p = min + q * size  =>  (n * size) . q <= d - n . min
    const Vec3 size = box.max - box.min;
    std::vector<Plane> out;
    for (const Plane& plane : world) {
        const Vec3 n{plane.normal.x * size.x, plane.normal.y * size.y, plane.normal.z * size.z};
        if (auto local = make_plane(n, plane.distance - dot(plane.normal, box.min))) {
            out.push_back(*local);
        }
    }
    return out;
}

std::vector<Plane> planes_to_world(const std::vector<Plane>& local, const Aabb& box) {
    // q = (p - min) / size  =>  (n / size) . p <= d + (n / size) . min
    const Vec3 size = box.max - box.min;
    std::vector<Plane> out;
    for (const Plane& plane : local) {
        const Vec3 n{plane.normal.x / std::max(size.x, kEpsilon),
                     plane.normal.y / std::max(size.y, kEpsilon),
                     plane.normal.z / std::max(size.z, kEpsilon)};
        if (auto world = make_plane(n, plane.distance + dot(n, box.min))) {
            out.push_back(*world);
        }
    }
    return out;
}

ConvexSplit split_convex(const std::vector<Plane>& planes, const Plane& cut) {
    ConvexSplit result;
    std::vector<Plane> back = planes;
    back.push_back(cut);
    std::vector<Plane> front = planes;
    front.push_back({-cut.normal, -cut.distance});
    if (convex_bounds(back)) {
        result.back = hull_planes(convex_vertices(back));
    }
    if (convex_bounds(front)) {
        result.front = hull_planes(convex_vertices(front));
    }
    return result;
}

} // namespace ose::editor
