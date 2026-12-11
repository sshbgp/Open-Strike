#pragma once

#include "engine/movement/movement.h"
#include "engine/networking/lag_compensation.h"
#include "engine/networking/protocol.h"
#include "engine/networking/udp_socket.h"
#include "engine/weapons/combat.h"
#include "engine/weapons/dropped_weapons.h"
#include "engine/weapons/grenade.h"
#include "engine/weapons/weapon.h"
#include "engine/weapons/weapon_catalog.h"
#include "game/rules/match.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ose::server {

inline constexpr std::size_t kMaxQueuedCommands = 64;
inline constexpr std::size_t kMaxCommandTicks = 256;
inline constexpr std::size_t kMaxPendingActions = 32;
inline constexpr std::size_t kCommandQueueCapacity = kMaxQueuedCommands + 1;

template <typename T, std::size_t Capacity> class FixedRingBuffer {
    static_assert(Capacity > 0);

  public:
    [[nodiscard]] std::size_t size() const {
        return size_;
    }
    [[nodiscard]] bool empty() const {
        return size_ == 0;
    }
    [[nodiscard]] T& front() {
        return elements_[head_];
    }
    [[nodiscard]] const T& front() const {
        return elements_[head_];
    }
    [[nodiscard]] T& back() {
        return (*this)[size_ - 1];
    }
    [[nodiscard]] const T& back() const {
        return (*this)[size_ - 1];
    }
    [[nodiscard]] T& operator[](std::size_t index) {
        return elements_[physical_index(index)];
    }
    [[nodiscard]] const T& operator[](std::size_t index) const {
        return elements_[physical_index(index)];
    }

    bool push_back(const T& value) {
        if (size_ == Capacity) {
            return false;
        }
        elements_[physical_index(size_)] = value;
        ++size_;
        return true;
    }

    void push_back_overwrite(const T& value) {
        if (size_ == Capacity) {
            elements_[head_] = value;
            head_ = (head_ + 1) % Capacity;
            return;
        }
        (void)push_back(value);
    }

    bool insert(std::size_t index, const T& value) {
        if (size_ == Capacity || index > size_) {
            return false;
        }
        for (std::size_t i = size_; i > index; --i) {
            (*this)[i] = std::move((*this)[i - 1]);
        }
        (*this)[index] = value;
        ++size_;
        return true;
    }

    void pop_front() {
        if (size_ == 0) {
            return;
        }
        head_ = (head_ + 1) % Capacity;
        --size_;
        if (size_ == 0) {
            head_ = 0;
        }
    }

    void clear() {
        head_ = 0;
        size_ = 0;
    }

  private:
    [[nodiscard]] std::size_t physical_index(std::size_t index) const {
        return (head_ + index) % Capacity;
    }

    std::array<T, Capacity> elements_{};
    std::size_t head_ = 0;
    std::size_t size_ = 0;
};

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

inline constexpr std::size_t kChallengeTrackingCapacity = 256;
inline constexpr uint32_t kDefaultChallengeResponsesPerWindow = 4;
inline constexpr double kChallengeWindowSeconds = 1.0;

struct ChallengeBucket {
    net::Endpoint endpoint;
    double window_start = 0.0;
    uint32_t count = 0;
    bool occupied = false;
};

struct GameServerConfig {
    uint32_t max_clients = 16;
    double tick_seconds = 1.0 / 128.0;
    double client_timeout_seconds = 10.0;
    std::size_t history_ticks = 256;
    uint32_t max_packets_per_second = 4096;
    std::size_t max_packet_bytes = 1400;
    uint32_t challenge_responses_per_window = kDefaultChallengeResponsesPerWindow;
    double challenge_window_seconds = kChallengeWindowSeconds;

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
    // Secret for the server's spread randomness. 0 = random per process (production); tests set a
    // value to make shots reproducible. Never sent to clients.
    uint64_t shot_seed_secret = 0;
};

// A weapon action waiting for the tick that processes it. Shots wait until the input command of
// their client tick has been simulated; reload/select/drop queue behind them, so the server
// applies them in the order the client did them.
struct PendingAction {
    enum class Kind : uint8_t { shot, reload, select, drop, throw_grenade };
    Kind kind = Kind::shot;
    uint32_t sequence = 0;
    net::ShotRequest shot{};
    net::ThrowRequest throw_request{};
    uint8_t slot = 0;           // select
    uint32_t received_tick = 0; // server tick on arrival (stale shots are dropped)
};

