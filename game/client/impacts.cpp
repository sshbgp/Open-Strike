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

} // namespace ose::client
