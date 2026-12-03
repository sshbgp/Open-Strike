#include "engine/movement/movement_validation.h"

#include <algorithm>
#include <cmath>

namespace ose {

MovementValidationResult validate_tick(const MovementState& previous, const MovementState& next,
                                       const MovementRules& rules,
                                       const MovementValidationLimits& limits) {
    MovementValidationResult result;

    if (!is_finite(next.position) || !is_finite(next.velocity)) {
        result.ok = false;
        result.reason = "non-finite movement state";
        return result;
    }

    result.horizontal_speed = length_2d(next.velocity);
    result.vertical_speed = std::abs(next.velocity.z);
    result.displacement = length(next.position - previous.position);

    const float allowed_horizontal = std::max(limits.max_horizontal_speed, rules.max_speed * 1.25f);
    const float allowed_vertical = std::max(
        limits.max_vertical_speed, rules.jump_velocity + rules.gravity * rules.fixed_dt * 2.0f);

    if (result.horizontal_speed > allowed_horizontal) {
        result.ok = false;
        result.reason = "horizontal speed exceeds limit";
        return result;
    }
    if (result.vertical_speed > allowed_vertical) {
        result.ok = false;
        result.reason = "vertical speed exceeds limit";
        return result;
    }
    if (result.displacement > limits.max_displacement_per_tick) {
        result.ok = false;
        result.reason = "displacement per tick exceeds limit";
        return result;
    }

    return result;
}

MovementValidationResult validate_claimed_state(const MovementState& server_state,
                                                const MovementState& claimed_state,
                                                const MovementValidationLimits& limits) {
    MovementValidationResult result;

    if (!is_finite(claimed_state.position) || !is_finite(claimed_state.velocity)) {
        result.ok = false;
        result.reason = "non-finite claimed state";
        return result;
    }

    result.horizontal_speed = length_2d(claimed_state.velocity);
    result.vertical_speed = std::abs(claimed_state.velocity.z);
    result.position_error = length(claimed_state.position - server_state.position);
    result.velocity_error = length(claimed_state.velocity - server_state.velocity);

    if (result.position_error > limits.max_position_error) {
        result.ok = false;
        result.reason = "client position deviates from server state";
        return result;
    }
    if (result.velocity_error > limits.max_velocity_error) {
        result.ok = false;
        result.reason = "client velocity deviates from server state";
        return result;
    }

    return result;
}

} // namespace ose
