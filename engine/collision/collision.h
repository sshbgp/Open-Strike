#pragma once

#include "engine/collision/aabb_bvh.h"
#include "engine/core/math.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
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

// BVH primitive bounds. Runtime builds and compiled-map builds both use these, so a stored tree
// matches the one the world would build itself.
[[nodiscard]] inline BvhBounds box_bvh_bounds(const Aabb& box) {
    return {box.min, box.max};
}
[[nodiscard]] inline BvhBounds slope_bvh_bounds(const Slope& slope) {
    const float top = slope.box.max.z + slope.rise;
    return {{slope.box.min.x, slope.box.min.y, std::min(slope.box.min.z, top)},
            {slope.box.max.x, slope.box.max.y, std::max(slope.box.max.z, top)}};
}
[[nodiscard]] inline BvhBounds convex_bvh_bounds(const ConvexBrush& brush) {
    return {brush.bounds.min, brush.bounds.max};
}

// The three static trees (boxes, slopes, convex brushes) over one world's lists, in list order.
struct StaticBvhs {
    AabbBvh boxes;
    AabbBvh slopes;
    AabbBvh convex;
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
    void reserve_boxes(std::size_t count) {
        boxes_.reserve(count);
    }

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
            if (count < box_bvh_count_) {
                box_bvh_count_ = 0;
                box_bvh_.clear();
            }
        }
    }
    void clear_boxes() {
        boxes_.clear();
        slopes_.clear();
        convex_.clear();
        box_bvh_count_ = 0;
        box_bvh_.clear();
        slope_bvh_count_ = 0;
        slope_bvh_.clear();
        convex_bvh_count_ = 0;
        convex_bvh_.clear();
    }
    // Pre-builds the static BVH indices for boxes, slopes, and convex brushes.
    void build_bvh() const;
    // Trees over the current lists, built whatever their size (the compiled BVH section stores
    // them).
    [[nodiscard]] StaticBvhs build_static_bvhs() const;
    // Installs trees built over these lists, in this order. False if the counts differ or the
    // BVH is disabled.
    [[nodiscard]] bool adopt_static_bvhs(StaticBvhs&& bvhs);
    // false = every query is brute force over the lists: the reference for equivalence tests.
    void set_bvh_enabled(bool enabled);
    [[nodiscard]] bool bvh_enabled() const {
        return bvh_enabled_;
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
    // True when the segment touches any solid (boxes, convex brushes, slopes). Exact, not a
    // sampled test. Used by the lightmap baker for shadow rays.
    [[nodiscard]] bool segment_blocked(const Vec3& from, const Vec3& to) const;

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

    void ensure_bvh() const;

    std::vector<Aabb> boxes_;
    std::vector<Slope> slopes_;
    std::vector<ConvexBrush> convex_;
    mutable AabbBvh box_bvh_;
    mutable std::size_t box_bvh_count_ = 0;
    mutable AabbBvh slope_bvh_;
    mutable std::size_t slope_bvh_count_ = 0;
    mutable AabbBvh convex_bvh_;
    mutable std::size_t convex_bvh_count_ = 0;
    float ground_z_ = 0.0f;
    float walkable_normal_z_ = 0.7f;
    bool bvh_enabled_ = true;
};

// Stable fingerprint of the static collision (ground, boxes, slopes, convex planes).
// The server sends it in the welcome; a client with different geometry is refused.
// Dynamic player boxes must not be in `world` when this is called.
[[nodiscard]] inline uint32_t collision_fingerprint(const CollisionWorld& world) {
    uint32_t hash = 2166136261u;
    const auto mix = [&hash](uint32_t value) { hash = (hash ^ value) * 16777619u; };
    const auto mix_float = [&mix](float value) { mix(std::bit_cast<uint32_t>(value)); };
    const auto mix_vec = [&mix_float](const Vec3& v) {
        mix_float(v.x);
        mix_float(v.y);
        mix_float(v.z);
    };
    const auto mix_aabb = [&mix_vec](const Aabb& box) {
        mix_vec(box.min);
        mix_vec(box.max);
    };
    mix_float(world.ground_height());
    mix_float(world.walkable_normal_z());
    mix(static_cast<uint32_t>(world.boxes().size()));
    for (const Aabb& box : world.boxes()) {
        mix_aabb(box);
    }
    mix(static_cast<uint32_t>(world.slopes().size()));
    for (const Slope& slope : world.slopes()) {
        mix_aabb(slope.box);
        mix_float(slope.rise);
    }
    mix(static_cast<uint32_t>(world.convex_brushes().size()));
    for (const ConvexBrush& brush : world.convex_brushes()) {
        mix_aabb(brush.bounds);
        mix(static_cast<uint32_t>(brush.planes.size()));
        for (const Plane& plane : brush.planes) {
            mix_vec(plane.normal);
            mix_float(plane.distance);
        }
    }
    return hash == 0 ? 1u : hash; // 0 is reserved for "client is not checking"
}

} // namespace ose
