#include "engine/collision/collision.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ose {
namespace {

constexpr float kContactEpsilon = 1.0e-4f;
constexpr float kGroundEpsilon = 0.05f;
constexpr std::size_t kBvhThreshold = 16;
constexpr std::size_t kMaxDynamicBoxTail = 64;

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

template <typename Fn>
void for_each_convex_in(const std::vector<ConvexBrush>& brushes, const AabbBvh& bvh,
                        std::size_t bvh_count, const Vec3& qmin, const Vec3& qmax, Fn&& fn) {
    if (bvh_count > 0) {
        bvh.query_aabb(qmin, qmax, [&](uint32_t idx) { return fn(brushes[idx]); });
        for (std::size_t i = bvh_count; i < brushes.size(); ++i) {
            if (!fn(brushes[i])) {
                return;
            }
        }
        return;
    }
    for (const ConvexBrush& brush : brushes) {
        if (!fn(brush)) {
            return;
        }
    }
}

[[nodiscard]] bool resolve_convex_overlaps(const std::vector<ConvexBrush>& brushes,
                                           const AabbBvh& bvh, std::size_t bvh_count, Vec3& center,
                                           Vec3& velocity, const Vec3& half,
                                           CollisionWorld::MoveResult& result) {
    bool pushed = false;
    const Vec3 margin{half.x + kContactEpsilon, half.y + kContactEpsilon, half.z + kContactEpsilon};
    for_each_convex_in(brushes, bvh, bvh_count, center - margin, center + margin,
                       [&](const ConvexBrush& brush) {
                           ConvexContact contact;
                           if (!convex_contact(brush, center, half, contact)) {
                               return true;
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
                           return true;
                       });
    return pushed;
}

void move_convex(const std::vector<ConvexBrush>& brushes, const AabbBvh& bvh, std::size_t bvh_count,
                 Vec3& center, Vec3& velocity, const Vec3& delta, const Vec3& half,
                 CollisionWorld::MoveResult& result) {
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
            if (!resolve_convex_overlaps(brushes, bvh, bvh_count, center, velocity, half, result)) {
                break;
            }
        }
    }

    // Keep resting contact and ground state stable even when there is no motion.
    const Vec3 margin{half.x + kContactEpsilon, half.y + kContactEpsilon, half.z + kContactEpsilon};
    for_each_convex_in(brushes, bvh, bvh_count, center - margin, center + margin,
                       [&](const ConvexBrush& brush) {
                           ConvexContact contact;
                           if (!convex_contact(brush, center, half, contact)) {
                               return true;
                           }
                           record_contact(contact, result);
                           if (contact.normal.z > 0.7f) {
                               result.ground_normal = contact.normal;
                               if (velocity.z < 0.0f) {
                                   velocity.z = 0.0f;
                               }
                           }
                           return true;
                       });
}

} // namespace

void CollisionWorld::build_bvh() const {
    if (boxes_.size() >= kBvhThreshold) {
        box_bvh_.build(boxes_.size(),
                       [this](uint32_t i) { return BvhBounds{boxes_[i].min, boxes_[i].max}; });
        box_bvh_count_ = boxes_.size();
    } else {
        box_bvh_.clear();
        box_bvh_count_ = 0;
    }
    if (slopes_.size() >= kBvhThreshold) {
        slope_bvh_.build(slopes_.size(), [this](uint32_t i) {
            const Slope& s = slopes_[i];
            const float top = s.box.max.z + s.rise;
            return BvhBounds{{s.box.min.x, s.box.min.y, std::min(s.box.min.z, top)},
                             {s.box.max.x, s.box.max.y, std::max(s.box.max.z, top)}};
        });
        slope_bvh_count_ = slopes_.size();
    } else {
        slope_bvh_.clear();
        slope_bvh_count_ = 0;
    }
    if (convex_.size() >= kBvhThreshold) {
        convex_bvh_.build(convex_.size(), [this](uint32_t i) {
            return BvhBounds{convex_[i].bounds.min, convex_[i].bounds.max};
        });
        convex_bvh_count_ = convex_.size();
    } else {
        convex_bvh_.clear();
        convex_bvh_count_ = 0;
    }
}

