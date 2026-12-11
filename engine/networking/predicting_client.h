#pragma once

#include "engine/movement/movement.h"
#include "engine/networking/protocol.h"

#include <cstdint>
#include <deque>
#include <vector>

namespace ose::net {

// Client-side prediction and server reconciliation for one local player.
// The client predicts movement immediately, stores unacknowledged commands, and on
// a snapshot resets to the authoritative state and replays the remaining commands.
class PredictingClient {
  public:
    PredictingClient(uint32_t player_id, MovementRules rules, CollisionWorld world,
                     double tick_seconds = 1.0 / 128.0);

    [[nodiscard]] InputCommand make_command(const MovementInput& input, float yaw_degrees = 0.0f,
                                            float pitch_degrees = 0.0f);

    void predict(const InputCommand& command);
    void apply_snapshot(const WorldSnapshot& snapshot);

    [[nodiscard]] const MovementState& predicted_state() const {
        return state_;
    }
    [[nodiscard]] uint32_t player_id() const {
        return player_id_;
    }
    void set_player_id(uint32_t player_id) {
        player_id_ = player_id;
    }
    // Clear pre-welcome/previous-session predicted commands and metrics on reconnect.
    void reset_session(uint32_t player_id);
    // Predict with the server's simulation step (from its welcome).
    void set_tick_seconds(double tick_seconds);
    [[nodiscard]] uint32_t next_sequence() const {
        return next_sequence_;
    }
    [[nodiscard]] uint32_t last_acknowledged() const {
        return last_acknowledged_;
    }
    [[nodiscard]] std::size_t unacked_commands() const {
        return unacked_.size();
    }
    [[nodiscard]] float last_prediction_error() const {
        return last_prediction_error_;
    }
    [[nodiscard]] double average_prediction_error() const;

    // Test/debug helper: simulate a misprediction without a network.
    void debug_nudge_position(const Vec3& delta) {
        state_.position += delta;
    }

  private:
    // Visible players' hulls, taken from the latest snapshot. Hidden enemies are omitted rather
    // than creating false collision boxes from their redacted or quantized audio positions.
    struct RemoteBody {
        Vec3 feet{};
        float ducking = 0.0f;
    };

    void remember_bodies(const WorldSnapshot& snapshot);
    void move_with_bodies(MovementState& state, const MovementInput& input);
    uint32_t player_id_;
    Movement movement_;
    CollisionWorld world_;
    MovementState state_;

    std::deque<InputCommand> unacked_;
    uint32_t next_sequence_ = 1;
    uint32_t client_tick_ = 0;
    uint32_t last_acknowledged_ = 0;

    float last_prediction_error_ = 0.0f;
    double error_sum_ = 0.0;
    uint64_t error_samples_ = 0;
    std::vector<RemoteBody> bodies_;
};

} // namespace ose::net
