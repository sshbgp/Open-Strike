#include "engine/weapons/combat.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ose {
namespace {

[[nodiscard]] bool valid_box(const Aabb& box) {
    return box.max.x > box.min.x && box.max.y > box.min.y && box.max.z > box.min.z;
}

struct TargetHit {
    bool hit = false;
    std::size_t target_index = 0;
    HitGroup group = HitGroup::chest;
    float t = std::numeric_limits<float>::max();
};

struct WallHit {
    bool hit = false;
    float t_enter = 0.0f;
    float t_exit = 0.0f;
    float resistance = 1.0f;
};

[[nodiscard]] TargetHit nearest_target_hit(const Vec3& origin, const Vec3& direction,
                                           float max_distance,
                                           const std::vector<CombatTarget>& targets) {
    TargetHit result;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const CombatTarget& target = targets[i];
        if (!target.alive) {
            continue;
        }
        for (std::size_t g = 0; g < static_cast<std::size_t>(HitGroup::count); ++g) {
            const Aabb& box = target.hitboxes.boxes[g];
            if (!valid_box(box)) {
                continue;
            }
            const RayHit hit = ray_vs_aabb(origin, direction, max_distance, box);
            if (hit.hit && hit.t_enter < result.t) {
                result.hit = true;
                result.target_index = i;
                result.group = static_cast<HitGroup>(g);
                result.t = hit.t_enter;
            }
        }
    }
    return result;
}

[[nodiscard]] WallHit nearest_wall_hit(const Vec3& origin, const Vec3& direction,
                                       float max_distance,
                                       const std::vector<StaticMaterialBox>& walls) {
    WallHit result;
    float nearest = max_distance + 1.0f;
    for (const StaticMaterialBox& wall : walls) {
        if (!valid_box(wall.box)) {
            continue;
        }
        const RayHit hit =
            wall.planes.empty()
                ? ray_vs_aabb(origin, direction, max_distance, wall.box)
                : ray_vs_convex(origin, direction, max_distance, wall.box, wall.planes);
        if (hit.hit && hit.t_enter < nearest) {
            nearest = hit.t_enter;
            result.hit = true;
            result.t_enter = hit.t_enter;
            result.t_exit = hit.t_exit;
            result.resistance = wall.resistance;
        }
    }
    return result;
}

} // namespace

RayHit ray_vs_aabb(const Vec3& origin, const Vec3& direction, float max_distance, const Aabb& box) {
    RayHit result;
    if (!valid_box(box)) {
        return result;
    }

    float t_min = 0.0f;
    float t_max = max_distance;
    Vec3 normal{};

    for (int axis = 0; axis < 3; ++axis) {
        const auto a = static_cast<std::size_t>(axis);
        const float d = direction[a];
        const float lo = box.min[a];
        const float hi = box.max[a];

        if (std::abs(d) < 1.0e-8f) {
            if (origin[a] < lo || origin[a] > hi) {
                return result;
            }
            continue;
        }

        const float inv = 1.0f / d;
        float t1 = (lo - origin[a]) * inv;
        float t2 = (hi - origin[a]) * inv;
        float entry_sign = -1.0f;
        if (t1 > t2) {
            std::swap(t1, t2);
            entry_sign = 1.0f;
        }

        if (t1 > t_min) {
            t_min = t1;
            normal = {};
            normal[a] = entry_sign;
        }
        t_max = std::min(t_max, t2);
        if (t_min > t_max) {
            return result;
        }
    }

    if (t_max < 0.0f || t_min > max_distance) {
        return result;
    }

    result.hit = true;
    result.t_enter = std::max(t_min, 0.0f);
    result.t_exit = std::min(t_max, max_distance);
    result.normal = normal;
    return result;
}

RayHit ray_vs_convex(const Vec3& origin, const Vec3& direction, float max_distance,
                     const Aabb& bounds, const std::vector<Plane>& planes) {
    RayHit result;
    if (!ray_vs_aabb(origin, direction, max_distance, bounds).hit) {
        return result;
    }
    float t_min = 0.0f;
    float t_max = max_distance;
    Vec3 normal{};
    for (const Plane& plane : planes) {
        const float denom = dot(plane.normal, direction);
        const float dist = plane.distance - dot(plane.normal, origin); // > 0: origin inside
        if (std::abs(denom) < 1.0e-8f) {
            if (dist < 0.0f) {
                return result; // parallel and outside
            }
            continue;
        }
        const float t = dist / denom;
        if (denom < 0.0f) { // entering through this plane
            if (t > t_min) {
                t_min = t;
                normal = plane.normal;
            }
        } else {
            t_max = std::min(t_max, t);
        }
        if (t_min > t_max) {
            return result;
        }
    }
    result.hit = true;
    result.t_enter = t_min;
    result.t_exit = t_max;
    result.normal = normal;
    return result;
}

bool segment_blocked(const Vec3& from, const Vec3& to,
                     const std::vector<StaticMaterialBox>& walls) {
    const Vec3 delta = to - from;
    const float distance = length(delta);
    if (distance < 1.0e-3f) {
        return false;
    }
    return nearest_wall_hit(from, delta / distance, distance, walls).hit;
}

