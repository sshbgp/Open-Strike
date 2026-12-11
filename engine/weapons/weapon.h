#pragma once

#include "engine/core/math.h"
#include "engine/weapons/weapon_def.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace ose {

struct WeaponState {
    int ammo_in_mag = 0;
    int reserve_ammo = 0;

    bool reloading = false;
    double reload_end_time = 0.0;

    double next_fire_time = 0.0;
    double last_shot_time = -1.0e9;
    double last_tick_time = 0.0;

    int shot_in_burst = 0;
    float current_spread = 0.0f;
    float recoil_yaw = 0.0f;
    float recoil_pitch = 0.0f;
    uint64_t shots_fired = 0;
};

// Extra inaccuracy on touchdown fades across this window. There is no ladder movement.
inline constexpr float kLandingPenaltySeconds = 0.25f;

struct FireContext {
    Vec3 origin{};
    Vec3 direction{1.0f, 0.0f, 0.0f};
    float horizontal_speed = 0.0f;
    bool grounded = true;
    // Seconds since this shot's tick touched down. Negative means not in the landing window.
    float seconds_since_land = -1.0f;
    bool crouched = false;
    bool scoped = false; // only matters for weapons with a zoom FOV; unscoped shots get a penalty
    uint64_t rng_seed = 0;
    // Semi-auto weapons fire only on the press itself, never while the trigger is held. The
    // server has no trigger state (only shots), so it keeps the default and enforces fire rate.
    bool trigger_pressed = true;
};

struct ShotEvent {
    uint64_t shot_index = 0;
    double time = 0.0;

    Vec3 origin{};
    Vec3 direction{1.0f, 0.0f, 0.0f};

    float spread_degrees = 0.0f;
    float recoil_yaw_degrees = 0.0f;
    float recoil_pitch_degrees = 0.0f;
    uint64_t seed = 0;
    int ammo_after = 0;
};

class Weapon {
  public:
    explicit Weapon(WeaponDef def);

    [[nodiscard]] const WeaponDef& def() const {
        return def_;
    }
    [[nodiscard]] double fire_interval() const {
        return 60.0 / static_cast<double>(std::max(def_.rpm, 1.0f));
    }

    // Advances reload completion, spread recovery and recoil recovery.
    void tick(WeaponState& state, double now_seconds);

    [[nodiscard]] bool start_reload(WeaponState& state, double now_seconds);
    // The weapon was just equipped: no firing before now + deploy_seconds, and any reload on it is
    // cancelled. Never shortens a pending wait (switching away and back keeps a bolt cycle).
    void deploy(WeaponState& state, double now_seconds) const;

    // Attempts a shot. Returns false when on cooldown, reloading or empty.
    // A successful shot fills `event`; hit resolution is a separate step.
    // One direction per pellet (a single entry for non-shotguns), derived from the shot seed.
    using PelletDirectionVisitor = void (*)(void* context, const Vec3& direction);
    void for_each_pellet_direction(const ShotEvent& event, void* context,
                                   PelletDirectionVisitor visitor) const;
    [[nodiscard]] std::vector<Vec3> pellet_directions(const ShotEvent& event) const;

    [[nodiscard]] bool try_fire(WeaponState& state, double now_seconds, const FireContext& context,
                                ShotEvent& event);

    void reset(WeaponState& state) const;

  private:
    WeaponDef def_;
};

// 0..1 share of a weapon's moving inaccuracy at a ground speed, as a fraction of its max speed.
[[nodiscard]] float movement_inaccuracy_fraction(float speed_ratio);

// Rotates a unit direction by yaw (around Z) and pitch (around the horizontal
// right axis), in degrees. Exposed for testing.
[[nodiscard]] Vec3 rotate_direction(const Vec3& direction, float yaw_degrees, float pitch_degrees);

} // namespace ose