void CollisionWorld::ensure_bvh() const {
    if ((box_bvh_count_ == 0 && boxes_.size() >= kBvhThreshold) ||
        (box_bvh_count_ > 0 && boxes_.size() > box_bvh_count_ + kMaxDynamicBoxTail)) {
        box_bvh_.build(boxes_.size(),
                       [this](uint32_t i) { return BvhBounds{boxes_[i].min, boxes_[i].max}; });
        box_bvh_count_ = boxes_.size();
    }
    if (slope_bvh_count_ != slopes_.size() && slopes_.size() >= kBvhThreshold) {
        slope_bvh_.build(slopes_.size(), [this](uint32_t i) {
            const Slope& s = slopes_[i];
            const float top = s.box.max.z + s.rise;
            return BvhBounds{{s.box.min.x, s.box.min.y, std::min(s.box.min.z, top)},
                             {s.box.max.x, s.box.max.y, std::max(s.box.max.z, top)}};
        });
        slope_bvh_count_ = slopes_.size();
    }
    if (convex_bvh_count_ != convex_.size() && convex_.size() >= kBvhThreshold) {
        convex_bvh_.build(convex_.size(), [this](uint32_t i) {
            return BvhBounds{convex_[i].bounds.min, convex_[i].bounds.max};
        });
        convex_bvh_count_ = convex_.size();
    }
}

