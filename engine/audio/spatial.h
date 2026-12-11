#pragma once

// Positional audio: turns a world-space sound into gain + stereo pan for the listener.

#include <algorithm>
#include <cmath>

namespace ose::audio {

inline constexpr float kFootstepRange = 1100.0f;
inline constexpr float kGunshotRange = 4500.0f;

struct Spatial {
    float gain = 0.0f;       // 0..1, already includes distance falloff
    float pan = 0.0f;        // -1 left .. 1 right
    float lowpass_hz = 0.0f; // air absorption + head shadow: far and behind sounds lose highs
};

// Positions are any {x, y, z} type; `right` is the listener's unit right vector.
// Falloff is inverse-distance from `full_distance`, fading to silence at `max_distance`.
template <typename V>
[[nodiscard]] Spatial spatialize(const V& listener, const V& right, const V& source,
                                 float full_distance, float max_distance) {
    const float dx = source.x - listener.x;
    const float dy = source.y - listener.y;
    const float dz = source.z - listener.z;
    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (distance >= max_distance) {
        return {};
    }
    const float near = std::max(full_distance, 1.0f);
    float gain = near / std::max(distance, near);
    // Smoothly reach zero at max_distance so sounds never pop off.
    const float edge = 1.0f - distance / max_distance;
    gain *= std::min(1.0f, edge * 4.0f);
    float pan = 0.0f;
    if (distance > 1.0f) {
        pan = (dx * right.x + dy * right.y + dz * right.z) / distance;
        pan *= std::min(1.0f, distance / near); // very close sounds stay centred
        pan *= 0.8f;                            // keep a little of both ears, like real hearing
    }
    // Air absorbs highs with distance (full brightness up close, ~2.5 kHz at max range) and the
    // head shadows sounds from behind (needs `forward` = right rotated +90 degrees about Z).
    const float far = std::clamp(distance / max_distance, 0.0f, 1.0f);
    float cutoff = 16000.0f * std::pow(2500.0f / 16000.0f, far);
    if (distance > 1.0f) {
        const float forward = (dx * -right.y + dy * right.x) / distance; // forward = (-ry, rx)
        if (forward < 0.0f) {
            cutoff *= 1.0f + 0.55f * forward; // straight behind: 45% of the cutoff
        }
    }
    return {gain, std::clamp(pan, -1.0f, 1.0f), cutoff};
}

} // namespace ose::audio
