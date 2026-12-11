#include "engine/weapons/grenade.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace ose {
namespace {

constexpr float kRestitution = 0.45f; // bounciness off walls and floors
constexpr float kFriction = 0.75f;    // tangential speed kept per bounce
constexpr float kHalfSize = 2.0f;     // collision hull half-extent

} // namespace

Grenade throw_grenade(GrenadeType type, const Vec3& eye, const Vec3& forward,
                      const Vec3& thrower_velocity, float strength) {
    Grenade grenade;
    grenade.type = type;
    // Throws leave slightly above the crosshair, like a real arm arc.
    const Vec3 direction = normalized(forward + Vec3{0.0f, 0.0f, 0.10f});
    grenade.position = eye + direction * 16.0f;
    grenade.velocity = direction * (kGrenadeThrowSpeed * std::clamp(strength, 0.2f, 1.0f)) +
                       thrower_velocity * 1.25f;
    return grenade;
}

bool step_grenade(Grenade& grenade, float dt, const CollisionWorld& world) {
    grenade.bounces = 0;
    if (grenade.detonated) {
        return false;
    }
    grenade.age += dt;
    if (!grenade.resting) {
        grenade.velocity.z -= kGrenadeGravity * dt;
        // Same swept collision as players (boxes, slopes, convex brushes, ground plane),
        // with a 2-unit hull; each blocked axis reflects with energy loss.
        const Vec3 before = grenade.velocity;
        Vec3 velocity = grenade.velocity;
        const CollisionWorld::MoveResult result =
            world.move_hull(grenade.position, velocity, {kHalfSize, kHalfSize, kHalfSize}, dt);
        Vec3 next = before;
        bool bounced = false;
        if (result.hit_x) {
            next.x = -before.x * kRestitution;
            next.y *= kFriction;
            bounced = true;
        }
        if (result.hit_y) {
            next.y = -before.y * kRestitution;
            next.x *= kFriction;
            bounced = true;
        }
        if (result.hit_z || result.grounded) {
            next.z = before.z < 0.0f ? -before.z * kRestitution : 0.0f;
            next.x *= kFriction;
            next.y *= kFriction;
            bounced = before.z < -60.0f || bounced;
        }
        grenade.velocity = next;
        grenade.bounces = bounced ? 1 : 0;
        // Settles once it is on the floor and barely moving.
        if (result.grounded && length(grenade.velocity) < 40.0f) {
            grenade.velocity = {};
            grenade.resting = true;
        }
    }
    const bool fire =
        grenade.type == GrenadeType::molotov || grenade.type == GrenadeType::incendiary;
    const bool fuse_done =
        grenade.type == GrenadeType::smoke ? grenade.resting && grenade.age > 1.0f
        : fire ? (grenade.resting && grenade.age > 0.05f) || grenade.age >= kMolotovAirFuse
               : grenade.age >= kGrenadeFuse;
    if (fuse_done) {
        grenade.detonated = true;
        return true;
    }
    return false;
}

float he_damage(float distance) {
    if (distance >= kHeRadius) {
        return 0.0f;
    }
    return kHeMaxDamage * (1.0f - std::max(distance, 0.0f) / kHeRadius);
}

float fire_damage_per_second(float distance) {
    if (distance >= kFireRadius) {
        return 0.0f;
    }
    return kFireDamagePerSecond * (1.0f - std::max(distance, 0.0f) / kFireRadius);
}

float flash_strength(const Vec3& eye, const Vec3& view_forward, const Vec3& flash_position,
                     bool visible) {
    if (!visible) {
        return 0.0f;
    }
    const Vec3 to_flash = flash_position - eye;
    const float distance = length(to_flash);
    if (distance >= kFlashRange) {
        return 0.0f;
    }
    const float facing =
        distance > 1.0f ? dot(normalized(view_forward), to_flash / distance) : 1.0f;
    // Looking straight at it: full; side-on: ~40 %; facing away: a short dazzle only.
    const float angle_factor = facing > 0.0f ? 0.4f + 0.6f * facing : 0.15f;
    const float distance_factor = 1.0f - (distance / kFlashRange) * (distance / kFlashRange);
    return std::clamp(angle_factor * distance_factor, 0.0f, 1.0f);
}

bool smoke_blocks_sight(const Vec3& from, const Vec3& to, std::span<const Vec3> centres,
                        float radius) {
    const Vec3 segment = to - from;
    const float length_sq = std::max(dot(segment, segment), 1.0e-6f);
    const float radius_sq = radius * radius;
    for (const Vec3& centre : centres) {
        const float t = std::clamp(dot(centre - from, segment) / length_sq, 0.0f, 1.0f);
        if (length_squared(centre - (from + segment * t)) < radius_sq) {
            return true;
        }
    }
    return false;
}

bool smoke_blocks_sight(const Vec3& from, const Vec3& to, std::span<const Vec3> centres,
                        std::span<const SmokeHole> holes, float radius) {
    if (holes.empty()) {
        return smoke_blocks_sight(from, to, centres, radius);
    }
    constexpr float kStep = 6.0f; // finer than the smallest hole
    const Vec3 segment = to - from;
    const float seg_length = length(segment);
    const int steps = std::max(1, static_cast<int>(std::ceil(seg_length / kStep)));
    const float radius_sq = radius * radius;
    for (int i = 0; i <= steps; ++i) {
        const Vec3 point = from + segment * (static_cast<float>(i) / static_cast<float>(steps));
        bool in_smoke = false;
        for (const Vec3& centre : centres) {
            if (length_squared(centre - point) < radius_sq) {
                in_smoke = true;
                break;
            }
        }
        if (!in_smoke) {
            continue;
        }
        bool in_hole = false;
        for (const SmokeHole& hole : holes) {
            if (length_squared(hole.position - point) <= hole.radius * hole.radius) {
                in_hole = true;
                break;
            }
        }
        if (!in_hole) {
            return true;
        }
    }
    return false;
}

} // namespace ose