struct ClientSession {
    uint32_t player_id = 0;
    std::string name;
    net::Endpoint endpoint;
    uint64_t session_generation = 0;
    MovementState state;
    uint32_t last_processed_command = 0;
    bool has_last_processed_command = false;
    uint32_t last_client_tick = 0;
    bool has_last_client_tick = false;
    MovementInput last_input{};
    bool has_last_input = false;
    bool last_use = false;     // use held on the last real command; repeated across a gap
    double plant_seconds = 0;  // time use has been held still on a bombsite this attempt
    double defuse_seconds = 0; // time use has been held still in reach of the bomb this attempt
    bool has_defuse_kit = false;
    // Highest client tick already stepped, including ticks that held `last_input` while no command
    // had arrived. A command at or below this tick is acknowledged and does not move again.
    uint32_t covered_client_tick = 0;
    float last_yaw_degrees = 0.0f;
    int8_t last_pitch_degrees = 0;
    uint32_t last_killer_id = 0;
    double last_seen = 0.0;
    float health = 100.0f;
    float armor = 0.0f;
    bool helmet = false;
    bool alive = true;
    game::Team team = game::Team::none;
    bool bot = false;           // server-driven; no socket and no timeout
    bool bot_objective = false; // walk to the bomb and plant or defuse
    bool bot_combat = false;    // buy gear, acquire visible enemies, burst-fire
    bool bot_bought_this_round = false;
    uint32_t bot_target_id = 0;
    double bot_target_seen_since = 0.0;
    double bot_blind_until = 0.0;
    double bot_burst_pause_until = 0.0;
    int bot_burst_left = 0;
    uint32_t bot_shot_sequence = 0;
    float bot_yaw_degrees = 0.0f;
    float bot_pitch_degrees = 0.0f;
    uint32_t spectate_target = 0; // living player being watched while dead or spectating
    // Inventory: one weapon per slot (kNoWeapon when empty), indexed by WeaponSlot.
    std::array<WeaponId, static_cast<std::size_t>(WeaponSlot::count)> loadout{kNoWeapon, kNoWeapon,
                                                                              kNoWeapon, kNoWeapon};
    std::array<WeaponState, static_cast<std::size_t>(WeaponSlot::count)> weapon_states{};
    WeaponSlot active_slot = WeaponSlot::secondary;
    bool died_last_round = false;

    [[nodiscard]] WeaponId weapon_in(WeaponSlot slot) const {
        return loadout[static_cast<std::size_t>(slot)];
    }
    [[nodiscard]] WeaponId active_weapon_id() const {
        return weapon_in(active_slot);
    }
    FixedRingBuffer<net::InputCommand, kCommandQueueCapacity> commands;
    FixedRingBuffer<PendingAction, kMaxPendingActions> actions;
    // Fresh commands simulated for this session. Always <= ticks_simulated, so catch-up after a
    // burst cannot outrun the server clock (a client sending inputs early still averages one/tick).
    uint32_t ticks_simulated = 0;
    uint32_t inputs_applied = 0;
    uint32_t last_processed_client_tick = 0; // client tick of the last simulated command
    // Server-owned scope state (only weapons with a zoom FOV).
    bool scoped = false;
    bool scope_needs_release = false; // after a scoped shot the zoom input must be released
    uint32_t scope_start_client_tick = 0;
    // Scope state after each simulated input tick: a shot is judged by the state on its own tick,
    // not by later inputs that were simulated before the shot was resolved.
    struct ScopeSample {
        uint32_t client_tick = 0;
        bool scoped = false;
        uint32_t start_tick = 0;
    };
    FixedRingBuffer<ScopeSample, kMaxCommandTicks> scope_history;
    uint32_t last_scoped_shot_tick = 0; // a scope interval gives one scoped shot (bolt cycles)
    bool has_scoped_shot = false;
    // Shot bookkeeping: replay protection and the server's own shot counter (spread seed input).
    uint32_t last_shot_sequence = 0;
    uint64_t shots_accepted = 0;
    bool has_last_shot_sequence = false;
    Vec3 last_shot_direction{}; // authoritative direction of the last accepted shot (diagnostics)
    bool last_shot_scoped = false;
    float last_shot_spread_degrees = 0.0f;
    // Grenades carried (index = GrenadeType) and throw bookkeeping.
    std::array<uint8_t, net::kGrenadeTypes> grenades{};
    uint32_t last_throw_sequence = 0;
    double next_throw_time = 0.0;
    double next_attack_time = 0.0; // gun fire is blocked briefly after a throw
    uint64_t throws_accepted = 0;
    uint64_t throws_rejected = 0;
    bool has_last_throw_sequence = false;
    uint32_t last_action_sequence = 0;
    bool has_last_action_sequence = false;
    std::array<net::SerialReplayWindow, static_cast<std::size_t>(net::ActionReplayClass::count)>
        replay_windows{};
    uint8_t flash_serial = 0; // bumped each time this player is flashed
    uint8_t flash_amount = 0;
    double next_chat_time = 0.0; // chat rate limit
    uint8_t damage_serial = 0;   // bumped when damaged; with damage_yaw it drives the HUD arrows
    uint8_t damage_yaw = 0;
    // Maps processed command sequence -> server tick, for shot rewind.
    FixedRingBuffer<std::pair<uint32_t, uint32_t>, kMaxCommandTicks> command_ticks;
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
    bool has_pending_time_ping = false;
};

