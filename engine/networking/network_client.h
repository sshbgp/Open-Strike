#pragma once

#include "engine/networking/clock_sync.h"
#include "engine/networking/predicting_client.h"
#include "engine/networking/snapshot_interpolation.h"
#include "engine/networking/udp_socket.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ose::net {

// Real-UDP client wrapper around prediction, interpolation and the hello/welcome
// handshake. The client starts with player id 0 until the server assigns one.
class NetworkClient {
  public:
    NetworkClient(MovementRules rules, CollisionWorld world, Endpoint server,
                  double tick_seconds = 1.0 / 128.0);

    [[nodiscard]] bool open(std::string& error);
    void close();

    // `zoom` is the scope the player wants; the server decides whether they are scoped.
    [[nodiscard]] InputCommand send_input(const MovementInput& input, float yaw_degrees,
                                          float pitch_degrees, double now, bool zoom = false,
                                          bool use = false);
    // Sends a shot request; client_tick should be the tick of the command the shot
    // belongs to. Returns the shot sequence (0 if no welcome yet).
    uint32_t send_shot(const Vec3& origin, const Vec3& direction, uint32_t client_tick,
                       uint8_t weapon_id);
    // The local weapon_catalog_hash(); a server with a different catalog is refused.
    void set_expected_catalog_hash(uint32_t hash) {
        expected_catalog_hash_ = hash;
    }
    // collision_fingerprint() of the map the client loaded. 0 skips the check.
    void set_expected_map_hash(uint32_t hash) {
        expected_map_hash_ = hash;
    }
    // True after a server refused (different weapon data); last_error() says why.
    [[nodiscard]] bool incompatible() const {
        return incompatible_;
    }
    // The server's simulation step from its welcome (1/128 until then).
    [[nodiscard]] double server_tick_seconds() const {
        return server_tick_seconds_;
    }
    // Throws a carried grenade; the server decides everything but the aim. Returns the sequence.
    uint32_t send_throw(uint8_t grenade, const Vec3& direction, uint32_t client_tick, bool lob);
    uint32_t send_buy(uint8_t item);
    uint32_t send_chat(std::string_view text, bool team_only);
    uint32_t send_plant(const Vec3& position);
    uint32_t send_defuse();
    uint32_t send_reload();
    uint32_t send_drop();
    // team: kTeamSpectate, kTeamTerrorist, kTeamCounterTerrorist, or kTeamSpectateNext.
    uint32_t send_team(uint8_t team);
    // Tells the server to drop this player now. Safe to call when the socket is open and no
    // welcome has arrived yet. Returns 0 when nothing was sent.
    uint32_t send_disconnect();
    uint32_t send_select_weapon(uint8_t slot);
    void receive(double now);

    [[nodiscard]] const MovementState& predicted_state() const {
        return predictor_.predicted_state();
    }
    [[nodiscard]] const SnapshotInterpolator& interpolator() const {
        return interpolator_;
    }
    [[nodiscard]] uint32_t last_acknowledged() const {
        return predictor_.last_acknowledged();
    }
    [[nodiscard]] float last_prediction_error() const {
        return predictor_.last_prediction_error();
    }
    [[nodiscard]] double average_prediction_error() const {
        return predictor_.average_prediction_error();
    }
    [[nodiscard]] uint64_t snapshots_received() const {
        return snapshots_received_;
    }
    [[nodiscard]] const Endpoint& server() const {
        return server_;
    }
    [[nodiscard]] bool set_player_name(std::string name) {
        if (!valid_player_name(name)) {
            return false;
        }
        player_name_ = std::move(name);
        return true;
    }
    [[nodiscard]] const std::string& last_error() const {
        return last_error_;
    }
    [[nodiscard]] uint16_t local_port() const {
        return socket_.local_port();
    }
    [[nodiscard]] bool clock_synced() const {
        return clock_sync_.valid();
    }
    [[nodiscard]] double rtt_seconds() const {
        return clock_sync_.rtt_seconds();
    }
    [[nodiscard]] double server_time_offset() const {
        return clock_sync_.offset_seconds();
    }
    [[nodiscard]] double estimated_server_time(double client_now) const {
        return clock_sync_.estimated_server_time(client_now);
    }

