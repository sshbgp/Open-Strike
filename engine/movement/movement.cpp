#include "engine/movement/movement.h"

#include <algorithm>
#include <cmath>

namespace ose {
namespace {

[[nodiscard]] float move_toward(float current, float target, float max_delta) {
    if (std::abs(target - current) <= max_delta) {
        return target;
    }
    return current + (target > current ? max_delta : -max_delta);
}

// Attempts to step over a low obstacle after a blocked horizontal move.
// The probe raises the hull, moves it forward, then drops it; the step is accepted
// only if the hull gains height within step_height and is not overlapping geometry.
[[nodiscard]] bool try_step_up(const MovementState& before, const Vec3& pre_move_velocity,
                               const Vec3& half_extents, const CollisionWorld& world,
                               const MovementRules& rules, float dt, MovementState& out_state) {
    const Vec3 desired_forward{pre_move_velocity.x, pre_move_velocity.y, 0.0f};
    if (length_squared_2d(desired_forward) < 0.01f) {
        return false;
    }

    MovementState probe = before;

    // 1. Raise the hull.
    probe.velocity = {0.0f, 0.0f, rules.step_height};
    const auto up = world.move_hull(probe.position, probe.velocity, half_extents, 1.0f);
    if (up.hit_z) {
        return false;
    }

    // 2. Move forward over the obstacle.
    probe.velocity = desired_forward;
    const auto forward = world.move_hull(probe.position, probe.velocity, half_extents, dt);
    if (forward.hit_x || forward.hit_y) {
        return false;
    }

    const Vec3 horizontal_delta{probe.position.x - before.position.x,
                                probe.position.y - before.position.y, 0.0f};
    const float expected = length_2d(desired_forward) * dt;
    if (length_2d(horizontal_delta) < expected * 0.5f) {
        return false;
    }

    // 3. Drop back down onto the step.
    probe.velocity = {0.0f, 0.0f, -(rules.step_height + 1.0f)};
    const auto down = world.move_hull(probe.position, probe.velocity, half_extents, 1.0f);
    if (!down.grounded) {
        return false;
    }

    const float rise = probe.position.z - before.position.z;
    if (rise < 0.1f || rise > rules.step_height + 0.1f) {
        return false;
    }
    if (world.hull_overlaps_solid(probe.position, half_extents)) {
        return false;
    }

    out_state = before;
    out_state.position = probe.position;
    out_state.velocity = pre_move_velocity;
    out_state.velocity.z = 0.0f;
    out_state.grounded = true;
    return true;
}

} // namespace

const char* movement_profile_name(MovementProfile profile) {
    switch (profile) {
    case MovementProfile::csgo_inspired:
        return "csgo";
    case MovementProfile::cs2_inspired:
        return "cs2";
    case MovementProfile::openstrike_experimental:
        return "openstrike";
    }
    return "csgo";
}

bool movement_profile_from_name(std::string_view name, MovementProfile& out) {
    if (name == "csgo" || name == "csgo_inspired") {
        out = MovementProfile::csgo_inspired;
        return true;
    }
    if (name == "cs2" || name == "cs2_inspired") {
        out = MovementProfile::cs2_inspired;
        return true;
    }
    if (name == "openstrike" || name == "experimental") {
        out = MovementProfile::openstrike_experimental;
        return true;
    }
    return false;
}

MovementRules make_movement_rules(MovementProfile profile) {
    MovementRules rules;
    switch (profile) {
    case MovementProfile::csgo_inspired:
        // Baseline currently used by the engine and regression tests.
        break;
    case MovementProfile::cs2_inspired:
        // CS2 currently shares the measured Source baseline. Keep this as a distinct
        // profile so future measured CS2 deltas can be added without touching callers.
        break;
    case MovementProfile::openstrike_experimental:
        // Deliberately experimental: more air control and a slightly faster pace.
        rules.max_speed = 260.0f;
        rules.accelerate = 5.75f;
        rules.air_accelerate = 12.5f;
        rules.air_max_wishspeed = 32.0f;
        rules.jump_velocity = 305.0f;
        rules.duck_time = 0.16f;
        rules.step_height = 20.0f;
        break;
    }
    return rules;
}

void apply_ground_friction(Vec3& velocity, float dt, const MovementRules& rules) {
    const float speed = length_2d(velocity);
    if (speed < 0.1f) {
        velocity.x = 0.0f;
        velocity.y = 0.0f;
        return;
    }

    const float control = std::max(speed, rules.stop_speed);
    const float drop = control * rules.friction * dt;
    const float new_speed = std::max(speed - drop, 0.0f);
    const float scale = new_speed / speed;
    velocity.x *= scale;
    velocity.y *= scale;
}

void accelerate(Vec3& velocity, const Vec3& wish_dir, float wish_speed, float accel, float dt) {
    const float current = dot(velocity, wish_dir);
    const float add_speed = wish_speed - current;
    if (add_speed <= 0.0f) {
        return;
    }

    const float accel_speed = std::min(accel * wish_speed * dt, add_speed);
    velocity += wish_dir * accel_speed;
}

void air_accelerate(Vec3& velocity, const Vec3& wish_dir, float wish_speed, float accel, float dt,
                    float wish_speed_cap, float surface_friction_multiplier) {
    const float wish_speed_capped = std::min(wish_speed, wish_speed_cap);
    const float current = dot(velocity, wish_dir);
    const float add_speed = wish_speed_capped - current;
    if (add_speed <= 0.0f) {
        return;
    }

    // The full wish_speed (not the capped value) scales acceleration, matching the
    // classic Source air-acceleration model.
    const float accel_speed =
        std::min(accel * wish_speed * dt * surface_friction_multiplier, add_speed);
    velocity += wish_dir * accel_speed;
}

Movement::Movement(MovementRules rules) : rules_(rules) {}

Vec3 Movement::hull_half_extents(const MovementState& state) const {
    const float height =
        rules_.standing_height + (rules_.crouched_height - rules_.standing_height) * state.ducking;
    return {rules_.half_width, rules_.half_width, height * 0.5f};
}

float Movement::eye_height(const MovementState& state) const {
    return rules_.standing_eye_height +
           (rules_.crouched_eye_height - rules_.standing_eye_height) * state.ducking;
}

MovementStep Movement::step(const MovementState& state, const MovementInput& input,
                            const CollisionWorld& world) const {
    MovementStep out{};
    out.state = state;

    const bool was_grounded = state.grounded;
    const float dt = rules_.fixed_dt;

    // Crouch transition (presentation + hull height). Standing up is blocked while
    // the standing hull would intersect geometry (low ceiling / vent).
    const float target_duck = input.crouch ? 1.0f : 0.0f;
    float allowed_duck = target_duck;
    if (allowed_duck < out.state.ducking) {
        const Vec3 standing_half{rules_.half_width, rules_.half_width,
                                 rules_.standing_height * 0.5f};
        if (world.hull_overlaps_solid(out.state.position, standing_half)) {
            allowed_duck = out.state.ducking;
        }
    }
    const float duck_rate = rules_.duck_time > 0.0f ? dt / rules_.duck_time : 1.0f;
    out.state.ducking = move_toward(out.state.ducking, allowed_duck, duck_rate);

    // Wish direction and speed.
    Vec3 wish = input.wish_dir;
    wish.z = 0.0f;
    if (length_squared(wish) > kEpsilon * kEpsilon) {
        wish = normalized(wish);
    } else {
        wish = {};
    }

    const float duck_scale = 1.0f - (1.0f - rules_.duck_speed_factor) * out.state.ducking;
    float wish_speed = rules_.max_speed * duck_scale;
    if (input.walk) {
        wish_speed *= 0.52f;
    }

    if (out.state.grounded) {
        apply_ground_friction(out.state.velocity, dt, rules_);
        accelerate(out.state.velocity, wish, wish_speed, rules_.accelerate, dt);
    } else {
        float surface_multiplier = 1.0f;
        if (rules_.apply_deadstrafe && out.state.velocity.z >= 0.0f &&
            out.state.velocity.z <= 140.0f) {
            surface_multiplier = 0.25f;
        }
        air_accelerate(out.state.velocity, wish, wish_speed, rules_.air_accelerate, dt,
                       rules_.air_max_wishspeed, surface_multiplier);
    }

    // Jump edge detection; auto-bhop is opt-in and defaults off.
    const bool jump_edge = input.jump && !state.jump_held;
    out.state.jump_held = input.jump;
    if (out.state.grounded && input.jump && (rules_.auto_bhop || jump_edge)) {
        out.state.velocity.z = rules_.jump_velocity;
        out.state.grounded = false;
        out.jumped = true;
    }

    // Gravity is applied every tick; the collision sweep clamps it on contact.
    out.state.velocity.z -= rules_.gravity * dt;

    const Vec3 pre_move_position = out.state.position;
    const Vec3 pre_move_velocity = out.state.velocity;
    const Vec3 half = hull_half_extents(out.state);
    const auto move = world.move_hull(out.state.position, out.state.velocity, half, dt);
    out.state.grounded = move.grounded;

    // Stair stepping: if a grounded move was blocked horizontally, try to climb a
    // low obstacle. Tall walls fail the probe and the blocked result is kept.
    if (was_grounded && move.grounded && (move.hit_x || move.hit_y)) {
        MovementState before = out.state;
        before.position = pre_move_position;
        before.velocity = pre_move_velocity;

        MovementState stepped;
        if (try_step_up(before, pre_move_velocity, half, world, rules_, dt, stepped)) {
            out.state = stepped;
        }
    }

    out.landed = !was_grounded && out.state.grounded;

    return out;
}

} // namespace ose
