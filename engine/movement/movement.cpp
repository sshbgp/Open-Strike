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

MovementRules make_movement_rules() {
    return {};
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
                    float wish_speed_cap) {
    const float wish_speed_capped = std::min(wish_speed, wish_speed_cap);
    const float current = dot(velocity, wish_dir);
    const float add_speed = wish_speed_capped - current;
    if (add_speed <= 0.0f) {
        return;
    }

    // Scale acceleration by requested speed while limiting the applied increment.
    const float accel_speed = std::min(accel * wish_speed * dt, add_speed);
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
    // the reference game clearances (55 u jump, 66 u crouch-jump; see AGENTS.md).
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
    out.state.stamina =
        std::clamp(out.state.stamina - rules_.stamina_recovery * dt, 0.0f, rules_.stamina_max);
    if (out.state.grounded && out.state.stamina > 0.0f) { // airborne strafing is not slowed
        const float fresh = 1.0f - out.state.stamina / 100.0f;
        wish_speed *= fresh * fresh;
    }

    // Source execution order: half gravity -> jump -> friction -> accelerate ->
    // move -> categorize -> remaining half gravity. Jumping must happen before
    // friction so a jump tick does not lose horizontal speed.
    out.state.velocity.z -= rules_.gravity * 0.5f * dt;

    const bool jump_edge = input.jump && !state.jump_held;
    out.state.jump_held = input.jump;
    if (out.state.grounded && jump_edge) {
        const float speed = length_2d(out.state.velocity);
        const float cap = rules_.max_speed * 1.1f;
        if (speed > cap && speed > 0.0001f) {
            out.state.velocity.x *= cap / speed;
            out.state.velocity.y *= cap / speed;
        }
        // Source adds the impulse to the current (half-gravity) vertical velocity
        // for a standing jump; a duck jump overwrites it.
        if (out.state.ducking > 0.5f) {
            out.state.velocity.z = rules_.jump_velocity;
        } else {
            out.state.velocity.z += rules_.jump_velocity;
        }
        out.state.velocity.z *= 1.0f - out.state.stamina / 100.0f; // a tired jump is lower
        out.state.stamina =
            std::min(rules_.stamina_max,
                     out.state.stamina + rules_.stamina_jump_cost * out.state.velocity.z);
        out.state.grounded = false;
        out.jumped = true;
    }

    if (out.state.grounded) {
        out.state.velocity.z = 0.0f;
        apply_ground_friction(out.state.velocity, dt, rules_);
        accelerate(out.state.velocity, wish, wish_speed, rules_.accelerate, dt);
        out.state.velocity.z = 0.0f;
    } else {
        air_accelerate(out.state.velocity, wish, wish_speed, rules_.air_accelerate, dt,
                       rules_.air_max_wishspeed);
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
    if (out.landed) {
        out.state.stamina =
            std::min(rules_.stamina_max, out.state.stamina + rules_.stamina_land_cost *
                                                                 std::max(0.0f, -state.velocity.z));
    }
    if (!out.state.grounded) {
        out.ground_normal = {0.0f, 0.0f, 1.0f};
    }
    return out;
}
} // namespace ose
