#pragma once

// Client scope state for weapons with a zoom FOV (snipers). Visual only: the camera FOV, mouse
// sensitivity and overlay change; the shot itself is still simulated by the server.
// shortcut: the server does not know the scope state, so scoped/unscoped accuracy is identical;
// send a scoped flag with shot requests (protocol bump) when no-scope balance matters.

namespace ose {

struct ScopeInput {
    float zoom_fov = 0.0f;    // held weapon's zoom FOV; 0 = no scope
    bool toggle = false;      // zoom button pressed this frame
    bool fired = false;       // a shot was fired this frame (bolt-action: drop out of the scope)
    bool blocked = false;     // dead, reloading, weapon switched, menu open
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

} // namespace ose
