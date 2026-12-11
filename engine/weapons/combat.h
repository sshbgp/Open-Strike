#pragma once

#include "engine/collision/aabb_bvh.h"
#include "engine/collision/collision.h"
#include "engine/weapons/weapon.h"
#include "engine/weapons/weapon_def.h"

#include <array>
#include <span>
#include <vector>

namespace ose {

struct StaticMaterialBox {
    Aabb box;                  // bounds; the solid itself when `planes` is empty
    std::vector<Plane> planes; // convex solid (outward normals, inside: dot(n, p) <= d)
    float resistance = 1.0f;   // 0 = paper, higher = stops bullets faster
};

struct HitboxSet {
    std::array<Aabb, static_cast<std::size_t>(HitGroup::count)> boxes{};
};

struct CombatTarget {
    int id = 0;
    HitboxSet hitboxes{};
    float health = 100.0f;
    float armor = 0.0f;
    bool helmet = false; // headshots ignore armor unless this is set
    bool alive = true;
    float damage_taken_scale = 1.0f; // < 1 for teammates (friendly fire is reduced)
};

struct WallHit {
    bool hit = false;
    float t_enter = 0.0f;
    float t_exit = 0.0f;
    float resistance = 1.0f;
};

// Static BVH over `StaticMaterialBox` walls so line-of-sight and penetration raycasts avoid
// scanning every brush linearly. Zero allocations during queries.
class WallBvh {
  public:
    void build(std::span<const StaticMaterialBox> walls);
    void clear();

    [[nodiscard]] bool empty() const {
        return size_ == 0;
    }
    [[nodiscard]] std::size_t size() const {
        return size_;
    }

    [[nodiscard]] bool any_hit(const Vec3& origin, const Vec3& direction, float max_distance,
                               std::span<const StaticMaterialBox> walls) const;
    [[nodiscard]] WallHit nearest_hit(const Vec3& origin, const Vec3& direction, float max_distance,
                                      std::span<const StaticMaterialBox> walls) const;

  private:
    AabbBvh bvh_;
    std::size_t size_ = 0;
};

struct CombatWorld {
    std::vector<StaticMaterialBox> walls;
    // Map walls shared with the caller (not copied per shot); traced together with `walls`.
    const std::vector<StaticMaterialBox>* shared_walls = nullptr;
    // Optional pre-built BVH for `*shared_walls`.
    const WallBvh* shared_wall_bvh = nullptr;
    std::vector<CombatTarget> targets;
};

struct RayHit {
    bool hit = false;
    float t_enter = 0.0f;
    float t_exit = 0.0f;
    Vec3 normal{};
};

// Slab ray/AABB intersection. `direction` need not be normalized; t values are in
// units of the direction vector. Callers pass a normalized direction.
[[nodiscard]] RayHit ray_vs_aabb(const Vec3& origin, const Vec3& direction, float max_distance,
                                 const Aabb& box);

// Ray against a convex solid given by outward planes; `bounds` is the broad phase.
[[nodiscard]] RayHit ray_vs_convex(const Vec3& origin, const Vec3& direction, float max_distance,
                                   const Aabb& bounds, const std::vector<Plane>& planes);

// Solid of a sloped box brush: the box with its top rising by `rise` along +X (same rule as
// CollisionWorld slopes and the renderer).
[[nodiscard]] std::vector<Plane> slope_planes(const Aabb& box, float rise);

// True when a wall lies between `from` and `to` (grenade line of sight).
[[nodiscard]] bool segment_blocked(const Vec3& from, const Vec3& to,
                                   const std::vector<StaticMaterialBox>& walls);
[[nodiscard]] bool segment_blocked(const Vec3& from, const Vec3& to,
                                   std::span<const StaticMaterialBox> walls, const WallBvh& bvh);

// Builds the standard head/chest/stomach/legs AABBs for a player standing at
// `feet`, scaled down by ducking (0 = standing, 1 = fully crouched).
[[nodiscard]] HitboxSet make_player_hitboxes(const Vec3& feet, float ducking = 0.0f);

struct ResolvedShot {
    bool hit_target = false;
    int target_id = -1;
    HitGroup group = HitGroup::chest;
    float damage = 0.0f;
    float armor_damage = 0.0f;
    bool killed = false;
    Vec3 point{};
    int walls_penetrated = 0;
    float distance = 0.0f;
};

// Authoritative shot resolution against player hitboxes and static walls.
// Applies health/armor damage to the target in `world`.
[[nodiscard]] ResolvedShot resolve_shot(const ShotEvent& shot, const WeaponDef& weapon,
                                        CombatWorld& world);

} // namespace ose
