#pragma once

#include "engine/movement/movement.h"

#include <string_view>

namespace ose {

// Conservative server-side checks. These are a first line of defence, not a
// replacement for re-simulating the client's commands. Tune with real data.
struct MovementValidationLimits {
    float max_horizontal_speed = 400.0f; // units / second
    float max_vertical_speed = 1600.0f;  // units / second
    float max_displacement_per_tick = 16.0f;
    float max_position_error = 4.0f; // client claim vs server state
    float max_velocity_error = 24.0f;
};

struct MovementValidationResult {
    bool ok = true;
    std::string_view reason{};
    float horizontal_speed = 0.0f;
    float vertical_speed = 0.0f;
    float displacement = 0.0f;
    float position_error = 0.0f;
    float velocity_error = 0.0f;
};

// Validates one simulated tick: finite state, plausible speeds and displacement.
[[nodiscard]] MovementValidationResult validate_tick(const MovementState& previous,
                                                     const MovementState& next,
                                                     const MovementRules& rules,
                                                     const MovementValidationLimits& limits = {});

// Compares a client's claimed state against authoritative server state.
[[nodiscard]] MovementValidationResult
validate_claimed_state(const MovementState& server_state, const MovementState& claimed_state,
                       const MovementValidationLimits& limits = {});

} // namespace ose
