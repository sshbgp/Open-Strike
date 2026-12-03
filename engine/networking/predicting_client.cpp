#include "engine/networking/predicting_client.h"

#include <utility>

namespace ose::net {

PredictingClient::PredictingClient(uint32_t player_id, MovementRules rules, CollisionWorld world,
                                   double tick_seconds)
    : player_id_(player_id), movement_(rules), world_(std::move(world)),
      tick_seconds_(tick_seconds) {}

InputCommand PredictingClient::make_command(const MovementInput& input, float yaw_degrees) {
    InputCommand command;
    command.sequence = next_sequence_++;
    command.client_tick = client_tick_++;
    command.movement = input;
    command.yaw_degrees = yaw_degrees;
    return command;
}

void PredictingClient::predict(const InputCommand& command) {
    const MovementStep step = movement_.step(state_, command.movement, world_);
    state_ = step.state;
    unacked_.push_back(command);
}

void PredictingClient::apply_snapshot(const WorldSnapshot& snapshot) {
    const PlayerSnapshot* authoritative = nullptr;
    for (const PlayerSnapshot& player : snapshot.players) {
        if (player.player_id == player_id_) {
            authoritative = &player;
            break;
        }
    }
    if (authoritative == nullptr) {
        return;
    }

    last_prediction_error_ = length(state_.position - authoritative->position);
    error_sum_ += static_cast<double>(last_prediction_error_);
    ++error_samples_;

    state_.position = authoritative->position;
    state_.velocity = authoritative->velocity;
    state_.ducking = authoritative->ducking;
    state_.grounded = authoritative->grounded;
    state_.jump_held = authoritative->jump_held;

    last_acknowledged_ = authoritative->last_processed_command;
    while (!unacked_.empty() &&
           unacked_.front().sequence <= authoritative->last_processed_command) {
        unacked_.pop_front();
    }

    // Re-simulate commands the server has not processed yet.
    for (const InputCommand& command : unacked_) {
        const MovementStep step = movement_.step(state_, command.movement, world_);
        state_ = step.state;
    }
}

double PredictingClient::average_prediction_error() const {
    if (error_samples_ == 0) {
        return 0.0;
    }
    return error_sum_ / static_cast<double>(error_samples_);
}

} // namespace ose::net