// A grenade simulated by the server. Detonated HE and flash grenades stay listed briefly so every
// client sees the explosion; smoke stays for its whole duration.
struct ServerGrenade {
    uint16_t id = 0;
    uint32_t thrower_id = 0;
    Grenade grenade;
    double detonated_at = -1.0;
    double next_noise_time = -1.0; // decoy: server time of the next fake shot
};

struct ServerMessage {
    net::Endpoint endpoint;
    std::vector<uint8_t> data;
};

struct SnapshotPacketView {
    const net::Endpoint* endpoint = nullptr;
    std::span<const uint8_t> data;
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

    // Test hook (cheats only, from the listening client's console): acts on the first human.
    // tp x y z | hurt n [from_yaw_deg] | killbots | info. Returns a one-line report.
    [[nodiscard]] std::string debug_command(const std::string& line);

    // Full snapshot for tests and trusted diagnostics.
    [[nodiscard]] net::WorldSnapshot build_snapshot() const;
    // Team-level snapshot; the network path uses recipient-specific packet views instead.
    [[nodiscard]] net::WorldSnapshot build_snapshot_for(game::Team viewer) const;
    [[nodiscard]] std::vector<std::pair<net::Endpoint, std::vector<uint8_t>>>
    build_snapshot_packets() const;
    // Reuses server-owned buffers; returned views remain valid until the next call or a session
    // change. The server is single-threaded except ListenServer, which holds its game mutex.
    [[nodiscard]] std::span<const SnapshotPacketView> build_snapshot_packet_views() const;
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
    [[nodiscard]] const std::vector<ServerGrenade>& grenades() const {
        return grenades_;
    }
    [[nodiscard]] std::size_t challenge_tracking_count() const {
        std::size_t count = 0;
        for (const ChallengeBucket& bucket : challenge_buckets_) {
            if (bucket.occupied) {
                ++count;
            }
        }
        return count;
    }

    // A player with no socket. `objective` walks them to plant or defuse; `combat` enables
    // buying, target acquisition and burst fire. Returns 0 when full or `team` is invalid.
    uint32_t add_bot(game::Team team, std::string name, bool objective, bool combat = false);

    // Bot sight: false when a wall or a bloomed smoke cloud lies on the segment. Objective bots
    // look at a goal only while this is true. They still walk and plant through smoke.
    [[nodiscard]] bool bot_can_see(const Vec3& from, const Vec3& to) const;
    [[nodiscard]] bool wall_blocked(const Vec3& from, const Vec3& to) const;

  private:
    [[nodiscard]] ClientSession* find_session(const net::Endpoint& endpoint);
    [[nodiscard]] ClientSession* find_or_create_session(const net::Endpoint& endpoint, double now);
    // Stateless handshake cookie for `endpoint`, valid for its 10-second window and the next.
    [[nodiscard]] uint64_t challenge_cookie(const net::Endpoint& endpoint, int64_t window) const;
    [[nodiscard]] bool valid_cookie(const net::Endpoint& endpoint, uint64_t cookie,
                                    double now) const;
    [[nodiscard]] bool challenge_allowed(const net::Endpoint& endpoint, double now);
    [[nodiscard]] bool accept_action_sequence(ClientSession& session,
                                              net::ActionReplayClass replay_class,
                                              uint64_t session_generation, uint32_t sequence);
    void handle_input_command(ClientSession& session, const net::InputCommand& command, double now);
    void handle_shot(ClientSession& shooter, const net::ShotRequest& shot);
    void handle_throw(ClientSession& thrower, const net::ThrowRequest& request);
    void tick_grenades();
    void detonate(const ServerGrenade& live);
    // Death bookkeeping shared by bullets and grenades.
    void kill_session(ClientSession& victim, uint32_t killer_id, int kill_reward);
    // Queues a weapon action; returns false (and counts a rejection) when the queue is full.
    bool queue_action(ClientSession& session, PendingAction action);
    void process_actions(ClientSession& session);
    void apply_zoom_input(ClientSession& session, const net::InputCommand& command);
    static void reset_scope(ClientSession& session);
    // Server tick at which the command for `client_tick` was simulated (server_tick_ if unknown).
    [[nodiscard]] uint32_t server_tick_for(const ClientSession& session,
                                           uint32_t client_tick) const;
    void handle_buy(ClientSession& session, const net::BuyRequest& request);
    void handle_team(ClientSession& session, const net::TeamRequest& request);
    // Drops the bomb, and when `leave_round` is set also the guns, then retires a living player
    // so an empty team can lose. The caller erases the session.
    void release_session(ClientSession& session, bool leave_round);
    void erase_session(uint32_t player_id);
    void drive_bot(ClientSession& session);
    void log_match_events();
    void refresh_spectate(ClientSession& session);
    void cycle_spectate(ClientSession& session);
    [[nodiscard]] bool spectate_candidate(const ClientSession& self,
                                          const ClientSession& other) const;
    void handle_plant(ClientSession& session, const net::PlantRequest& request);
    // One simulated step. `fresh` is false when this step only repeats the last wish across a
    // gap: the plant pauses, and it does not keep going with no new command.
    void advance_plant(ClientSession& session, bool fresh, bool use_held,
                       const MovementInput& input);
    void advance_defuse(ClientSession& session, bool fresh, bool use_held,
                        const MovementInput& input);
    void handle_defuse(ClientSession& session, const net::DefuseRequest& request);
    void handle_reload(ClientSession& session, const net::ReloadRequest& request);
    void handle_select_weapon(ClientSession& session, const net::SelectWeaponRequest& request);
    void give_weapon(ClientSession& session, WeaponId id, bool make_active);
    // Throws the weapon in `slot` (never melee) into the world; switches away if it was held.
    void drop_weapon(ClientSession& session, WeaponSlot slot);
    void tick_dropped_weapons();
    void tick_bomb();
    void give_default_loadout(ClientSession& session);

