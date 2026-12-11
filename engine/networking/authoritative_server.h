#pragma once

#include "engine/movement/movement.h"
#include "engine/networking/protocol.h"

#include <cstdint>
#include <deque>

namespace ose::net {

// Single-player authoritative server core for the networking laboratory. It
// advances at a fixed tick, processes queued input commands in order, and produces
// snapshots. Multi-player/entity management arrives with the dedicated server.
class AuthoritativeServer {
  public:
    AuthoritativeServer(uint32_t player_id, MovementRules rules, CollisionWorld world,
                        double tick_seconds = 1.0 / 128.0);

    void receive_command(const InputCommand& command);
    void tick();

    [[nodiscard]] WorldSnapshot snapshot() const;
    [[nodiscard]] const MovementState& player_state() const {
        return state_;
    }
    [[nodiscard]] uint32_t last_processed_command() const {
        return last_processed_;
    }
    [[nodiscard]] uint32_t server_tick() const {
        return server_tick_;
    }
    [[nodiscard]] double server_time() const {
        return server_time_;
    }
    [[nodiscard]] std::size_t queued_commands() const {
        return commands_.size();
    }

  private:
    uint32_t player_id_;
    Movement movement_;
    CollisionWorld world_;
    MovementState state_;
    double tick_seconds_;
    double server_time_ = 0.0;
    uint32_t server_tick_ = 0;
    uint32_t last_processed_ = 0;
    bool has_last_processed_ = false;

    std::deque<InputCommand> commands_;
    MovementInput last_input_{};
    bool has_last_input_ = false;
};

} // namespace ose::net
