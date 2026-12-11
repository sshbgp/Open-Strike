#include "engine/networking/network_client.h"

#include <algorithm>
#include <cmath>
#include <span>
#include <utility>

namespace ose::net {

NetworkClient::NetworkClient(MovementRules rules, CollisionWorld world, Endpoint server,
                             double tick_seconds)
    : server_(std::move(server)), predictor_(0, rules, std::move(world), tick_seconds) {}

bool NetworkClient::open(std::string& error) {
    if (!socket_.open(error)) {
        return false;
    }
    if (!socket_.bind_address("0.0.0.0", 0, error)) {
        return false;
    }
    if (!socket_.set_non_blocking(error)) {
        return false;
    }

    ClientHello hello;
    hello.client_nonce = 1;
    hello.name = player_name_;
    hello.cookie = cookie_;
    if (!socket_.send_to(server_, serialize_client_hello(hello), error)) {
        return false;
    }
    last_hello_time_ = 0.0;
    return true;
}

void NetworkClient::close() {
    socket_.close();
}

InputCommand NetworkClient::send_input(const MovementInput& input, float yaw_degrees,
                                       float pitch_degrees, double now, bool zoom, bool use) {
    // Retry the handshake until the server assigns a player id.
    if (!welcome_received_ && !incompatible_ && now - last_hello_time_ >= 0.25) {
        ClientHello hello;
        hello.client_nonce = 1;
        hello.name = player_name_;
        hello.cookie = cookie_;
        std::string hello_error;
        if (socket_.send_to(server_, serialize_client_hello(hello), hello_error)) {
            last_hello_time_ = now;
        } else {
            last_error_ = hello_error;
        }
    }

    InputCommand command = predictor_.make_command(input, yaw_degrees, pitch_degrees);
    command.zoom = zoom;
    command.use = use;
    predictor_.predict(command);
    // Before the welcome the server has no session and drops inputs. They must not be resent in
    // later batches either: queued together they would sit in the server's one-per-tick queue
    // and add a permanent input delay.
    if (incompatible_ || !welcome_received_) {
        return command;
    }

    recent_commands_.push_back(command);
    if (recent_commands_.size() > 8) {
        recent_commands_.erase(recent_commands_.begin());
    }

    constexpr std::size_t kInputRedundancy = 4;
    const std::size_t count = std::min(kInputRedundancy, recent_commands_.size());
    const auto recent = std::span<const InputCommand>(recent_commands_);
    const std::vector<uint8_t> packet = serialize_input_batch(recent.last(count));
    std::string error;
    if (!socket_.send_to(server_, packet, error)) {
        last_error_ = error;
    }
    return command;
}

uint32_t NetworkClient::send_shot(const Vec3& origin, const Vec3& direction, uint32_t client_tick,
                                  uint8_t weapon_id) {
    if (!welcome_received_) {
        return 0;
    }

    ShotRequest shot;
    shot.sequence = next_shot_sequence_++;
    shot.client_tick = client_tick;
    shot.origin = origin;
    shot.direction = direction;
    shot.weapon_id = weapon_id;
    shot.session_generation = session_generation_;

    std::string error;
    if (!socket_.send_to(server_, serialize_shot_request(shot), error)) {
        last_error_ = error;
        return 0;
    }
    return shot.sequence;
}

uint32_t NetworkClient::send_throw(uint8_t grenade, const Vec3& direction, uint32_t client_tick,
                                   bool lob) {
    if (!welcome_received_ || incompatible_) {
        return 0;
    }
    ThrowRequest request;
    request.sequence = next_throw_sequence_++;
    request.client_tick = client_tick;
    request.grenade = grenade;
    request.direction = direction;
    request.lob = lob;
    request.session_generation = session_generation_;
    std::string error;
    if (!socket_.send_to(server_, serialize_throw_request(request), error)) {
        last_error_ = error;
        return 0;
    }
    return request.sequence;
}

uint32_t NetworkClient::send_chat(std::string_view text, bool team_only) {
    if (!welcome_received_ || !valid_chat_text(text)) {
        return 0;
    }
    ChatRequest request;
    request.sequence = next_economy_action_sequence_++;
    request.session_generation = session_generation_;
    request.team_only = team_only;
    request.text = std::string{text};
    std::string error;
    if (!socket_.send_to(server_, serialize_chat_request(request), error)) {
        last_error_ = error;
        return 0;
    }
    return request.sequence;
}

uint32_t NetworkClient::send_buy(uint8_t item) {
    if (!welcome_received_) {
        return 0;
    }
    BuyRequest request;
    request.sequence = next_economy_action_sequence_++;
    request.item = item;
    request.session_generation = session_generation_;
    std::string error;
    if (!socket_.send_to(server_, serialize_buy_request(request), error)) {
        last_error_ = error;
        return 0;
    }
    return request.sequence;
}

uint32_t NetworkClient::send_plant(const Vec3& position) {
    if (!welcome_received_) {
        return 0;
    }
    PlantRequest request;
    request.sequence = next_match_action_sequence_++;
    request.position = position;
    request.session_generation = session_generation_;
    std::string error;
    if (!socket_.send_to(server_, serialize_plant_request(request), error)) {
        last_error_ = error;
        return 0;
    }
    return request.sequence;
}

uint32_t NetworkClient::send_defuse() {
    if (!welcome_received_) {
        return 0;
    }
    DefuseRequest request;
    request.sequence = next_match_action_sequence_++;
    request.session_generation = session_generation_;
    std::string error;
    if (!socket_.send_to(server_, serialize_defuse_request(request), error)) {
        last_error_ = error;
        return 0;
    }
    return request.sequence;
}

uint32_t NetworkClient::send_team(uint8_t team) {
    if (!welcome_received_) {
        return 0;
    }
    TeamRequest request;
    request.sequence = next_match_action_sequence_++;
    request.team = team;
    request.session_generation = session_generation_;
    std::string error;
    if (!socket_.send_to(server_, serialize_team_request(request), error)) {
        last_error_ = error;
        return 0;
    }
    return request.sequence;
}

uint32_t NetworkClient::send_disconnect() {
    if (!socket_.is_open()) {
        return 0;
    }
    DisconnectRequest request;
    request.sequence = next_lifecycle_action_sequence_++;
    request.session_generation = session_generation_;
    std::string error;
    if (!socket_.send_to(server_, serialize_disconnect(request), error)) {
        last_error_ = error;
        return 0;
    }
    return request.sequence;
}

uint32_t NetworkClient::send_drop() {
    if (!welcome_received_) {
        return 0;
    }
    DropRequest request;
    request.sequence = next_weapon_action_sequence_++;
    request.session_generation = session_generation_;
    std::string error;
    if (!socket_.send_to(server_, serialize_drop_request(request), error)) {
        last_error_ = error;
        return 0;
    }
    return request.sequence;
}

uint32_t NetworkClient::send_reload() {
    if (!welcome_received_) {
        return 0;
    }
    ReloadRequest request;
    request.sequence = next_weapon_action_sequence_++;
    request.session_generation = session_generation_;
    std::string error;
    if (!socket_.send_to(server_, serialize_reload_request(request), error)) {
        last_error_ = error;
        return 0;
    }
    return request.sequence;
}

uint32_t NetworkClient::send_select_weapon(uint8_t slot) {
    if (!welcome_received_) {
        return 0;
    }
    SelectWeaponRequest request;
    request.sequence = next_weapon_action_sequence_++;
    request.slot = slot;
    request.session_generation = session_generation_;
    std::string error;
    if (!socket_.send_to(server_, serialize_select_weapon(request), error)) {
        last_error_ = error;
        return 0;
    }
    return request.sequence;
}

void NetworkClient::receive(double now) {
    std::string error;
    for (const ReceivedDatagram& datagram : socket_.receive_all(&error)) {
        const auto type = peek_packet_type(datagram.data);
        if (!type.has_value()) {
            continue;
        }

        if (*type == PacketType::server_challenge && !welcome_received_) {
            ServerChallenge challenge;
            if (deserialize_server_challenge(datagram.data, challenge) &&
                datagram.from == server_) {
                cookie_ = challenge.cookie;
                last_hello_time_ = -1.0e9; // answer on the next send_input
            }
            continue;
        }

        if (*type == PacketType::server_welcome) {
            ServerWelcome welcome;
            if (!deserialize_server_welcome(datagram.data, welcome)) {
                continue;
            }
            if (!(datagram.from == server_)) {
                continue;
            }
            if (expected_catalog_hash_ != 0 && welcome.catalog_hash != expected_catalog_hash_) {
                incompatible_ = true;
                last_error_ = "server has different weapon data (assets/weapons); update the game";
                continue;
            }
            if (expected_map_hash_ != 0 && welcome.map_hash != expected_map_hash_) {
                incompatible_ = true;
                last_error_ = "server has a different map; update the game";
                continue;
            }
            const double tick_seconds = 1.0 / static_cast<double>(welcome.tick_rate);
            if (std::abs(tick_seconds - server_tick_seconds_) > 1e-9) {
                server_tick_seconds_ = tick_seconds;
                predictor_.set_tick_seconds(tick_seconds);
            }
            player_id_ = welcome.player_id;
            session_generation_ = welcome.session_generation;
            next_shot_sequence_ = 1;
            next_throw_sequence_ = 1;
            next_economy_action_sequence_ = 1;
            next_weapon_action_sequence_ = 1;
            next_match_action_sequence_ = 1;
            next_lifecycle_action_sequence_ = 1;
            recent_commands_.clear();
            predictor_.reset_session(player_id_);
            interpolator_.clear();
            welcome_received_ = true;
            next_time_ping_time_ = now;
            continue;
        }

        if (*type == PacketType::time_ping) {
            TimePing ping;
            if (datagram.from == server_ && deserialize_time_ping(datagram.data, ping)) {
                TimePong pong;
                pong.sequence = ping.sequence;
                pong.client_time = ping.client_time;
                pong.server_time = clock_sync_.estimated_server_time(now);
                pong.server_tick = 0;
                std::string send_error;
                if (!socket_.send_to(server_, serialize_time_pong(pong), send_error)) {
                    last_error_ = send_error;
                }
            }
            continue;
        }

        if (*type == PacketType::time_pong) {
            TimePong pong;
            if (datagram.from == server_ && deserialize_time_pong(datagram.data, pong)) {
                clock_sync_.add_sample(pong.client_time, now, pong.server_time);
            }
            continue;
        }

        if (*type != PacketType::world_snapshot || !(datagram.from == server_)) {
            continue;
        }

        WorldSnapshot snapshot;
        if (!deserialize_snapshot(datagram.data, snapshot)) {
            continue;
        }
        predictor_.apply_snapshot(snapshot);
        interpolator_.add_snapshot(snapshot);
        latest_players_ = snapshot.players;
        latest_dropped_ = snapshot.dropped;
        latest_grenades_ = snapshot.grenades;
        latest_smoke_holes_ = snapshot.smoke_holes;
        latest_chat_ = snapshot.chat;
        ++snapshots_received_;

        round_phase_ = snapshot.round_phase;
        round_end_reason_ = snapshot.round_end_reason;
        round_number_ = snapshot.round_number;
        score_terrorists_ = snapshot.score_terrorists;
        score_counter_terrorists_ = snapshot.score_counter_terrorists;
        phase_time_left_ = snapshot.phase_time_left;
        bomb_ = snapshot.bomb;

        alive_terrorists_ = 0;
        alive_counter_terrorists_ = 0;
        for (const PlayerSnapshot& player : snapshot.players) {
            if (!player.alive) {
                continue;
            }
            if (player.team == 1) {
                ++alive_terrorists_;
            } else if (player.team == 2) {
                ++alive_counter_terrorists_;
            }
        }

        for (const PlayerSnapshot& player : snapshot.players) {
            if (player.player_id == player_id_) {
                health_ = player.health;
                armor_ = player.armor;
                team_ = player.team;
                alive_ = player.alive;
                spectate_target_ = player.spectate_target;
                money_ = player.money;
                active_weapon_ = player.active_weapon;
                primary_weapon_ = player.primary_weapon;
                secondary_weapon_ = player.secondary_weapon;
                equipment_weapon_ = player.equipment_weapon;
                ammo_ = player.ammo;
                reserve_ = player.reserve;
                reloading_ = player.reloading;
                break;
            }
        }
    }
    if (welcome_received_ && now >= next_time_ping_time_) {
        TimePing ping;
        ping.sequence = next_time_sequence_++;
        ping.client_time = now;
        if (!socket_.send_to(server_, serialize_time_ping(ping), error)) {
            last_error_ = error;
        }
        next_time_ping_time_ = now + 0.5;
    }

    if (!error.empty()) {
        last_error_ = error;
    }
}

} // namespace ose::net
