#pragma once

#include "engine/collision/collision.h"
#include "engine/core/math.h"

#include <string_view>

namespace ose {

struct MovementInput {
    // World-space horizontal wish direction. Does not need to be normalized.
    Vec3 wish_dir{};
    bool jump = false;
    bool crouch = false;
    bool walk = false;
};

enum class MovementProfile {
    csgo_inspired,
    cs2_inspired,
    openstrike_experimental,
};

[[nodiscard]] const char* movement_profile_name(MovementProfile profile);
[[nodiscard]] bool movement_profile_from_name(std::string_view name, MovementProfile& out);

struct MovementRules {
    float max_speed = 250.0f; // units / second
    float accelerate = 5.5f;
    float friction = 4.0f;
    float stop_speed = 80.0f;
    float gravity = 800.0f;         // units / second^2
    float jump_velocity = 301.993f; // units / second
    float air_accelerate = 12.0f;
    float air_max_wishspeed = 30.0f; // units / second
    bool apply_deadstrafe = true;    // reproduce the documented friction quirk
    bool auto_bhop = false;

    float standing_height = 72.0f;
    float crouched_height = 54.0f;
    float half_width = 16.0f;
    float duck_speed_factor = 0.34f; // max speed multiplier at full duck
    float duck_time = 0.2f;          // seconds from standing to fully ducked
    float standing_eye_height = 64.0f;
    float crouched_eye_height = 46.0f;
    float step_height = 18.0f; // maximum automatic stair step (units)

    float fixed_dt = 1.0f / 128.0f;
};

[[nodiscard]] MovementRules make_movement_rules(MovementProfile profile);

struct MovementState {
    Vec3 position{};
    Vec3 velocity{};
    bool grounded = true;
    bool jump_held = false;
    float ducking = 0.0f; // 0 = standing, 1 = fully ducked
};

struct MovementStep {
    MovementState state;
    bool jumped = false;
    bool landed = false;
};

// Low-level rules, exposed so they can be unit-tested in isolation.
void apply_ground_friction(Vec3& velocity, float dt, const MovementRules& rules);

void accelerate(Vec3& velocity, const Vec3& wish_dir, float wish_speed, float accel, float dt);

void air_accelerate(Vec3& velocity, const Vec3& wish_dir, float wish_speed, float accel, float dt,
                    float wish_speed_cap, float surface_friction_multiplier);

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
