#pragma once

// Grenades: throw, bounce, fuse and effect falloffs. Pure simulation (no rendering), shared
// by client prediction and, later, the server. Units are inches/seconds like the rest of
// the game; gravity matches player movement (800 u/s^2).

#include "engine/collision/collision.h"
#include "engine/core/math.h"

#include <array>
#include <cstdint>
#include <span>

namespace ose {

enum class GrenadeType : std::uint8_t { he, flash, smoke, molotov, incendiary, decoy, count };

[[nodiscard]] constexpr const char* grenade_name(GrenadeType type) {
    switch (type) {
    case GrenadeType::he:
        return "HE Grenade";
    case GrenadeType::flash:
        return "Flashbang";
    case GrenadeType::smoke:
        return "Smoke Grenade";
    case GrenadeType::molotov:
        return "Molotov";
    case GrenadeType::incendiary:
        return "Incendiary";
    case GrenadeType::decoy:
        return "Decoy";
    case GrenadeType::count:
        break;
    }
    return "Grenade";
}

// Buy-menu item codes. HE, flash and smoke stay 250–252. The later types cannot follow that
// sequence: 253 is the kit and 254 is kevlar.
[[nodiscard]] constexpr std::uint8_t grenade_buy_code(GrenadeType type) {
    switch (type) {
    case GrenadeType::molotov:
        return 248;
    case GrenadeType::incendiary:
        return 247;
    case GrenadeType::decoy:
        return 246;
    case GrenadeType::he:
    case GrenadeType::flash:
    case GrenadeType::smoke:
        return static_cast<std::uint8_t>(250 + static_cast<std::uint8_t>(type));
    case GrenadeType::count:
        break;
    }
    return 0;
}

// Molotov is terrorists only. Incendiary is counter-terrorists only. team is 1 or 2.
[[nodiscard]] constexpr bool grenade_for_team(GrenadeType type, std::uint8_t team) {
    if (type == GrenadeType::molotov) {
        return team == 1;
    }
    if (type == GrenadeType::incendiary) {
        return team == 2;
    }
    return type != GrenadeType::count;
}

inline constexpr float kGrenadeGravity = 800.0f;
inline constexpr float kGrenadeThrowSpeed = 750.0f;
inline constexpr float kGrenadeFuse = 1.6f;       // HE and flash, seconds after throw
inline constexpr float kSmokeDuration = 18.0f;    // seconds the cloud lasts
inline constexpr float kSmokeRadius = 144.0f;     // fully blocks sight inside this radius
inline constexpr float kSmokeBloomSeconds = 0.6f; // after it pops, before it blocks sight
inline constexpr float kSmokeFadeSeconds = 1.5f;  // the tail of the cloud no longer blocks sight
inline constexpr float kSmokeBulletHoleRadius = 14.0f; // a bullet through a cloud opens a gap
inline constexpr float kSmokeBulletHoleSeconds = 1.0f;
inline constexpr float kSmokeHeHoleRadius = 110.0f; // an HE blast inside a cloud clears a large gap
inline constexpr float kSmokeHeHoleSeconds = 3.0f;
inline constexpr float kHeRadius = 350.0f;
inline constexpr float kHeMaxDamage = 98.0f;
inline constexpr float kFlashRange = 1500.0f;
inline constexpr float kFireDuration = 7.0f;
inline constexpr float kFireRadius = 120.0f;
inline constexpr float kFireDamagePerSecond = 40.0f; // centre; falls off to 0 at kFireRadius
inline constexpr float kMolotovAirFuse = 2.0f;       // breaks in the air if it never lands
inline constexpr float kDecoyDuration = 15.0f;
inline constexpr float kDecoyInterval = 0.4f; // seconds between fake shots

// Economy and handling (server rules; the client mirrors them for its HUD and buy menu).
// he, flash, smoke, molotov, incendiary, decoy.
inline constexpr std::array<int, 6> kGrenadePrice{350, 250, 350, 400, 600, 50};
inline constexpr std::array<std::uint8_t, 6> kGrenadeLimit{1, 2, 1, 1, 1, 1};
static_assert(kGrenadePrice.size() == static_cast<std::size_t>(GrenadeType::count));
static_assert(kGrenadeLimit.size() == static_cast<std::size_t>(GrenadeType::count));
inline constexpr double kThrowCooldownSeconds = 0.9; // between two throws
inline constexpr double kThrowRecoverySeconds = 0.5; // no gun fire right after a throw
inline constexpr int kHeKillReward = 300;
inline constexpr int kFireKillReward =
    kHeKillReward; // a fire kill credits the thrower the same way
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

// Fire damage per second at `distance` from the patch centre. Armor does not reduce it.
[[nodiscard]] float fire_damage_per_second(float distance);

// 0..1 blindness for a viewer: full when looking at it nearby, weaker off-axis and far away.
// `visible` is false when a wall or a smoke cloud is between them.
[[nodiscard]] float flash_strength(const Vec3& eye, const Vec3& view_forward,
                                   const Vec3& flash_position, bool visible);

// True when the segment passes within `radius` of any smoke centre. The same test the offline
// bots use, and the one the server uses for bot sight and flashbangs.
[[nodiscard]] bool smoke_blocks_sight(const Vec3& from, const Vec3& to,
                                      std::span<const Vec3> centres, float radius = kSmokeRadius);

// A temporary gap in a smoke cloud, left by a bullet or an HE blast.
struct SmokeHole {
    Vec3 position{};
    float radius = 0.0f;
    double expires = 0.0; // server time
};

// Like smoke_blocks_sight, but the cloud no longer blocks where a hole covers it: the segment is
// blocked only if some point of it inside a cloud lies outside every hole.
[[nodiscard]] bool smoke_blocks_sight(const Vec3& from, const Vec3& to,
                                      std::span<const Vec3> centres,
                                      std::span<const SmokeHole> holes,
                                      float radius = kSmokeRadius);

} // namespace ose