    [[nodiscard]] bool welcome_received() const {
        return welcome_received_;
    }
    [[nodiscard]] uint32_t player_id() const {
        return player_id_;
    }
    [[nodiscard]] float health() const {
        return health_;
    }
    [[nodiscard]] float armor() const {
        return armor_;
    }
    [[nodiscard]] uint8_t team() const {
        return team_;
    }
    [[nodiscard]] uint32_t spectate_target() const {
        return spectate_target_;
    }
    [[nodiscard]] bool alive() const {
        return alive_;
    }
    [[nodiscard]] int32_t money() const {
        return money_;
    }
    [[nodiscard]] uint8_t round_phase() const {
        return round_phase_;
    }
    [[nodiscard]] uint8_t round_end_reason() const {
        return round_end_reason_;
    }
    [[nodiscard]] uint16_t round_number() const {
        return round_number_;
    }
    [[nodiscard]] int16_t score_terrorists() const {
        return score_terrorists_;
    }
    [[nodiscard]] int16_t score_counter_terrorists() const {
        return score_counter_terrorists_;
    }
    [[nodiscard]] float phase_time_left() const {
        return phase_time_left_;
    }
    [[nodiscard]] const BombSnapshot& bomb() const {
        return bomb_;
    }
    [[nodiscard]] const std::vector<PlayerSnapshot>& latest_players() const {
        return latest_players_;
    }
    [[nodiscard]] const std::vector<ChatSnapshot>& latest_chat() const {
        return latest_chat_;
    }
    [[nodiscard]] const std::vector<SmokeHoleSnapshot>& latest_smoke_holes() const {
        return latest_smoke_holes_;
    }
    [[nodiscard]] const std::vector<GrenadeSnapshot>& latest_grenades() const {
        return latest_grenades_;
    }
    // Own player's entry from the latest snapshot (grenade counts, flash), or nullptr.
    [[nodiscard]] const PlayerSnapshot* local_player() const {
        for (const PlayerSnapshot& player : latest_players_) {
            if (player.player_id == player_id_) {
                return &player;
            }
        }
        return nullptr;
    }
    [[nodiscard]] const std::vector<DroppedWeaponSnapshot>& latest_dropped() const {
        return latest_dropped_;
    }
    // Weapon catalog indices (0xFF = none) for the local player.
    [[nodiscard]] uint8_t active_weapon() const {
        return active_weapon_;
    }
    [[nodiscard]] uint8_t primary_weapon() const {
        return primary_weapon_;
    }
    [[nodiscard]] uint8_t secondary_weapon() const {
        return secondary_weapon_;
    }
    [[nodiscard]] uint8_t equipment_weapon() const {
        return equipment_weapon_;
    }
    [[nodiscard]] uint16_t ammo() const {
        return ammo_;
    }
    [[nodiscard]] uint16_t reserve() const {
        return reserve_;
    }
    [[nodiscard]] bool reloading() const {
        return reloading_;
    }
    [[nodiscard]] int alive_terrorists() const {
        return alive_terrorists_;
    }
    [[nodiscard]] int alive_counter_terrorists() const {
        return alive_counter_terrorists_;
    }

  private:
    UdpSocket socket_;
    Endpoint server_;
    std::string player_name_ = "Player";
    PredictingClient predictor_;
    SnapshotInterpolator interpolator_;
    uint64_t snapshots_received_ = 0;
    bool welcome_received_ = false;
    bool incompatible_ = false;
    uint32_t expected_catalog_hash_ = 0;
    uint32_t expected_map_hash_ = 0;
    double server_tick_seconds_ = 1.0 / 128.0;
    double last_hello_time_ = -1.0e9;
    uint64_t cookie_ = 0; // handshake cookie from the server's challenge
    uint32_t player_id_ = 0;
    uint64_t session_generation_ = 0;
    uint32_t next_shot_sequence_ = 1;
    uint32_t next_economy_action_sequence_ = 1;
    uint32_t next_weapon_action_sequence_ = 1;
    uint32_t next_match_action_sequence_ = 1;
    uint32_t next_lifecycle_action_sequence_ = 1;
    uint32_t next_time_sequence_ = 1;
    double next_time_ping_time_ = 0.0;
    ClockSync clock_sync_;
    std::vector<InputCommand> recent_commands_;
    float health_ = 100.0f;
    float armor_ = 0.0f;
    uint8_t team_ = 0;
    uint32_t spectate_target_ = 0;
    bool alive_ = true;
    int32_t money_ = 0;

    uint8_t round_phase_ = 0;
    uint8_t round_end_reason_ = 0;
    uint16_t round_number_ = 0;
    int16_t score_terrorists_ = 0;
    int16_t score_counter_terrorists_ = 0;
    float phase_time_left_ = 0.0f;
    BombSnapshot bomb_;
    std::vector<PlayerSnapshot> latest_players_;
    std::vector<DroppedWeaponSnapshot> latest_dropped_;
    std::vector<GrenadeSnapshot> latest_grenades_;
    std::vector<SmokeHoleSnapshot> latest_smoke_holes_;
    std::vector<ChatSnapshot> latest_chat_;
    uint32_t next_throw_sequence_ = 1;
    uint8_t active_weapon_ = 0xFF;
    uint8_t primary_weapon_ = 0xFF;
    uint8_t secondary_weapon_ = 0xFF;
    uint8_t equipment_weapon_ = 0xFF;
    uint16_t ammo_ = 0;
    uint16_t reserve_ = 0;
    bool reloading_ = false;
    int alive_terrorists_ = 0;
    int alive_counter_terrorists_ = 0;

    std::string last_error_;
};

} // namespace ose::net
