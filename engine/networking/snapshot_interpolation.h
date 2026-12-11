#pragma once

#include "engine/networking/protocol.h"

#include <cstdint>
#include <vector>

namespace ose::net {

struct InterpolatedPlayer {
    bool valid = false;
    bool position_known = true;
    bool audible = true;
    Vec3 position{};
    Vec3 velocity{};
    float ducking = 0.0f;
    float yaw_degrees = 0.0f;
    float pitch_degrees = 0.0f;
    bool grounded = true;
};

// Buffers authoritative snapshots and renders remote players slightly in the past.
// Interpolation delay is explicit and inspectable; it is never hidden.
class SnapshotInterpolator {
  public:
    explicit SnapshotInterpolator(double interpolation_delay_seconds = 0.05)
        : delay_seconds_(interpolation_delay_seconds) {}

    void set_delay(double seconds) {
        delay_seconds_ = seconds;
    }
    [[nodiscard]] double delay() const {
        return delay_seconds_;
    }

    void add_snapshot(const WorldSnapshot& snapshot);
    void clear() {
        snapshots_.clear();
    }

    [[nodiscard]] InterpolatedPlayer interpolate_player(uint32_t player_id,
                                                        double render_time) const;

  private:
    double delay_seconds_;
    std::vector<WorldSnapshot> snapshots_;
};

} // namespace ose::net
