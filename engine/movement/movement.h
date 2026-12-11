#pragma once

#include "engine/collision/collision.h"
#include "engine/core/math.h"

namespace ose {

struct MovementInput {
    // World-space horizontal wish direction. Does not need to be normalized.
    Vec3 wish_dir{};
    bool jump = false;
    bool crouch = false;
    bool walk = false;
    // Held weapon's max speed (WeaponDef::move_speed); 0 = rules max_speed. Not networked: the
    // server fills it from its own loadout.
    float max_speed = 0.0f;
};

struct MovementRules {
    float max_speed = 250.0f;       // units / second (knife/base movement speed)
    float accelerate = 5.5f;        // sv_accelerate
    float friction = 5.2f;          // sv_friction
    float stop_speed = 80.0f;       // sv_stopspeed
    float gravity = 800.0f;         // sv_gravity, units / second^2
    float jump_velocity = 301.993f; // sqrt(2 * 800 * 57)
    float air_accelerate = 12.0f;   // sv_airaccelerate
    float air_max_wishspeed = 30.0f;
    float max_velocity = 3500.0f; // sv_maxvelocity, per-axis clamp
    float walk_speed_factor = 0.52f;
    float walkable_normal_z = 0.7f; // Source walkable floor threshold
    float standing_height = 72.0f;
    float crouched_height = 54.0f;
    float half_width = 16.0f;
    float duck_speed_factor = 0.34f; // max speed multiplier at full duck
    float duck_time = 0.2f;          // seconds from standing to fully ducked
    float standing_eye_height = 64.0f;
    float crouched_eye_height = 46.0f;
    float step_height = 18.0f; // maximum automatic stair step (units)
    // Stamina: jumping and landing hard add to it, it slows you and weakens the next jump, and it
    // drains over time. Standing jumps with no stamina are unchanged.
    float stamina_max = 80.0f;
    float stamina_jump_cost = 0.08f; // per unit of jump speed
    float stamina_land_cost = 0.05f; // per unit of downward landing speed
    float stamina_recovery = 60.0f;  // per second

    float fixed_dt = 1.0f / 128.0f;
};

[[nodiscard]] MovementRules make_movement_rules();

struct MovementState {
    Vec3 position{};
    Vec3 velocity{};
    bool grounded = true;
    bool jump_held = false;
    float ducking = 0.0f; // 0 = standing, 1 = fully ducked
    float stamina = 0.0f; // 0 = fresh; see MovementRules::stamina_*
};

struct MovementStep {
    MovementState state;
    bool jumped = false;
    bool landed = false;
    bool stuck = false;
    Vec3 ground_normal{0.0f, 0.0f, 1.0f};
};

// Fall damage: landing faster than the safe speed hurts, linearly up to a lethal speed.
inline constexpr float kFallSafeSpeed = 526.5f; // units / second, downward
inline constexpr float kFallFatalSpeed = 922.5f;
[[nodiscard]] inline float fall_damage(float downward_speed) {
    if (!(downward_speed > kFallSafeSpeed)) {
        return 0.0f;
    }
    return (downward_speed - kFallSafeSpeed) * (100.0f / (kFallFatalSpeed - kFallSafeSpeed));
}

// Low-level rules, exposed so they can be unit-tested in isolation.
void apply_ground_friction(Vec3& velocity, float dt, const MovementRules& rules,
                           float surface_friction = 1.0f);

void accelerate(Vec3& velocity, const Vec3& wish_dir, float wish_speed, float accel, float dt);

void air_accelerate(Vec3& velocity, const Vec3& wish_dir, float wish_speed, float accel, float dt,
                    float wish_speed_cap);

class Movement {
  public:
    explicit Movement(MovementRules rules = {});

    // Advances the player by exactly one fixed simulation tick.
    [[nodiscard]] MovementStep step(const MovementState& state, const MovementInput& input,
                                    const CollisionWorld& world) const;

    [[nodiscard]] const MovementRules& rules() const {
        return rules_;
    }

    [[nodiscard]] Vec3 hull_half_extents(const MovementState& state) const;
    [[nodiscard]] float eye_height(const MovementState& state) const;

  private:
    MovementRules rules_;
};

} // namespace ose
