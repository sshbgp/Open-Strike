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

void apply_ground_friction(Vec3& velocity, float dt, const MovementRules& rules,
                           float surface_friction) {
    const float speed = length(velocity);
    if (speed < 0.1f) {
        velocity = {};
        return;
    }

    const float control = std::max(speed, rules.stop_speed);
    const float drop = control * rules.friction * std::max(surface_friction, 0.0f) * dt;
    const float new_speed = std::max(speed - drop, 0.0f);
    const float scale = new_speed / speed;
    velocity *= scale;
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
    // In the air the hull shrinks and grows around its centre, so ducking lifts the feet by half
    // the height lost (crouch-jump) and standing up lowers them again. This matches the measured
    // CS:GO clearances (55 u jump, 66 u crouch-jump; see docs/movement.md).
    const float height_lost = rules_.standing_height - rules_.crouched_height;
    const float air_shift = was_grounded ? 0.0f : 0.5f * height_lost;
    const float target_duck = input.crouch ? 1.0f : 0.0f;
    float allowed_duck = target_duck;
    if (allowed_duck < out.state.ducking) {
        const Vec3 standing_half{rules_.half_width, rules_.half_width,
                                 rules_.standing_height * 0.5f};
        const Vec3 stood_feet =
            out.state.position - Vec3{0.0f, 0.0f, air_shift * out.state.ducking};
        if (world.hull_overlaps_solid(stood_feet, standing_half)) {
            allowed_duck = out.state.ducking;
        }
    }
    const float duck_rate = rules_.duck_time > 0.0f ? dt / rules_.duck_time : 1.0f;
    const float previous_duck = out.state.ducking;
    out.state.ducking = move_toward(out.state.ducking, allowed_duck, duck_rate);
    out.state.position.z += air_shift * (out.state.ducking - previous_duck);

    // Wish direction and speed.
    Vec3 wish = input.wish_dir;
    wish.z = 0.0f;
    if (length_squared(wish) > kEpsilon * kEpsilon) {
        wish = normalized(wish);
    } else {
        wish = {};
    }

    float wish_speed =
        input.max_speed > 0.0f ? std::min(input.max_speed, rules_.max_speed) : rules_.max_speed;
    if (input.walk) {
        wish_speed *= rules_.walk_speed_factor;
    }
    if (out.state.grounded && out.state.ducking > 0.0f) {
        wish_speed *= 1.0f - (1.0f - rules_.duck_speed_factor) * out.state.ducking;
    }

    // Source execution order: half gravity -> jump -> friction -> accelerate ->
    // move -> categorize -> remaining half gravity. Jumping must happen before
    // friction so a jump tick does not lose horizontal speed.
    out.state.velocity.z -= rules_.gravity * 0.5f * dt;

    const bool jump_edge = input.jump && !state.jump_held;
    out.state.jump_held = input.jump;
    if (out.state.grounded && input.jump && (rules_.auto_bhop || jump_edge)) {
        // CS:GO matchmaking caps horizontal speed carried into a jump at 1.1x
        // base speed. Servers/KZ configs can enable unrestricted bunnyhopping.
        if (!rules_.enable_bunnyhopping) {
            const float speed = length_2d(out.state.velocity);
            const float cap = rules_.max_speed * rules_.bunnyhop_max_speed_factor;
            if (speed > cap && speed > 0.0001f) {
                out.state.velocity.x *= cap / speed;
                out.state.velocity.y *= cap / speed;
            }
        }
        // Source adds the impulse to the current (half-gravity) vertical velocity
        // for a standing jump; a duck jump overwrites it.
        if (out.state.ducking > 0.5f) {
            out.state.velocity.z = rules_.jump_velocity;
        } else {
            out.state.velocity.z += rules_.jump_velocity;
        }
        out.state.grounded = false;
        out.jumped = true;
    }

    if (out.state.grounded) {
        out.state.velocity.z = 0.0f;
        apply_ground_friction(out.state.velocity, dt, rules_);
        accelerate(out.state.velocity, wish, wish_speed, rules_.accelerate, dt);
        out.state.velocity.z = 0.0f;
    } else {
        float surface_multiplier = 1.0f;
        if (rules_.apply_deadstrafe && out.state.velocity.z > 0.0f) {
            // Source leaves surface friction at 0.25 after an upward-moving
            // airborne categorisation; the next AirMove uses it.
            surface_multiplier = 0.25f;
        }
        air_accelerate(out.state.velocity, wish, wish_speed, rules_.air_accelerate, dt,
                       rules_.air_max_wishspeed, surface_multiplier);
    }

    out.state.velocity.x =
        std::clamp(out.state.velocity.x, -rules_.max_velocity, rules_.max_velocity);
    out.state.velocity.y =
        std::clamp(out.state.velocity.y, -rules_.max_velocity, rules_.max_velocity);
    out.state.velocity.z =
        std::clamp(out.state.velocity.z, -rules_.max_velocity, rules_.max_velocity);

    const Vec3 pre_move_position = out.state.position;
    const Vec3 pre_move_velocity = out.state.velocity;
    const Vec3 half = hull_half_extents(out.state);
    const auto move = world.move_hull(out.state.position, out.state.velocity, half, dt);
    out.state.grounded = move.grounded;
    out.ground_normal = move.ground_normal;
    out.stuck = move.stuck;

    // Stair stepping: if a grounded move was blocked horizontally, try to climb a
    // low obstacle. Tall walls fail the probe and the blocked result is kept.
    if (was_grounded && move.grounded && (move.hit_x || move.hit_y)) {
        MovementState before = out.state;
        before.position = pre_move_position;
        before.velocity = pre_move_velocity;

        MovementState stepped;
        if (try_step_up(before, pre_move_velocity, half, world, rules_, dt, stepped)) {
            out.state = stepped;
            out.ground_normal = {0.0f, 0.0f, 1.0f};
            out.stuck = false;
        }
    }

    // StayOnGround/step-down: do not launch off small descents. Probe down by one
    // step when a previously grounded player loses contact without jumping.
    if (was_grounded && !out.jumped && !out.state.grounded && out.state.velocity.z <= 0.0f) {
        MovementState probe = out.state;
        probe.velocity = {0.0f, 0.0f, -rules_.step_height};
        const auto down = world.move_hull(probe.position, probe.velocity, half, 1.0f);
        const float drop = out.state.position.z - probe.position.z;
        if (down.grounded && down.ground_normal.z >= rules_.walkable_normal_z && drop >= -0.1f &&
            drop <= rules_.step_height + 0.1f) {
            out.state.position = probe.position;
            out.state.grounded = true;
            out.state.velocity.z = 0.0f;
            out.ground_normal = down.ground_normal;
            out.stuck = down.stuck;
        }
    }

    // Remaining half gravity, then clamp vertical velocity if standing.
    if (!out.state.grounded) {
        out.state.velocity.z -= rules_.gravity * 0.5f * dt;
        out.state.velocity.z =
            std::clamp(out.state.velocity.z, -rules_.max_velocity, rules_.max_velocity);
    } else {
        out.state.velocity.z = 0.0f;
    }

    out.landed = !was_grounded && out.state.grounded;
    if (!out.state.grounded) {
        out.ground_normal = {0.0f, 0.0f, 1.0f};
    }
    return out;
}
} // namespace ose
