#pragma once

#include "engine/movement/movement.h"
#include "engine/networking/lag_compensation.h"
#include "engine/networking/protocol.h"
#include "engine/networking/udp_socket.h"
#include "engine/weapons/combat.h"
#include "engine/weapons/dropped_weapons.h"
#include "engine/weapons/weapon.h"
#include "engine/weapons/weapon_catalog.h"
#include "game/rules/match.h"

#include <array>
#include <cstdint>
#include <deque>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ose::server {

struct SpawnPoint {
    Vec3 position{};
    float yaw_degrees = 0.0f;
};

struct Bombsite {
    Aabb box{};
    std::string name;
};

struct BuyZone {
    Aabb box{};
    game::Team team = game::Team::none; // none means both teams
};

struct GameServerConfig {
    uint32_t max_clients = 16;
    double tick_seconds = 1.0 / 128.0;
    double client_timeout_seconds = 10.0;
    std::size_t history_ticks = 256;
    uint32_t max_packets_per_second = 4096;
    std::size_t max_packet_bytes = 1400;

    game::MatchConfig match_config;
    Vec3 terrorist_spawn{-200.0f, 0.0f, 0.0f};
    Vec3 counter_terrorist_spawn{200.0f, 0.0f, 0.0f};
    Aabb bombsite{{-50.0f, -50.0f, 0.0f}, {50.0f, 50.0f, 72.0f}};

    // Vector forms take precedence over the scalar compatibility fields above.
    std::vector<SpawnPoint> terrorist_spawns;
    std::vector<SpawnPoint> counter_terrorist_spawns;
    std::vector<Bombsite> bombsites;
    std::vector<BuyZone> buyzones;
    std::vector<StaticMaterialBox> combat_walls;
};

struct ClientSession {
    uint32_t player_id = 0;
    std::string name;
    net::Endpoint endpoint;
    MovementState state;
    uint32_t last_processed_command = 0;
    uint32_t last_client_tick = 0;
    MovementInput last_input{};
    bool has_last_input = false;
    float last_yaw_degrees = 0.0f;
    int8_t last_pitch_degrees = 0;
    uint32_t last_killer_id = 0;
    double last_seen = 0.0;
    float health = 100.0f;
    float armor = 0.0f;
    bool alive = true;
    game::Team team = game::Team::none;
    // Inventory: one weapon per slot (kNoWeapon when empty), indexed by WeaponSlot.
    std::array<WeaponId, 3> loadout{kNoWeapon, kNoWeapon, kNoWeapon};
    std::array<WeaponState, 3> weapon_states{};
    WeaponSlot active_slot = WeaponSlot::secondary;
    bool died_last_round = false;

    [[nodiscard]] WeaponId weapon_in(WeaponSlot slot) const {
        return loadout[static_cast<std::size_t>(slot)];
    }
    [[nodiscard]] WeaponId active_weapon_id() const {
        return weapon_in(active_slot);
    }
    std::deque<net::InputCommand> commands;
    // Maps processed command sequence -> server tick, for shot rewind.
    std::deque<std::pair<uint32_t, uint32_t>> command_ticks;
    uint64_t commands_received = 0;
    uint64_t commands_rejected = 0;
    uint64_t validation_failures = 0;
    uint64_t shots_received = 0;
    uint64_t shots_rejected = 0;
    uint64_t actions_rejected = 0;
    uint64_t packets_rejected = 0;
    double packet_window_start = 0.0;
    uint32_t packets_in_window = 0;
    double rtt_seconds = 0.0;
    bool has_rtt = false;
    uint32_t next_time_ping_sequence = 1;
    double next_time_ping_time = 0.0;
    uint32_t pending_time_ping_sequence = 0;
    double pending_time_ping_sent = 0.0;
};

struct ServerMessage {
    net::Endpoint endpoint;
    std::vector<uint8_t> data;
};

// Multi-client authoritative server core. Currently each player has an independent
// collision world (no player-vs-player collision yet), but snapshots contain every
// connected player and movement history is recorded for lag compensation.
class GameServer {
  public:
    GameServer(GameServerConfig config, MovementRules rules, CollisionWorld world);

