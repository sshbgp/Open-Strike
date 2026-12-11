#pragma once

#include "engine/networking/protocol.h"

#include <cmath>
#include <cstdint>

// Scope state for weapons with a zoom FOV (snipers). The client keeps its own copy for the camera,
// sensitivity and overlay and sends the wanted state in every input command. The server owns the
// state used for accuracy (server/simulation/game_server.cpp) and applies the same rules as below.

namespace ose {

struct ScopeInput {
    float zoom_fov = 0.0f; // held weapon's zoom FOV; 0 = no scope
    bool toggle = false;   // zoom button pressed this frame
    bool fired = false;    // a shot was fired this frame (bolt-action: drop out of the scope)
    bool blocked = false;  // dead, reloading, weapon switched, menu open
};

[[nodiscard]] constexpr bool next_scoped(bool scoped, const ScopeInput& in) {
    if (in.zoom_fov <= 0.0f || in.blocked || in.fired) {
        return false;
    }
    return in.toggle ? !scoped : scoped;
}

// Mouse sensitivity while scoped scales with the FOV ratio so aim feels the same on screen.
[[nodiscard]] constexpr float scoped_sensitivity_scale(bool scoped, float zoom_fov, float fov) {
    return scoped && zoom_fov > 0.0f && fov > 0.0f ? zoom_fov / fov : 1.0f;
}

// A scope only gives scoped accuracy once it has been held this long, so a shot sent on the same
// tick as the zoom input is a no-scope shot.
inline constexpr double kScopeInSeconds = 0.1;

[[nodiscard]] inline uint32_t scope_in_ticks(double tick_seconds) {
    return tick_seconds > 0.0
               ? static_cast<uint32_t>(std::ceil(kScopeInSeconds / tick_seconds - 1e-9))
               : 0u;
}

// True when a shot on `shot_tick` gets scoped accuracy: scoped since `start_tick` (the first input
// tick that carried the zoom) for at least kScopeInSeconds. Ticks are client input ticks.
[[nodiscard]] inline bool scope_settled(bool scoped, uint32_t start_tick, uint32_t shot_tick,
                                        double tick_seconds) {
    if (!scoped || (shot_tick != start_tick && !ose::net::serial_before(start_tick, shot_tick))) {
        return false;
    }
    return ose::net::serial_delta(start_tick, shot_tick) >= scope_in_ticks(tick_seconds);
}

} // namespace ose