    [[nodiscard]] Weapon& active_weapon(ClientSession& session);
    [[nodiscard]] const Weapon& active_weapon(const ClientSession& session) const;
    [[nodiscard]] WeaponState& active_weapon_state(ClientSession& session);
    [[nodiscard]] const WeaponState& active_weapon_state(const ClientSession& session) const;

    [[nodiscard]] game::Team choose_team() const;
    void respawn_session(ClientSession& session);
    void respawn_all();
    void sync_session_from_match(ClientSession& session);
    void prepare_snapshot_player_slot(std::size_t index, const std::string& name);
    void build_snapshot_into(net::WorldSnapshot& snapshot) const;
    void build_snapshot_for_into(game::Team viewer, net::WorldSnapshot& snapshot) const;
    void build_snapshot_for_viewer_into(const ClientSession& viewer,
                                        net::WorldSnapshot& snapshot) const;
    [[nodiscard]] bool enemy_visible_to(const ClientSession& viewer,
                                        const ClientSession& enemy) const;
    [[nodiscard]] bool enemy_audible_to(const ClientSession& viewer,
                                        const ClientSession& enemy) const;

    GameServerConfig config_;
    Movement movement_;
    CollisionWorld world_;
    WallBvh combat_wall_bvh_;
    uint32_t map_hash_ = 0; // collision_fingerprint(world_) at startup
    net::LagCompensationHistory history_;
    std::vector<Weapon> weapons_; // one per catalog entry
    game::Match match_;

    std::vector<ClientSession> sessions_;
    CombatWorld combat_world_scratch_;
    mutable std::vector<net::WorldSnapshot> snapshot_scratch_;
    mutable std::vector<std::vector<uint8_t>> snapshot_buffers_;
    mutable std::vector<SnapshotPacketView> snapshot_packet_views_;
    DroppedWeapons dropped_;
    uint32_t next_player_id_ = 1;
    std::array<uint64_t, 2> cookie_secret_{};
    uint64_t shot_secret_ = 0;
    std::array<ChallengeBucket, kChallengeTrackingCapacity> challenge_buckets_{};
    std::vector<ServerGrenade> grenades_;
    struct ChatLine {
        uint16_t id = 0;
        uint32_t sender = 0;
        game::Team team = game::Team::none;
        bool team_only = false;
        std::string text;
        double expires = 0.0;
    };
    std::vector<ChatLine> chat_; // newest last; at most kMaxChatPerSnapshot
    uint16_t next_chat_id_ = 1;
    void handle_chat(ClientSession& session, const net::ChatRequest& request);
    std::vector<SmokeHole> smoke_holes_; // gaps from bullets and HE blasts, capped
    void add_smoke_hole(const Vec3& position, float radius, double seconds);
    bool decoy_noise_active_ = false; // a decoy fired on the previous grenade pass
    Vec3 decoy_noise_{};
    uint16_t next_grenade_id_ = 1;
    std::size_t next_terrorist_spawn_ = 0;
    std::size_t next_counter_terrorist_spawn_ = 0;
    uint32_t last_round_number_ = 0;
    game::RoundPhase logged_phase_ = game::RoundPhase::warmup;
    bool logged_bomb_planted_ = false;

    uint32_t server_tick_ = 0;
    double server_time_ = 0.0;
    uint64_t server_ticks_elapsed_ = 0;
    uint64_t next_session_generation_ = 1;
};

} // namespace ose::server
