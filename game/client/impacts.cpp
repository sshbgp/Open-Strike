#include "game/client/impacts.h"

#include "engine/weapons/combat.h"

#include <algorithm>
#include <cmath>

namespace ose::client {

SurfaceHit trace_surface(const CollisionWorld& world, const Vec3& origin, const Vec3& direction,
                         float max_distance) {
    SurfaceHit best;
    best.distance = max_distance;
    const auto consider = [&](const RayHit& ray) {
        if (ray.hit && ray.t_enter >= 0.0f && ray.t_enter < best.distance) {
            best.hit = true;
            best.distance = ray.t_enter;
            best.normal = ray.normal;
        }
    };
    for (const Aabb& box : world.boxes()) {
        consider(ray_vs_aabb(origin, direction, best.distance, box));
    }
    for (const auto& slope : world.slopes()) {
        Aabb bounds = slope.box;
        bounds.max.z += std::max(slope.rise, 0.0f); // the wedge rises above its base box
        consider(ray_vs_convex(origin, direction, best.distance, bounds,
                               slope_planes(slope.box, slope.rise)));
    }
    for (const ConvexBrush& brush : world.convex_brushes()) {
        consider(ray_vs_convex(origin, direction, best.distance, brush.bounds, brush.planes));
    }
    if (direction.z < -1.0e-4f) { // the infinite ground plane
        const float t = (world.ground_height() - origin.z) / direction.z;
        if (t >= 0.0f && t < best.distance) {
            best.hit = true;
            best.distance = t;
            best.normal = {0.0f, 0.0f, 1.0f};
        }
    }
    best.position = origin + direction * best.distance;
    return best;
}

void DecalBuffer::set_capacity(std::size_t capacity) {
    capacity_ = capacity;
    if (decals_.size() > capacity_) {
        decals_.resize(capacity_);
    }
    if (next_ >= std::max<std::size_t>(capacity_, 1)) {
        next_ = 0;
    }
}

void DecalBuffer::add(const SurfaceHit& surface, float radius, double now) {
    if (capacity_ == 0 || !surface.hit) {
        return;
    }
    // Stable per-position spin: the same spot always looks the same, neighbours differ.
    const float spin =
        std::fmod(std::abs(surface.position.x * 12.9898f + surface.position.y * 78.233f +
                           surface.position.z * 37.719f),
                  6.2831853f);
    const BulletDecal decal{surface.position, surface.normal, radius, spin, now};
    for (BulletDecal& existing : decals_) {
        if (length_squared(existing.position - decal.position) < radius * radius * 0.0625f &&
            dot(existing.normal, decal.normal) > 0.9f) {
            existing = decal;
            return;
        }
    }
    if (decals_.size() < capacity_) {
        decals_.push_back(decal);
        return;
    }
    decals_[next_] = decal;
    next_ = (next_ + 1) % capacity_;
}

float decal_radius_for_damage(int damage) {
    return std::clamp(0.8f + static_cast<float>(damage) * 0.02f, 1.0f, 3.2f);
}

Vec3 first_person_muzzle(const Vec3& eye, const Vec3& forward, const Vec3& right, const Vec3& up) {
    return eye + forward * 30.0f + right * 2.5f - up * 3.0f;
}

float source_vertical_fov(float horizontal_4x3_degrees) {
    const float half = horizontal_4x3_degrees * (kPi / 360.0f);
    return 2.0f * std::atan(std::tan(half) * 0.75f) * (180.0f / kPi);
}

Vec3 viewmodel_point(const RenderViewmodel& viewmodel, const Vec3& local) {
    const float scale = std::max(viewmodel.scale, 0.001f);
    Vec3 p{local.x * (viewmodel.mirrored ? -scale : scale), local.y * scale, local.z * scale};
    const auto rotate = [](float a, float b, float degrees, float& out_a, float& out_b) {
        const float r = degrees * (kPi / 180.0f);
        out_a = a * std::cos(r) - b * std::sin(r);
        out_b = a * std::sin(r) + b * std::cos(r);
    };
    rotate(p.y, p.z, viewmodel.rotation_degrees.x, p.y, p.z); // about X: y -> z
    rotate(p.z, p.x, viewmodel.rotation_degrees.y, p.z, p.x); // about Y: z -> x
    rotate(p.x, p.y, viewmodel.rotation_degrees.z, p.x, p.y); // about Z: x -> y
    return p + viewmodel.position;
}

Vec3 viewmodel_muzzle(const std::vector<Vec3>& positions) {
    if (positions.empty()) {
        return {};
    }
    float front = positions.front().z;
    for (const Vec3& p : positions) {
        front = std::min(front, p.z);
    }
    Vec3 sum{};
    float count = 0.0f;
    for (const Vec3& p : positions) {
        if (p.z < front + 0.5f) {
            sum = sum + p;
            count += 1.0f;
        }
    }
    return sum * (1.0f / count);
}

Vec3 skin_point(const RenderSkinnedVertex& vertex, std::span<const std::array<float, 16>> palette) {
    Vec3 out{};
    for (std::size_t i = 0; i < 4; ++i) {
        const float w = vertex.weights[i];
        if (w <= 0.0f || vertex.joints[i] >= palette.size()) {
            continue;
        }
        const std::array<float, 16>& m = palette[vertex.joints[i]];
        const Vec3& p = vertex.position;
        out = out + Vec3{m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12],
                         m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
                         m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]} *
                        w;
    }
    return out;
}

Vec3 viewmodel_to_world_eye(const Vec3& eye_point, float viewmodel_vertical_fov,
                            float world_vertical_fov, float* scale) {
    const float k = std::tan(world_vertical_fov * (kPi / 360.0f)) /
                    std::tan(viewmodel_vertical_fov * (kPi / 360.0f));
    if (scale != nullptr) {
        *scale = k;
    }
    return {eye_point.x * k, eye_point.y * k, eye_point.z};
}

} // namespace ose::client
