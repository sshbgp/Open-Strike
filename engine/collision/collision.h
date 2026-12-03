#pragma once

#include "engine/core/math.h"

#include <vector>

namespace ose {

struct Aabb {
    Vec3 min;
    Vec3 max;
};

// Axis-aligned static collision world used by the headless simulation.
//
// Convention: a player's position is the centre of the *feet*, and the hull
// extends from position.z to position.z + 2 * half_extents.z.
//
// Collision uses swept AABBs; convex brush collision is not implemented.
class CollisionWorld {
  public:
    void set_ground_height(float z) {
        ground_z_ = z;
    }
    [[nodiscard]] float ground_height() const {
        return ground_z_;
    }

    void add_box(const Aabb& box) {
        boxes_.push_back(box);
    }
    void clear_boxes() {
        boxes_.clear();
    }
    [[nodiscard]] const std::vector<Aabb>& boxes() const {
        return boxes_;
    }

    struct MoveResult {
        bool hit_x = false;
        bool hit_y = false;
        bool hit_z = false;
        bool grounded = false;
    };

    // Sweeps the hull along the velocity for dt seconds, resolving collisions
    // axis-by-axis (X, then Y, then Z). Modifies position and velocity in place.
    MoveResult move_hull(Vec3& feet_position, Vec3& velocity, const Vec3& half_extents,
                         float dt) const;

    [[nodiscard]] bool hull_overlaps_solid(const Vec3& feet_position,
                                           const Vec3& half_extents) const;

  private:
    [[nodiscard]] Vec3 hull_center(const Vec3& feet_position, const Vec3& half_extents) const {
        return {feet_position.x, feet_position.y, feet_position.z + half_extents.z};
    }

    std::vector<Aabb> boxes_;
    float ground_z_ = 0.0f;
};

} // namespace ose
