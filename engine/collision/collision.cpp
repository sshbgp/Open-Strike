#include "engine/collision/collision.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ose {
namespace {

constexpr float kContactEpsilon = 1.0e-4f;
constexpr float kGroundEpsilon = 0.05f;

struct Expanded {
    Vec3 min;
    Vec3 max;
};

[[nodiscard]] Expanded expand(const Aabb& box, const Vec3& half) {
    return {box.min - half, box.max + half};
}

} // namespace

CollisionWorld::MoveResult CollisionWorld::move_hull(Vec3& feet_position, Vec3& velocity,
                                                     const Vec3& half_extents, float dt) const {
    MoveResult result{};
    Vec3 center = hull_center(feet_position, half_extents);

    // 1. Depenetrate if the hull starts inside a solid (e.g. spawned slightly
    //    overlapping). Push out along the least-penetrating axis.
    for (int iteration = 0; iteration < 4; ++iteration) {
        bool pushed = false;
        for (const Aabb& box : boxes_) {
            const Expanded e = expand(box, half_extents);
            const bool inside = center.x > e.min.x && center.x < e.max.x && center.y > e.min.y &&
                                center.y < e.max.y && center.z > e.min.z && center.z < e.max.z;
            if (!inside) {
                continue;
            }

            std::array<float, 6> penetration{center.x - e.min.x, e.max.x - center.x,
                                             center.y - e.min.y, e.max.y - center.y,
                                             center.z - e.min.z, e.max.z - center.z};

            // Pick the smallest escape distance across all six faces.
            int best = 0;
            for (int i = 1; i < 6; ++i) {
                if (penetration[static_cast<std::size_t>(i)] <
                    penetration[static_cast<std::size_t>(best)]) {
                    best = i;
                }
            }

            const int axis = best / 2;
            const bool positive = (best % 2) == 0;
            if (positive) {
                center[static_cast<std::size_t>(axis)] = (axis == 0   ? e.min.x
                                                          : axis == 1 ? e.min.y
                                                                      : e.min.z);
            } else {
                center[static_cast<std::size_t>(axis)] = (axis == 0   ? e.max.x
                                                          : axis == 1 ? e.max.y
                                                                      : e.max.z);
            }
            velocity[static_cast<std::size_t>(axis)] = 0.0f;
            pushed = true;
        }
        if (!pushed) {
            break;
        }
    }

    // 2. Sweep each axis independently.
    for (int axis = 0; axis < 3; ++axis) {
        const auto a = static_cast<std::size_t>(axis);
        const float delta = velocity[a] * dt;
        if (std::abs(delta) < kContactEpsilon) {
            continue;
        }

        float best_t = 1.0f;
        bool blocked = false;

        // Infinite ground plane at ground_z_.
        if (axis == 2 && delta < 0.0f) {
            const float plane = ground_z_ + half_extents.z;
            if (center.z >= plane - kContactEpsilon && center.z + delta < plane) {
                const float t = (plane - center.z) / delta;
                if (t >= 0.0f && t < best_t) {
                    best_t = t;
                    blocked = true;
                }
            }
        }

        for (const Aabb& box : boxes_) {
            const Expanded e = expand(box, half_extents);

            bool overlap_other = true;
            for (int other = 0; other < 3; ++other) {
                if (other == axis) {
                    continue;
                }
                const auto o = static_cast<std::size_t>(other);
                if (center[o] < e.min[o] - kContactEpsilon ||
                    center[o] > e.max[o] + kContactEpsilon) {
                    overlap_other = false;
                    break;
                }
            }
            if (!overlap_other) {
                continue;
            }

            // Moving in +axis approaches the box's min face; moving in -axis
            // approaches its max face. Using the wrong face here causes the hull
            // to enter the solid and rely on depenetration (or tunnel entirely).
            if (delta > 0.0f) {
                if (center[a] <= e.min[a] + kContactEpsilon && center[a] + delta > e.min[a]) {
                    const float t = (e.min[a] - center[a]) / delta;
                    if (t >= 0.0f && t < best_t) {
                        best_t = t;
                        blocked = true;
                    }
                }
            } else {
                if (center[a] >= e.max[a] - kContactEpsilon && center[a] + delta < e.max[a]) {
                    const float t = (e.max[a] - center[a]) / delta;
                    if (t >= 0.0f && t < best_t) {
                        best_t = t;
                        blocked = true;
                    }
                }
            }
        }

        center[a] += delta * best_t;
        if (blocked) {
            velocity[a] = 0.0f;
            if (axis == 0) {
                result.hit_x = true;
            }
            if (axis == 1) {
                result.hit_y = true;
            }
            if (axis == 2) {
                result.hit_z = true;
            }
        }
    }

    // Sloped surfaces are handled after horizontal movement. A wedge raises the
    // hull while walking uphill and catches a falling hull within a small snap
    // distance, without turning the whole wedge into an AABB wall.
    constexpr float kSlopeSnap = 16.0f;
    for (const Slope& slope : slopes_) {
        const Aabb& box = slope.box;
        const float width = box.max.x - box.min.x;
        if (width <= 0.0001f || center.x < box.min.x || center.x > box.max.x ||
            center.y < box.min.y || center.y > box.max.y) {
            continue;
        }
        const float t = std::clamp((center.x - box.min.x) / width, 0.0f, 1.0f);
        const float surface = box.max.z + slope.rise * t;
        const float target_center_z = surface + half_extents.z;
        if (center.z < target_center_z && center.z + half_extents.z >= box.min.z) {
            center.z = target_center_z;
            if (velocity.z < 0.0f) {
                velocity.z = 0.0f;
            }
            result.grounded = true;
            result.hit_z = true;
        } else if (center.z > target_center_z && center.z - target_center_z <= kSlopeSnap &&
                   velocity.z <= 0.0f) {
            center.z = target_center_z;
            result.grounded = true;
        }
    }

    feet_position = {center.x, center.y, center.z - half_extents.z};

    // 3. Ground detection: standing on the plane or on top of a box.
    if (center.z <= ground_z_ + half_extents.z + kGroundEpsilon) {
        result.grounded = true;
    }
    for (const Aabb& box : boxes_) {
        const Expanded e = expand(box, half_extents);
        const bool horizontally_overlapping =
            center.x >= e.min.x - kGroundEpsilon && center.x <= e.max.x + kGroundEpsilon &&
            center.y >= e.min.y - kGroundEpsilon && center.y <= e.max.y + kGroundEpsilon;
        if (horizontally_overlapping && std::abs(center.z - e.max.z) <= kGroundEpsilon) {
            result.grounded = true;
        }
    }
    for (const Slope& slope : slopes_) {
        const Aabb& box = slope.box;
        const float width = box.max.x - box.min.x;
        if (width <= 0.0001f || center.x < box.min.x || center.x > box.max.x ||
            center.y < box.min.y || center.y > box.max.y) {
            continue;
        }
        const float t = std::clamp((center.x - box.min.x) / width, 0.0f, 1.0f);
        const float surface = box.max.z + slope.rise * t;
        if (std::abs(center.z - (surface + half_extents.z)) <= kGroundEpsilon) {
            result.grounded = true;
        }
    }

    if (result.grounded && velocity.z < 0.0f) {
        velocity.z = 0.0f;
    }

    return result;
}

bool CollisionWorld::hull_overlaps_solid(const Vec3& feet_position,
                                         const Vec3& half_extents) const {
    const Vec3 center = hull_center(feet_position, half_extents);
    if (center.z - half_extents.z < ground_z_ - kContactEpsilon) {
        return true;
    }
    for (const Aabb& box : boxes_) {
        const Expanded e = expand(box, half_extents);
        if (center.x > e.min.x && center.x < e.max.x && center.y > e.min.y && center.y < e.max.y &&
            center.z > e.min.z && center.z < e.max.z) {
            return true;
        }
    }
    for (const Slope& slope : slopes_) {
        const Aabb& box = slope.box;
        const float width = box.max.x - box.min.x;
        if (width <= 0.0001f || center.x < box.min.x || center.x > box.max.x ||
            center.y < box.min.y || center.y > box.max.y) {
            continue;
        }
        const float t = std::clamp((center.x - box.min.x) / width, 0.0f, 1.0f);
        const float surface = box.max.z + slope.rise * t;
        if (center.z - half_extents.z < surface && center.z + half_extents.z > box.min.z) {
            return true;
        }
    }
    return false;
}

} // namespace ose