    // Consumes one received datagram. Returns immediate responses (handshake
    // welcome); input/shot packets produce snapshots through the normal tick path.
    [[nodiscard]] std::vector<ServerMessage>
    handle_packet(const net::Endpoint& from, std::span<const uint8_t> data, double now);

    void tick(double now);

    [[nodiscard]] net::WorldSnapshot build_snapshot() const;
    [[nodiscard]] std::vector<std::pair<net::Endpoint, std::vector<uint8_t>>>
    build_snapshot_packets() const;
    [[nodiscard]] std::vector<ServerMessage> build_time_sync_packets(double now);

    [[nodiscard]] const std::vector<ClientSession>& sessions() const {
        return sessions_;
    }
    [[nodiscard]] std::size_t client_count() const {
        return sessions_.size();
    }
    [[nodiscard]] uint32_t tick_count() const {
        return server_tick_;
    }
    [[nodiscard]] double server_time() const {
        return server_time_;
    }
    [[nodiscard]] const net::LagCompensationHistory& history() const {
        return history_;
    }
    [[nodiscard]] const GameServerConfig& config() const {
        return config_;
    }
    [[nodiscard]] const DroppedWeapons& dropped_weapons() const {
        return dropped_;
    }
    [[nodiscard]] const game::Match& match() const {
        return match_;
    }

  private:
    [[nodiscard]] ClientSession* find_session(const net::Endpoint& endpoint);
    [[nodiscard]] ClientSession* find_or_create_session(const net::Endpoint& endpoint, double now);
    // Stateless handshake cookie for `endpoint`, valid for its 10-second window and the next.
    [[nodiscard]] uint64_t challenge_cookie(const net::Endpoint& endpoint, int64_t window) const;
    [[nodiscard]] bool valid_cookie(const net::Endpoint& endpoint, uint64_t cookie,
                                    double now) const;
    void handle_input_command(ClientSession& session, const net::InputCommand& command, double now);
    void handle_shot(ClientSession& shooter, const net::ShotRequest& shot);
    void handle_buy(ClientSession& session, const net::BuyRequest& request);
    void handle_plant(ClientSession& session, const net::PlantRequest& request);
    void handle_defuse(ClientSession& session, const net::DefuseRequest& request);
    void handle_reload(ClientSession& session, const net::ReloadRequest& request);
    void handle_select_weapon(ClientSession& session, const net::SelectWeaponRequest& request);
    void give_weapon(ClientSession& session, WeaponId id, bool make_active);
    // Throws the weapon in `slot` (never melee) into the world; switches away if it was held.
    void drop_weapon(ClientSession& session, WeaponSlot slot);
    void tick_dropped_weapons();
    void give_default_loadout(ClientSession& session);

    [[nodiscard]] Weapon& active_weapon(ClientSession& session);
    [[nodiscard]] const Weapon& active_weapon(const ClientSession& session) const;
    [[nodiscard]] WeaponState& active_weapon_state(ClientSession& session);
    [[nodiscard]] const WeaponState& active_weapon_state(const ClientSession& session) const;

    [[nodiscard]] game::Team choose_team() const;
    void respawn_session(ClientSession& session);
    void respawn_all();
    void sync_session_from_match(ClientSession& session);

    GameServerConfig config_;
    Movement movement_;
    CollisionWorld world_;
    net::LagCompensationHistory history_;
    std::vector<Weapon> weapons_; // one per catalog entry
    game::Match match_;

    std::vector<ClientSession> sessions_;
    DroppedWeapons dropped_;
    uint32_t next_player_id_ = 1;
    std::array<uint64_t, 2> cookie_secret_{};
    std::size_t next_terrorist_spawn_ = 0;
    std::size_t next_counter_terrorist_spawn_ = 0;
    uint32_t last_round_number_ = 0;

    uint32_t server_tick_ = 0;
    double server_time_ = 0.0;
};

} // namespace ose::server