CollisionWorld::MoveResult CollisionWorld::move_hull(Vec3& feet_position, Vec3& velocity,
                                                     const Vec3& half_extents, float dt) const {
    ensure_bvh();
    MoveResult result{};
    Vec3 center = hull_center(feet_position, half_extents);
    const auto visit_boxes = [&](const Vec3& qmin, const Vec3& qmax, auto&& fn) {
        if (box_bvh_count_ > 0) {
            box_bvh_.query_aabb(qmin, qmax, [&](uint32_t idx) { return fn(boxes_[idx]); });
            for (std::size_t i = box_bvh_count_; i < boxes_.size(); ++i) {
                if (!fn(boxes_[i])) {
                    return;
                }
            }
            return;
        }
        for (const Aabb& box : boxes_) {
            if (!fn(box)) {
                return;
            }
        }
    };
    const auto visit_slopes = [&](const Vec3& qmin, const Vec3& qmax, auto&& fn) {
        if (slope_bvh_count_ > 0) {
            slope_bvh_.query_aabb(qmin, qmax, [&](uint32_t idx) { return fn(slopes_[idx]); });
            for (std::size_t i = slope_bvh_count_; i < slopes_.size(); ++i) {
                if (!fn(slopes_[i])) {
                    return;
                }
            }
            return;
        }
        for (const Slope& slope : slopes_) {
            if (!fn(slope)) {
                return;
            }
        }
    };

    // 1. Depenetrate if the hull starts inside a solid (e.g. spawned slightly
    //    overlapping). Push out along the least-penetrating axis.
    for (int iteration = 0; iteration < 4; ++iteration) {
        bool pushed = false;
        const Vec3 margin{half_extents.x + kContactEpsilon, half_extents.y + kContactEpsilon,
                          half_extents.z + kContactEpsilon};
        visit_boxes(center - margin, center + margin, [&](const Aabb& box) {
            const Expanded e = expand(box, half_extents);
            const bool inside = center.x > e.min.x && center.x < e.max.x && center.y > e.min.y &&
                                center.y < e.max.y && center.z > e.min.z && center.z < e.max.z;
            if (!inside) {
                return true;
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
            return true;
        });
        if (resolve_convex_overlaps(convex_, convex_bvh_, convex_bvh_count_, center, velocity,
                                    half_extents, result)) {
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

        Vec3 qmin = center - half_extents - Vec3{kContactEpsilon, kContactEpsilon, kContactEpsilon};
        Vec3 qmax = center + half_extents + Vec3{kContactEpsilon, kContactEpsilon, kContactEpsilon};
        if (delta > 0.0f) {
            qmax[a] += delta;
        } else {
            qmin[a] += delta;
        }
        visit_boxes(qmin, qmax, [&](const Aabb& box) {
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
                return true;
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
            return true;
        });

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
    const Vec3 slope_qmin{center.x - half_extents.x, center.y - half_extents.y,
                          center.z - half_extents.z - kSlopeSnap};
    const Vec3 slope_qmax{center.x + half_extents.x, center.y + half_extents.y,
                          center.z + half_extents.z};
    visit_slopes(slope_qmin, slope_qmax, [&](const Slope& slope) {
        const Aabb& box = slope.box;
        const float width = box.max.x - box.min.x;
        if (width <= 0.0001f || center.x < box.min.x || center.x > box.max.x ||
            center.y < box.min.y || center.y > box.max.y) {
            return true;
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
            return true;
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
        return true;
    });

    // Arbitrary convex brushes are resolved after the axis sweep. Replay the
    // displacement from the pre-sweep centre in small substeps so thin brushes
    // cannot be tunnelled through and slanted faces still slide.
    if (!convex_.empty()) {
        Vec3 convex_center = move_start;
        move_convex(convex_, convex_bvh_, convex_bvh_count_, convex_center, velocity,
                    center - move_start, half_extents, result);
        center = convex_center;
    }

    feet_position = {center.x, center.y, center.z - half_extents.z};

    // 3. Ground detection: standing on the plane or on top of a box.
    if (center.z <= ground_z_ + half_extents.z + kGroundEpsilon) {
        result.grounded = true;
        result.ground_normal = {0.0f, 0.0f, 1.0f};
    }
    const Vec3 ground_margin{half_extents.x + kGroundEpsilon, half_extents.y + kGroundEpsilon,
                             half_extents.z + kGroundEpsilon};
    visit_boxes(center - ground_margin, center + ground_margin, [&](const Aabb& box) {
        const Expanded e = expand(box, half_extents);
        const bool horizontally_overlapping =
            center.x >= e.min.x - kGroundEpsilon && center.x <= e.max.x + kGroundEpsilon &&
            center.y >= e.min.y - kGroundEpsilon && center.y <= e.max.y + kGroundEpsilon;
        if (horizontally_overlapping && std::abs(center.z - e.max.z) <= kGroundEpsilon) {
            result.grounded = true;
            result.ground_normal = {0.0f, 0.0f, 1.0f};
        }
        return true;
    });
    visit_slopes(center - ground_margin, center + ground_margin, [&](const Slope& slope) {
        const Aabb& box = slope.box;
        const float width = box.max.x - box.min.x;
        if (width <= 0.0001f || center.x < box.min.x || center.x > box.max.x ||
            center.y < box.min.y || center.y > box.max.y) {
            return true;
        }
        const Vec3 normal = slope_normal(slope);
        if (normal.z < walkable_normal_z_) {
            return true;
        }
        const float t = std::clamp((center.x - box.min.x) / width, 0.0f, 1.0f);
        const float surface = box.max.z + slope.rise * t;
        if (std::abs(center.z - (surface + half_extents.z)) <= kGroundEpsilon) {
            result.grounded = true;
            result.ground_normal = normal;
        }
        return true;
    });
    for_each_convex_in(convex_, convex_bvh_, convex_bvh_count_, center - ground_margin,
                       center + ground_margin, [&](const ConvexBrush& brush) {
                           ConvexContact contact;
                           if (convex_contact(brush, center, half_extents, contact) &&
                               contact.normal.z > 0.7f) {
                               result.grounded = true;
                               result.ground_normal = contact.normal;
                           }
                           return true;
                       });

    if (result.grounded && velocity.z < 0.0f) {
        velocity.z = 0.0f;
    }
    result.stuck = hull_overlaps_solid(feet_position, half_extents);

    return result;
}

bool CollisionWorld::hull_overlaps_solid(const Vec3& feet_position,
                                         const Vec3& half_extents) const {
    ensure_bvh();
    const Vec3 center = hull_center(feet_position, half_extents);
    if (center.z - half_extents.z < ground_z_ - kContactEpsilon) {
        return true;
    }
    const Vec3 margin{half_extents.x + kContactEpsilon, half_extents.y + kContactEpsilon,
                      half_extents.z + kContactEpsilon};
    const Vec3 qmin = center - margin;
    const Vec3 qmax = center + margin;
    bool overlaps = false;
    const auto check_box = [&](const Aabb& box) {
        const Expanded e = expand(box, half_extents);
        if (center.x > e.min.x && center.x < e.max.x && center.y > e.min.y && center.y < e.max.y &&
            center.z > e.min.z && center.z < e.max.z) {
            overlaps = true;
            return false;
        }
        return true;
    };
    if (box_bvh_count_ > 0) {
        box_bvh_.query_aabb(qmin, qmax, [&](uint32_t idx) { return check_box(boxes_[idx]); });
        if (!overlaps) {
            for (std::size_t i = box_bvh_count_; i < boxes_.size(); ++i) {
                if (!check_box(boxes_[i])) {
                    break;
                }
            }
        }
    } else {
        for (const Aabb& box : boxes_) {
            if (!check_box(box)) {
                break;
            }
        }
    }
    if (overlaps) {
        return true;
    }

    const auto check_slope = [&](const Slope& slope) {
        const Aabb& box = slope.box;
        const float width = box.max.x - box.min.x;
        if (width <= 0.0001f || center.x < box.min.x || center.x > box.max.x ||
            center.y < box.min.y || center.y > box.max.y) {
            return true;
        }
        const float t = std::clamp((center.x - box.min.x) / width, 0.0f, 1.0f);
        const float surface = box.max.z + slope.rise * t;
        if (center.z - half_extents.z < surface && center.z + half_extents.z > box.min.z) {
            overlaps = true;
            return false;
        }
        return true;
    };
    if (slope_bvh_count_ > 0) {
        slope_bvh_.query_aabb(qmin, qmax, [&](uint32_t idx) { return check_slope(slopes_[idx]); });
    } else {
        for (const Slope& slope : slopes_) {
            if (!check_slope(slope)) {
                break;
            }
        }
    }
    if (overlaps) {
        return true;
    }

    for_each_convex_in(
        convex_, convex_bvh_, convex_bvh_count_, qmin, qmax, [&](const ConvexBrush& brush) {
            ConvexContact contact;
            if (convex_contact(brush, center, half_extents, contact) && contact.depth > 0.0f) {
                overlaps = true;
                return false;
            }
            return true;
        });
    return overlaps;
}

float CollisionWorld::floor_height(float x, float y, float from_z) const {
    ensure_bvh();
    float best = ground_z_;
    const auto consider = [&](float z) {
        if (z <= from_z && z > best) {
            best = z;
        }
    };
    const Vec3 qmin{x - kContactEpsilon, y - kContactEpsilon, -1.0e30f};
    const Vec3 qmax{x + kContactEpsilon, y + kContactEpsilon, from_z + kContactEpsilon};
    const auto check_box = [&](const Aabb& box) {
        if (x >= box.min.x && x <= box.max.x && y >= box.min.y && y <= box.max.y) {
            consider(box.max.z);
        }
        return true;
    };
    if (box_bvh_count_ > 0) {
        box_bvh_.query_aabb(qmin, qmax, [&](uint32_t idx) { return check_box(boxes_[idx]); });
        for (std::size_t i = box_bvh_count_; i < boxes_.size(); ++i) {
            check_box(boxes_[i]);
        }
    } else {
        for (const Aabb& box : boxes_) {
            check_box(box);
        }
    }
    const auto check_slope = [&](const Slope& slope) {
        const Aabb& box = slope.box;
        if (x >= box.min.x && x <= box.max.x && y >= box.min.y && y <= box.max.y) {
            const float width = std::max(box.max.x - box.min.x, 1e-3f);
            consider(box.max.z + slope.rise * std::clamp((x - box.min.x) / width, 0.0f, 1.0f));
        }
        return true;
    };
    if (slope_bvh_count_ > 0) {
        slope_bvh_.query_aabb(qmin, qmax, [&](uint32_t idx) { return check_slope(slopes_[idx]); });
    } else {
        for (const Slope& slope : slopes_) {
            check_slope(slope);
        }
    }
    // Convex brush: the vertical line enters through the lowest upward-facing plane above it and
    // must be inside every side plane.
    for_each_convex_in(
        convex_, convex_bvh_, convex_bvh_count_, qmin, qmax, [&](const ConvexBrush& brush) {
            if (x < brush.bounds.min.x || x > brush.bounds.max.x || y < brush.bounds.min.y ||
                y > brush.bounds.max.y) {
                return true;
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
            return true;
        });
    return best;
}

} // namespace ose
