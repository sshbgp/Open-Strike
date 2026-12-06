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

[[nodiscard]] float support_radius(const Plane& plane, const Vec3& half) {
    return half.x * std::abs(plane.normal.x) + half.y * std::abs(plane.normal.y) +
           half.z * std::abs(plane.normal.z);
}

[[nodiscard]] Vec3 slope_normal(const Slope& slope) {
    const float width = slope.box.max.x - slope.box.min.x;
    if (width <= 0.0001f) {
        return {0.0f, 0.0f, 1.0f};
    }
    return normalized({-slope.rise, 0.0f, width});
}

struct ConvexContact {
    bool valid = false;
    Vec3 normal{};
    float depth = 0.0f;
};

// Returns the nearest face that the hull is overlapping. The support radius
// treats the hull as its exact projection onto each plane, so this also works
// for slanted faces. A face only counts as separating when the whole hull is
// outside it, not merely the hull centre.
[[nodiscard]] bool convex_contact(const ConvexBrush& brush, const Vec3& center, const Vec3& half,
                                  ConvexContact& contact) {
    if (center.x + half.x < brush.bounds.min.x - kContactEpsilon ||
        center.x - half.x > brush.bounds.max.x + kContactEpsilon ||
        center.y + half.y < brush.bounds.min.y - kContactEpsilon ||
        center.y - half.y > brush.bounds.max.y + kContactEpsilon ||
        center.z + half.z < brush.bounds.min.z - kContactEpsilon ||
        center.z - half.z > brush.bounds.max.z + kContactEpsilon) {
        return false;
    }

    float best_depth = 1.0e30f;
    Vec3 best_normal{};
    for (const Plane& plane : brush.planes) {
        const float radius = support_radius(plane, half);
        const float min_support = dot(plane.normal, center) - radius;
        if (min_support > plane.distance + kContactEpsilon) {
            return false;
        }
        const float depth = plane.distance - min_support;
        if (depth < best_depth) {
            best_depth = depth;
            best_normal = plane.normal;
        }
    }
    if (best_depth == 1.0e30f) {
        return false;
    }
    contact.valid = true;
    contact.normal = best_normal;
    contact.depth = std::max(best_depth, 0.0f);
    return true;
}

void record_contact(const ConvexContact& contact, CollisionWorld::MoveResult& result) {
    if (contact.normal.z > 0.7f) {
        result.grounded = true;
        result.ground_normal = contact.normal;
    }
    const Vec3 absolute{std::abs(contact.normal.x), std::abs(contact.normal.y),
                        std::abs(contact.normal.z)};
    if (absolute.x >= absolute.y && absolute.x >= absolute.z) {
        result.hit_x = true;
    } else if (absolute.y >= absolute.z) {
        result.hit_y = true;
    } else {
        result.hit_z = true;
    }
}

[[nodiscard]] bool resolve_convex_overlaps(const std::vector<ConvexBrush>& brushes, Vec3& center,
                                           Vec3& velocity, const Vec3& half,
                                           CollisionWorld::MoveResult& result) {
    bool pushed = false;
    for (const ConvexBrush& brush : brushes) {
        ConvexContact contact;
        if (!convex_contact(brush, center, half, contact)) {
            continue;
        }
        if (contact.depth > 0.0f) {
            center += contact.normal * contact.depth;
        }
        const float normal_speed = dot(velocity, contact.normal);
        if (normal_speed < 0.0f) {
            velocity -= contact.normal * normal_speed;
        }
        record_contact(contact, result);
        pushed = true;
    }
    return pushed;
}

