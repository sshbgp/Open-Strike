#pragma once

// Grenades: throw, bounce, fuse and effect falloffs. Pure simulation (no rendering), shared
// by client prediction and, later, the server. Units are inches/seconds like the rest of
// the game; gravity matches player movement (800 u/s^2).

#include "engine/collision/collision.h"
#include "engine/core/math.h"

#include <array>
#include <cstdint>

namespace ose {

enum class GrenadeType : std::uint8_t { he, flash, smoke, count };

[[nodiscard]] constexpr const char* grenade_name(GrenadeType type) {
    switch (type) {
    case GrenadeType::he:
        return "HE Grenade";
    case GrenadeType::flash:
        return "Flashbang";
    case GrenadeType::smoke:
        return "Smoke Grenade";
    case GrenadeType::count:
        break;
    }
    return "Grenade";
}

inline constexpr float kGrenadeGravity = 800.0f;
inline constexpr float kGrenadeThrowSpeed = 750.0f;
inline constexpr float kGrenadeFuse = 1.6f;    // HE and flash, seconds after throw
inline constexpr float kSmokeDuration = 18.0f; // seconds the cloud lasts
inline constexpr float kSmokeRadius = 144.0f;  // fully blocks sight inside this radius
inline constexpr float kHeRadius = 350.0f;
inline constexpr float kHeMaxDamage = 98.0f;
inline constexpr float kFlashRange = 1500.0f;

// Economy and handling (server rules; the client mirrors them for its HUD and buy menu).
inline constexpr std::array<int, 3> kGrenadePrice{350, 250, 350}; // he, flash, smoke
inline constexpr std::array<std::uint8_t, 3> kGrenadeLimit{1, 2, 1};
inline constexpr double kThrowCooldownSeconds = 0.9; // between two throws
inline constexpr double kThrowRecoverySeconds = 0.5; // no gun fire right after a throw
inline constexpr int kHeKillReward = 300;
inline constexpr double kExplosionShownSeconds = 0.5; // detonated HE/flash stays in snapshots

struct Grenade {
    GrenadeType type = GrenadeType::he;
    Vec3 position{};
    Vec3 velocity{};
    float age = 0.0f;
    bool resting = false;
    bool detonated = false;
    int bounces = 0; // bounces since the last step, for sounds
};

// Throw from the eye along `forward`; `strength` 1 = full throw, 0.5 = underhand lob.
// The thrower's own velocity is inherited, as in CS.
[[nodiscard]] Grenade throw_grenade(GrenadeType type, const Vec3& eye, const Vec3& forward,
                                    const Vec3& thrower_velocity, float strength = 1.0f);

// Advances one step through the world. Returns true on the step it detonates.
bool step_grenade(Grenade& grenade, float dt, const CollisionWorld& world);

// HE damage to a target at `distance` (before armor), linear falloff to zero at kHeRadius.
[[nodiscard]] float he_damage(float distance);

// 0..1 blindness for a viewer: full when looking at it nearby, weaker off-axis and far away.
// `visible` is false when a wall is between them.
[[nodiscard]] float flash_strength(const Vec3& eye, const Vec3& view_forward,
                                   const Vec3& flash_position, bool visible);

} // namespace ose
