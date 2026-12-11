#pragma once

// Camera feel on top of the player's real view angles (render only, never the aim):
// aim punch from the spray, a short kick per shot, and a decaying shake from explosions.

#include "engine/core/math.h"
#include "engine/weapons/weapon_def.h"

#include <algorithm>
#include <cmath>

namespace ose::client {

struct ViewOffset {
    float yaw_degrees = 0.0f;
    float pitch_degrees = 0.0f;
};

// CS-style: the view follows this fraction of the recoil, so bullets land above the crosshair by
// the rest and the player sees the climb they must pull against (view_recoil_tracking).
inline ViewOffset aim_punch(float recoil_yaw, float recoil_pitch, float tracking) {
    tracking = std::clamp(tracking, 0.0f, 1.0f);
    return {recoil_yaw * tracking, recoil_pitch * tracking};
}

// Upward snap on each shot that settles in ~0.15 s; heavier guns kick harder.
inline float shot_kick_degrees(WeaponCategory category, float seconds_since_shot) {
    if (seconds_since_shot < 0.0f || seconds_since_shot > 0.3f) {
        return 0.0f;
    }
    float strength = 0.3f;
    switch (category) {
    case WeaponCategory::pistol:
        strength = 0.25f;
        break;
    case WeaponCategory::sniper:
        strength = 1.2f;
        break;
    case WeaponCategory::shotgun:
        strength = 0.9f;
        break;
    case WeaponCategory::heavy:
        strength = 0.35f;
        break;
    case WeaponCategory::melee:
    case WeaponCategory::equipment:
        strength = 0.0f;
        break;
    default:
        break;
    }
    return strength * std::exp(-seconds_since_shot * 22.0f);
}

class CameraShake {
  public:
    // A new shake replaces a weaker one still running (two bangs do not stack into a seizure).
    void add(float amplitude_degrees, float duration_seconds) {
        if (amplitude_degrees * 1.0f >= current_amplitude()) {
            amplitude_ = amplitude_degrees;
            duration_ = std::max(duration_seconds, 0.01f);
            left_ = duration_;
        }
    }
    void update(float dt) {
        left_ = std::max(0.0f, left_ - dt);
        time_ += dt;
    }
    [[nodiscard]] float current_amplitude() const {
        return left_ > 0.0f ? amplitude_ * (left_ / duration_) : 0.0f;
    }
    [[nodiscard]] ViewOffset offset() const {
        const float a = current_amplitude();
        return {a * std::sin(time_ * 53.0f), a * std::sin(time_ * 71.0f + 1.3f)};
    }

  private:
    float amplitude_ = 0.0f;
    float duration_ = 1.0f;
    float left_ = 0.0f;
    float time_ = 0.0f;
};

// Explosion shake felt at `distance` (game units): full at the blast, none past 600 units.
inline float explosion_shake_degrees(float distance) {
    return 2.5f * std::clamp(1.0f - distance / 600.0f, 0.0f, 1.0f);
}

// Brass case ejected from the right of the gun: starts a little ahead/right/below the eye,
// flies right and up, falls under the particle gravity. `jitter` in [-0.5, 0.5].
struct ShellLaunch {
    Vec3 position{};
    Vec3 velocity{};
};

inline ShellLaunch shell_casing(const Vec3& eye, const Vec3& forward, const Vec3& right,
                                float jitter) {
    ShellLaunch shell;
    shell.position = eye + forward * 26.0f + right * 7.0f + Vec3{0.0f, 0.0f, -6.0f};
    shell.velocity =
        right * (110.0f + 30.0f * jitter) + forward * (20.0f * jitter) + Vec3{0.0f, 0.0f, 90.0f};
    return shell;
}

} // namespace ose::client