std::vector<Plane> slope_planes(const Aabb& box, float rise) {
    const float width = box.max.x - box.min.x;
    const Vec3 top = normalized(Vec3{-rise, 0.0f, width});
    return {{{-1.0f, 0.0f, 0.0f}, -box.min.x}, {{1.0f, 0.0f, 0.0f}, box.max.x},
            {{0.0f, -1.0f, 0.0f}, -box.min.y}, {{0.0f, 1.0f, 0.0f}, box.max.y},
            {{0.0f, 0.0f, -1.0f}, -box.min.z}, {top, dot(top, Vec3{box.min.x, 0.0f, box.max.z})}};
}

HitboxSet make_player_hitboxes(const Vec3& feet, float ducking) {
    const float clamped_duck = std::clamp(ducking, 0.0f, 1.0f);
    const float height = 72.0f + (54.0f - 72.0f) * clamped_duck;
    const float head_bottom = height - 16.0f;
    const float chest_bottom = height - 34.0f;
    const float stomach_bottom = height - 52.0f;
    const float legs_top = std::max(0.0f, stomach_bottom);

    HitboxSet boxes;
    boxes.boxes[hit_group_index(HitGroup::head)] =
        Aabb{{feet.x - 8.0f, feet.y - 8.0f, feet.z + head_bottom},
             {feet.x + 8.0f, feet.y + 8.0f, feet.z + height}};
    boxes.boxes[hit_group_index(HitGroup::chest)] =
        Aabb{{feet.x - 10.0f, feet.y - 10.0f, feet.z + chest_bottom},
             {feet.x + 10.0f, feet.y + 10.0f, feet.z + head_bottom}};
    boxes.boxes[hit_group_index(HitGroup::stomach)] =
        Aabb{{feet.x - 10.0f, feet.y - 10.0f, feet.z + legs_top},
             {feet.x + 10.0f, feet.y + 10.0f, feet.z + chest_bottom}};
    boxes.boxes[hit_group_index(HitGroup::legs)] =
        Aabb{{feet.x - 10.0f, feet.y - 10.0f, feet.z},
             {feet.x + 10.0f, feet.y + 10.0f, feet.z + legs_top}};
    return boxes;
}

ResolvedShot resolve_shot(const ShotEvent& shot, const WeaponDef& weapon, CombatWorld& world) {
    ResolvedShot result;

    const Vec3 direction = normalized(shot.direction);
    if (length_squared(direction) < kEpsilon) {
        return result;
    }

    Vec3 origin = shot.origin;
    float remaining = weapon.range;
    float damage_scale = 1.0f;
    float traveled = 0.0f;

    for (int pass = 0; pass < 4; ++pass) {
        const TargetHit target_hit =
            nearest_target_hit(origin, direction, remaining, world.targets);
        WallHit wall_hit = nearest_wall_hit(origin, direction, remaining, world.walls);
        if (world.shared_walls != nullptr) {
            const WallHit shared =
                nearest_wall_hit(origin, direction, remaining, *world.shared_walls);
            if (shared.hit && (!wall_hit.hit || shared.t_enter < wall_hit.t_enter)) {
                wall_hit = shared;
            }
        }

        // A target in front of the wall (or with no wall) takes the shot.
        if (target_hit.hit && (!wall_hit.hit || target_hit.t <= wall_hit.t_enter)) {
            CombatTarget& target = world.targets[target_hit.target_index];
            const auto group_index = hit_group_index(target_hit.group);
            float damage = static_cast<float>(weapon.damage) * weapon.hit_multipliers[group_index] *
                           damage_scale;

            float armor_damage = 0.0f;
            if (target.armor > 0.0f && target_hit.group != HitGroup::legs &&
                (target_hit.group != HitGroup::head || target.helmet)) {
                const float penetration = std::clamp(weapon.armor_penetration, 0.0f, 1.0f);
                const float absorbed = damage * 0.5f * (1.0f - penetration);
                damage -= absorbed;
                armor_damage = absorbed * 0.5f;
                target.armor = std::max(0.0f, target.armor - armor_damage);
                if (target.armor <= 0.0f) {
                    target.helmet = false; // a broken vest takes the helmet with it
                }
            }

            target.health -= damage;
            if (target.health <= 0.0f) {
                target.health = 0.0f;
                target.alive = false;
                result.killed = true;
            }

            result.hit_target = true;
            result.target_id = target.id;
            result.group = target_hit.group;
            result.damage = damage;
            result.armor_damage = armor_damage;
            result.point = origin + direction * target_hit.t;
            result.distance = traveled + target_hit.t;
            return result;
        }

        if (!wall_hit.hit) {
            return result;
        }

        if (weapon.penetration_power <= 0.0f) {
            return result;
        }

        const float thickness = std::max(0.0f, wall_hit.t_exit - std::max(wall_hit.t_enter, 0.0f));
        const float capacity = weapon.penetration_power * 64.0f;
        const float loss = capacity > 0.0f
                               ? std::clamp(thickness * wall_hit.resistance / capacity, 0.0f, 1.0f)
                               : 1.0f;
        damage_scale *= (1.0f - loss);
        if (damage_scale <= 0.05f) {
            return result;
        }

        const float advance = wall_hit.t_exit + 0.01f;
        if (advance <= 0.0f || advance >= remaining) {
            return result;
        }

        origin += direction * advance;
        remaining -= advance;
        traveled += advance;
        ++result.walls_penetrated;
    }

    return result;
}

} // namespace ose
