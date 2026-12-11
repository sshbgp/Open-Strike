#include "engine/networking/predicting_client.h"
#include <algorithm>
#include <cmath>

#include <utility>

namespace ose::net {
namespace {

constexpr std::size_t kMaxUnackedCommands = 256;

[[nodiscard]] MovementRules with_tick_seconds(MovementRules rules, double tick_seconds) {
    rules.fixed_dt = static_cast<float>(tick_seconds);
    return rules;
}

} // namespace

PredictingClient::PredictingClient(uint32_t player_id, MovementRules rules, CollisionWorld world,
                                   double tick_seconds)
    : player_id_(player_id), movement_(with_tick_seconds(rules, tick_seconds)),
      world_(std::move(world)) {}

void PredictingClient::set_tick_seconds(double tick_seconds) {
    movement_ = Movement{with_tick_seconds(movement_.rules(), tick_seconds)};
}

InputCommand PredictingClient::make_command(const MovementInput& input, float yaw_degrees,
                                            float pitch_degrees) {
    InputCommand command;
    command.sequence = next_sequence_++;
    command.client_tick = client_tick_++;
    command.movement = input;
    command.yaw_degrees = yaw_degrees;
    command.pitch_degrees =
        static_cast<int8_t>(std::lround(std::clamp(pitch_degrees, -89.0f, 89.0f)));
    return command;
}

void PredictingClient::remember_bodies(const WorldSnapshot& snapshot) {
    bodies_.clear();
    for (const PlayerSnapshot& player : snapshot.players) {
        if (!player.alive || player.player_id == player_id_ || !player.position_known) {
            continue;
        }
        bodies_.push_back(RemoteBody{player.position, player.ducking});
    }
}

void PredictingClient::move_with_bodies(MovementState& state, const MovementInput& input) {
    // Same temporary boxes the server adds in GameServer::tick, removed before the next step.
    const std::size_t static_boxes = world_.boxes().size();
    for (const RemoteBody& body : bodies_) {
        MovementState other;
        other.position = body.feet;
        other.ducking = body.ducking;
        const Vec3 half = movement_.hull_half_extents(other);
        world_.add_box({{body.feet.x - half.x, body.feet.y - half.y, body.feet.z},
                        {body.feet.x + half.x, body.feet.y + half.y, body.feet.z + half.z * 2.0f}});
    }
    state = movement_.step(state, input, world_).state;
    world_.truncate_boxes(static_boxes);
}

void PredictingClient::reset_session(uint32_t player_id) {
    player_id_ = player_id;
    unacked_.clear();
    bodies_.clear();
    last_acknowledged_ = 0;
    last_prediction_error_ = 0.0f;
    error_sum_ = 0.0;
    error_samples_ = 0;
}

void PredictingClient::predict(const InputCommand& command) {
    move_with_bodies(state_, command.movement);
    unacked_.push_back(command);
    while (unacked_.size() > kMaxUnackedCommands) {
        unacked_.pop_front();
    }
}

void PredictingClient::apply_snapshot(const WorldSnapshot& snapshot) {
    remember_bodies(snapshot);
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
    state_.stamina = authoritative->stamina;
    state_.grounded = authoritative->grounded;
    state_.jump_held = authoritative->jump_held;

    last_acknowledged_ = authoritative->last_processed_command;
    while (!unacked_.empty() &&
           !serial_after(unacked_.front().sequence, authoritative->last_processed_command)) {
        unacked_.pop_front();
    }

    if (!authoritative->alive) {
        unacked_.clear();
        return;
    }

    // Re-simulate commands the server has not processed yet.
    for (const InputCommand& command : unacked_) {
        move_with_bodies(state_, command.movement);
    }
}

double PredictingClient::average_prediction_error() const {
    if (error_samples_ == 0) {
        return 0.0;
    }
    return error_sum_ / static_cast<double>(error_samples_);
}

} // namespace ose::net