void move_convex(const std::vector<ConvexBrush>& brushes, Vec3& center, Vec3& velocity,
                 const Vec3& delta, const Vec3& half, CollisionWorld::MoveResult& result) {
    if (brushes.empty()) {
        return;
    }

    constexpr float kMaxSubstep = 4.0f;
    const float distance = length(delta);
    const int steps = std::clamp(static_cast<int>(std::ceil(distance / kMaxSubstep)), 1, 16);
    const Vec3 step = delta / static_cast<float>(steps);
    for (int substep = 0; substep < steps; ++substep) {
        center += step;
        for (int iteration = 0; iteration < 4; ++iteration) {
            if (!resolve_convex_overlaps(brushes, center, velocity, half, result)) {
                break;
            }
        }
    }

    // Keep resting contact and ground state stable even when there is no motion.
    for (const ConvexBrush& brush : brushes) {
        ConvexContact contact;
        if (!convex_contact(brush, center, half, contact)) {
            continue;
        }
        record_contact(contact, result);
        if (contact.normal.z > 0.7f) {
            result.ground_normal = contact.normal;
            if (velocity.z < 0.0f) {
                velocity.z = 0.0f;
            }
        }
    }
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
        if (resolve_convex_overlaps(convex_, center, velocity, half_extents, result)) {
            pushed = true;
        }
        if (!pushed) {
            break;
        }
    }

    const Vec3 move_start = center;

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
                result.ground_normal =
                    delta > 0.0f ? Vec3{0.0f, 0.0f, -1.0f} : Vec3{0.0f, 0.0f, 1.0f};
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
        const Vec3 normal = slope_normal(slope);
        if (normal.z < walkable_normal_z_) {
            // Steep surfaces are not floors: push the hull out along the plane and
            // clip the velocity so it slides/surfs instead of sticking.
            const Vec3 top_point{box.min.x, box.min.y, box.max.z};
            const float plane_distance = dot(normal, top_point);
            const float support = support_radius({normal, plane_distance}, half_extents);
            const float depth = plane_distance - (dot(normal, center) - support);
            if (depth > 0.0f) {
                center += normal * depth;
                const float normal_speed = dot(velocity, normal);
                if (normal_speed < 0.0f) {
                    velocity -= normal * normal_speed;
                }
                result.hit_z = true;
            }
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
            result.ground_normal = normal;
            result.hit_z = true;
        } else if (center.z > target_center_z && center.z - target_center_z <= kSlopeSnap &&
                   velocity.z <= 0.0f) {
            center.z = target_center_z;
            result.grounded = true;
            result.ground_normal = normal;
        }
    }

    // Arbitrary convex brushes are resolved after the axis sweep. Replay the
    // displacement from the pre-sweep centre in small substeps so thin brushes
    // cannot be tunnelled through and slanted faces still slide.
    if (!convex_.empty()) {
        Vec3 convex_center = move_start;
        move_convex(convex_, convex_center, velocity, center - move_start, half_extents, result);
        center = convex_center;
    }

    feet_position = {center.x, center.y, center.z - half_extents.z};

    // 3. Ground detection: standing on the plane or on top of a box.
    if (center.z <= ground_z_ + half_extents.z + kGroundEpsilon) {
        result.grounded = true;
        result.ground_normal = {0.0f, 0.0f, 1.0f};
    }
    for (const Aabb& box : boxes_) {
        const Expanded e = expand(box, half_extents);
        const bool horizontally_overlapping =
            center.x >= e.min.x - kGroundEpsilon && center.x <= e.max.x + kGroundEpsilon &&
            center.y >= e.min.y - kGroundEpsilon && center.y <= e.max.y + kGroundEpsilon;
        if (horizontally_overlapping && std::abs(center.z - e.max.z) <= kGroundEpsilon) {
            result.grounded = true;
            result.ground_normal = {0.0f, 0.0f, 1.0f};
        }
    }
    for (const Slope& slope : slopes_) {
        const Aabb& box = slope.box;
        const float width = box.max.x - box.min.x;
        if (width <= 0.0001f || center.x < box.min.x || center.x > box.max.x ||
            center.y < box.min.y || center.y > box.max.y) {
            continue;
        }
        const Vec3 normal = slope_normal(slope);
        if (normal.z < walkable_normal_z_) {
            continue;
        }
        const float t = std::clamp((center.x - box.min.x) / width, 0.0f, 1.0f);
        const float surface = box.max.z + slope.rise * t;
        if (std::abs(center.z - (surface + half_extents.z)) <= kGroundEpsilon) {
            result.grounded = true;
            result.ground_normal = normal;
        }
    }
    for (const ConvexBrush& brush : convex_) {
        ConvexContact contact;
        if (convex_contact(brush, center, half_extents, contact) && contact.normal.z > 0.7f) {
            result.grounded = true;
            result.ground_normal = contact.normal;
        }
    }

    if (result.grounded && velocity.z < 0.0f) {
        velocity.z = 0.0f;
    }
    result.stuck = hull_overlaps_solid(feet_position, half_extents);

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
    for (const ConvexBrush& brush : convex_) {
        ConvexContact contact;
        if (convex_contact(brush, center, half_extents, contact) && contact.depth > 0.0f) {
            return true;
        }
    }
    return false;
}

float CollisionWorld::floor_height(float x, float y, float from_z) const {
    float best = ground_z_;
    const auto consider = [&](float z) {
        if (z <= from_z && z > best) {
            best = z;
        }
    };
    for (const Aabb& box : boxes_) {
        if (x >= box.min.x && x <= box.max.x && y >= box.min.y && y <= box.max.y) {
            consider(box.max.z);
        }
    }
    for (const Slope& slope : slopes_) {
        const Aabb& box = slope.box;
        if (x >= box.min.x && x <= box.max.x && y >= box.min.y && y <= box.max.y) {
            const float width = std::max(box.max.x - box.min.x, 1e-3f);
            consider(box.max.z + slope.rise * std::clamp((x - box.min.x) / width, 0.0f, 1.0f));
        }
    }
    // Convex brush: the vertical line enters through the lowest upward-facing plane above it and
    // must be inside every side plane.
    for (const ConvexBrush& brush : convex_) {
        if (x < brush.bounds.min.x || x > brush.bounds.max.x || y < brush.bounds.min.y ||
            y > brush.bounds.max.y) {
            continue;
        }
        float top = brush.bounds.max.z;
        float bottom = brush.bounds.min.z;
        bool inside = true;
        for (const Plane& plane : brush.planes) {
            const float side = plane.distance - plane.normal.x * x - plane.normal.y * y;
            if (std::abs(plane.normal.z) < 1e-4f) {
                inside = inside && side >= -0.01f;
            } else if (plane.normal.z > 0.0f) {
                top = std::min(top, side / plane.normal.z);
            } else {
                bottom = std::max(bottom, side / plane.normal.z);
            }
        }
        if (inside && top >= bottom) {
            consider(top);
        }
    }
    return best;
}

} // namespace ose
