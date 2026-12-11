#include "engine/networking/authoritative_server.h"

#include <utility>

namespace ose::net {
namespace {

[[nodiscard]] PlayerSnapshot make_player_snapshot(uint32_t player_id, const MovementState& state,
                                                  uint32_t last_processed) {
    PlayerSnapshot snapshot;
    snapshot.player_id = player_id;
    snapshot.position = state.position;
    snapshot.velocity = state.velocity;
    snapshot.ducking = state.ducking;
    snapshot.stamina = state.stamina;
    snapshot.grounded = state.grounded;
    snapshot.jump_held = state.jump_held;
    snapshot.last_processed_command = last_processed;
    return snapshot;
}

} // namespace

AuthoritativeServer::AuthoritativeServer(uint32_t player_id, MovementRules rules,
                                         CollisionWorld world, double tick_seconds)
    : player_id_(player_id), movement_(rules), world_(std::move(world)),
      tick_seconds_(tick_seconds) {}

void AuthoritativeServer::receive_command(const InputCommand& command) {
    if (has_last_processed_ &&
        (!serial_after(command.sequence, last_processed_) || command.sequence == last_processed_)) {
        return; // duplicate or already processed
    }
    if (!commands_.empty() && !serial_after(command.sequence, commands_.back().sequence)) {
        return; // out of order
    }
    commands_.push_back(command);
}

void AuthoritativeServer::tick() {
    ++server_tick_;

    MovementInput input{};
    bool processed = false;
    if (!commands_.empty()) {
        const InputCommand command = commands_.front();
        commands_.pop_front();
        if (!has_last_processed_ || serial_after(command.sequence, last_processed_)) {
            last_processed_ = command.sequence;
            has_last_processed_ = true;
            input = command.movement;
            last_input_ = input;
            has_last_input_ = true;
            processed = true;
        }
    }

    // Held input approximates a server that keeps the last command active when the
    // next one has not arrived yet. Jump is edge-filtered by MovementState.
    if (!processed && has_last_input_) {
        input = last_input_;
    }

    const MovementStep step = movement_.step(state_, input, world_);
    state_ = step.state;
    server_time_ += tick_seconds_;
}

WorldSnapshot AuthoritativeServer::snapshot() const {
    WorldSnapshot snapshot;
    snapshot.server_time = server_time_;
    snapshot.server_tick = server_tick_;
    snapshot.players.push_back(make_player_snapshot(player_id_, state_, last_processed_));
    return snapshot;
}

} // namespace ose::net
