#pragma once

#include "engine/core/math.h"

#include <vector>

namespace ose {

struct Aabb {
    Vec3 min;
    Vec3 max;
};

// Axis-aligned wedge with a top surface rising along +X. `rise` is the total
// height difference from the min-X edge to the max-X edge.
struct Slope {
    Aabb box;
    float rise = 0.0f;
};

// Arbitrary convex solid described by outward-facing half-spaces. `bounds` is
// only an acceleration/bounds hint; collision uses the plane list directly.
struct ConvexBrush {
    Aabb bounds;
    std::vector<Plane> planes;
};

// Axis-aligned static collision world used by the headless simulation.
//
// Convention: a player's position is the centre of the *feet*, and the hull
// extends from position.z to position.z + 2 * half_extents.z.
//
// Collision uses swept AABBs for boxes; arbitrary convex brushes use iterative
// substeps and plane projection to prevent tunnelling and support sliding.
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
    void add_slope(const Aabb& box, float rise) {
        slopes_.push_back({box, rise});
    }
    void set_walkable_normal_z(float normal_z) {
        walkable_normal_z_ = normal_z < 0.1f ? 0.1f : (normal_z > 1.0f ? 1.0f : normal_z);
    }
    [[nodiscard]] float walkable_normal_z() const {
        return walkable_normal_z_;
    }
    void add_convex(const Aabb& bounds, const std::vector<Plane>& planes) {
        if (planes.size() >= 4) {
            convex_.push_back({bounds, planes});
        }
    }
    // Removes boxes added after the first `count` (temporary obstacles); keeps capacity.
    void truncate_boxes(std::size_t count) {
        if (count < boxes_.size()) {
            boxes_.resize(count);
        }
    }
    void clear_boxes() {
        boxes_.clear();
        slopes_.clear();
        convex_.clear();
    }
    [[nodiscard]] const std::vector<Aabb>& boxes() const {
        return boxes_;
    }
    [[nodiscard]] const std::vector<Slope>& slopes() const {
        return slopes_;
    }
    [[nodiscard]] const std::vector<ConvexBrush>& convex_brushes() const {
        return convex_;
    }
    // Highest solid surface under (x, y) at or below `from_z` (a vertical probe), or the world
    // ground height if nothing is hit. Used to plant feet on stairs and slopes.
    [[nodiscard]] float floor_height(float x, float y, float from_z) const;

    struct MoveResult {
        bool hit_x = false;
        bool hit_y = false;
        bool hit_z = false;
        bool grounded = false;
        bool stuck = false;
        Vec3 ground_normal{0.0f, 0.0f, 1.0f};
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
    std::vector<Slope> slopes_;
    std::vector<ConvexBrush> convex_;
    float ground_z_ = 0.0f;
    float walkable_normal_z_ = 0.7f;
};

} // namespace ose
