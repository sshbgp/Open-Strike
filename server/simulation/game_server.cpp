#include "server/simulation/game_server.h"

#include "engine/audio/spatial.h"
#include "engine/core/log.h"
#include "engine/movement/movement_validation.h"
#include "engine/weapons/combat.h"
#include "engine/weapons/scope.h"
#include "engine/weapons/weapon_catalog.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <random>
#include <sstream>
#include <utility>

static_assert(ose::net::kGrenadeTypes == static_cast<std::uint8_t>(ose::GrenadeType::count));
static_assert(ose::grenade_buy_code(ose::GrenadeType::he) == ose::net::kBuyGrenadeFirst);
static_assert(ose::grenade_buy_code(ose::GrenadeType::molotov) == ose::net::kBuyMolotov);
static_assert(ose::grenade_buy_code(ose::GrenadeType::incendiary) == ose::net::kBuyIncendiary);
static_assert(ose::grenade_buy_code(ose::GrenadeType::decoy) == ose::net::kBuyDecoy);

namespace ose::server {
namespace {

// The bullet always starts at the server's eye position. The client's reported origin is only a
// tamper check: honest clients predict the same position (errors are a few units at most).
constexpr float kMaxShotOriginError = 64.0f;
constexpr uint32_t kMaxShotLeadTicks = 16; // shot tick ahead of the newest input received
constexpr uint32_t kMaxShotAgeTicks = 256; // shot tick behind the newest simulated input
constexpr uint32_t kPendingTimeoutTicks = 256;
// Direction must be a unit-ish vector no steeper than the 89 degree pitch clamp.
constexpr float kMaxShotDirectionZ = 0.99985f; // sin(89.0 deg) rounded up
constexpr double kMaxRewindSeconds = 0.2;
constexpr float kMaxDefuseDistance = 64.0f;
constexpr float kAudiblePositionGrid = 128.0f;
constexpr float kAudibleVelocityGrid = 64.0f;

[[nodiscard]] float quantize_to_grid(float value, float grid) {
    return std::round(value / grid) * grid;
}

void hide_enemy_snapshot_state(net::PlayerSnapshot& player, bool audible) {
    player.position_known = false;
    player.audible = audible;
    if (audible) {
        player.position = {quantize_to_grid(player.position.x, kAudiblePositionGrid),
                           quantize_to_grid(player.position.y, kAudiblePositionGrid),
                           quantize_to_grid(player.position.z, kAudiblePositionGrid)};
        player.velocity = {quantize_to_grid(player.velocity.x, kAudibleVelocityGrid),
                           quantize_to_grid(player.velocity.y, kAudibleVelocityGrid),
                           quantize_to_grid(player.velocity.z, kAudibleVelocityGrid)};
        player.ducking = player.ducking >= 0.5f ? 1.0f : 0.0f;
    } else {
        player.position = {};
        player.velocity = {};
        player.ducking = 0.0f;
        player.stamina = 0.0f;
        player.grounded = false;
        player.active_weapon = 0xFF;
        player.ammo = 0;
    }
    player.health = 0.0f;
    player.armor = 0.0f;
    player.money = net::kMoneyHidden;
    player.primary_weapon = 0xFF;
    player.secondary_weapon = 0xFF;
    player.equipment_weapon = 0xFF;
    player.reserve = 0;
    player.reloading = false;
    player.jump_held = false;
    player.last_processed_command = 0;
    player.yaw_degrees = 0.0f;
    player.pitch_degrees = 0;
    player.grenades = {};
    player.flash_serial = 0;
    player.flash_amount = 0;
    player.damage_serial = 0;
    player.damage_yaw = 0;
    player.has_bomb = false;
    player.has_defuse_kit = false;
    player.helmet = false;
    player.spectate_target = 0;
}

[[nodiscard]] ClientSession* find_session_by_id(std::vector<ClientSession>& sessions,
                                                uint32_t player_id) {
    for (ClientSession& session : sessions) {
        if (session.player_id == player_id) {
            return &session;
        }
    }
    return nullptr;
}

[[nodiscard]] Vec3 bombsite_center(const GameServerConfig& config) {
    const Aabb& box = config.bombsites.empty() ? config.bombsite : config.bombsites.front().box;
    return {(box.min.x + box.max.x) * 0.5f, (box.min.y + box.max.y) * 0.5f,
            (box.min.z + box.max.z) * 0.5f};
}

[[nodiscard]] Vec3 steer_bot_direction(const ClientSession& session, const Vec3& desired_dir,
                                       const Movement& movement, const CollisionWorld& world) {
    const Vec3 forward = normalized({desired_dir.x, desired_dir.y, 0.0f});
    if (length_squared(forward) <= 1.0e-6f) {
        return {};
    }
    const Vec3 half = movement.hull_half_extents(session.state);
    const float step = movement.rules().step_height;
    const Vec3 probe_half{half.x, half.y, std::max(4.0f, half.z - step * 0.5f)};
    const Vec3 probe_base{session.state.position.x, session.state.position.y,
                          session.state.position.z + step + 0.5f};

    const float side = (session.player_id & 1u) != 0 ? 1.0f : -1.0f;
    // Commit to one tangent side before trying the opposite side so bots do not ping-pong on
    // centered walls when goal angle tilts slightly off-axis.
    const std::array<float, 9> angles_deg{0.0f,          30.0f * side,  60.0f * side,
                                          90.0f * side,  120.0f * side, -30.0f * side,
                                          -60.0f * side, -90.0f * side, -120.0f * side};
    for (float deg : angles_deg) {
        const float rad = deg * (kPi / 180.0f);
        const float c = std::cos(rad);
        const float s = std::sin(rad);
        const Vec3 dir{forward.x * c - forward.y * s, forward.x * s + forward.y * c, 0.0f};
        if (!world.hull_overlaps_solid(probe_base + dir * 24.0f, probe_half) &&
            !world.hull_overlaps_solid(probe_base + dir * 48.0f, probe_half)) {
            return dir;
        }
    }
    return forward;
}

[[nodiscard]] bool is_inside(const Aabb& box, const Vec3& position) {
    return position.x >= box.min.x && position.x <= box.max.x && position.y >= box.min.y &&
           position.y <= box.max.y && position.z >= box.min.z && position.z <= box.max.z;
}

[[nodiscard]] SpawnPoint spawn_for(const GameServerConfig& config, game::Team team,
                                   std::size_t index) {
    const std::vector<SpawnPoint>& spawns =
        team == game::Team::terrorists ? config.terrorist_spawns : config.counter_terrorist_spawns;
    if (!spawns.empty()) {
        return spawns[index % spawns.size()];
    }
    SpawnPoint fallback;
    fallback.position =
        team == game::Team::terrorists ? config.terrorist_spawn : config.counter_terrorist_spawn;
    return fallback;
}

[[nodiscard]] SpawnPoint free_spawn_for(const GameServerConfig& config, game::Team team,
                                        std::size_t index,
                                        const std::vector<ClientSession>& sessions,
                                        uint32_t self_id, const Movement& movement,
                                        const CollisionWorld& world) {
    const std::vector<SpawnPoint>& team_spawns =
        team == game::Team::terrorists ? config.terrorist_spawns : config.counter_terrorist_spawns;
    const SpawnPoint fallback = spawn_for(config, team, index);
    const std::size_t count = team_spawns.empty() ? 1u : team_spawns.size();
    const auto spawn_at = [&](std::size_t slot) -> SpawnPoint {
        return team_spawns.empty() ? fallback : team_spawns[slot % count];
    };
    const Vec3 half = movement.hull_half_extents(MovementState{});
    const auto exact_occupied = [&](const Vec3& pos) -> bool {
        for (const ClientSession& other : sessions) {
            if (!other.alive || other.player_id == self_id) {
                continue;
            }
            if (length_squared(other.state.position - pos) <= 1.0f) {
                return true;
            }
        }
        return false;
    };
    const auto hull_occupied = [&](const Vec3& pos) -> bool {
        for (const ClientSession& other : sessions) {
            if (!other.alive || other.player_id == self_id) {
                continue;
            }
            if (std::abs(other.state.position.x - pos.x) < half.x * 2.0f + 2.0f &&
                std::abs(other.state.position.y - pos.y) < half.y * 2.0f + 2.0f &&
                std::abs(other.state.position.z - pos.z) < half.z * 2.0f + 2.0f) {
                return true;
            }
        }
        return false;
    };
    if (!exact_occupied(fallback.position)) {
        return fallback;
    }
    for (std::size_t k = 0; k < count; ++k) {
        const SpawnPoint candidate = spawn_at(index + k);
        if (!hull_occupied(candidate.position)) {
            return candidate;
        }
    }
    // Map has fewer spawn points than teammates (e.g., 5v5 on a 3-spawn map): search lateral
    // offsets around each team spawn so two players never materialize inside each other's hulls.
    const std::array<Vec3, 12> offsets{
        Vec3{44.0f, 0.0f, 0.0f},   Vec3{-44.0f, 0.0f, 0.0f},   Vec3{0.0f, 44.0f, 0.0f},
        Vec3{0.0f, -44.0f, 0.0f},  Vec3{44.0f, 44.0f, 0.0f},   Vec3{-44.0f, 44.0f, 0.0f},
        Vec3{44.0f, -44.0f, 0.0f}, Vec3{-44.0f, -44.0f, 0.0f}, Vec3{88.0f, 0.0f, 0.0f},
        Vec3{-88.0f, 0.0f, 0.0f},  Vec3{0.0f, 88.0f, 0.0f},    Vec3{0.0f, -88.0f, 0.0f},
    };
    const Vec3 solid_check_half{half.x, half.y, half.z - 1.0f};
    for (std::size_t k = 0; k < count; ++k) {
        const SpawnPoint base = spawn_at(index + k);
        for (const Vec3& offset : offsets) {
            SpawnPoint candidate = base;
            candidate.position += offset;
            if (!hull_occupied(candidate.position) &&
                !world.hull_overlaps_solid(candidate.position + Vec3{0.0f, 0.0f, 1.0f},
                                           solid_check_half)) {
                return candidate;
            }
        }
    }
    return fallback;
}

[[nodiscard]] bool is_on_bombsite(const GameServerConfig& config, const Vec3& position) {
    if (config.bombsites.empty()) {
        return is_inside(config.bombsite, position);
    }
    for (const Bombsite& site : config.bombsites) {
        if (is_inside(site.box, position)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool is_in_buy_zone(const GameServerConfig& config, const Vec3& position,
                                  game::Team team) {
    if (config.buyzones.empty()) {
        return true;
    }
    for (const BuyZone& zone : config.buyzones) {
        if ((zone.team == game::Team::none || zone.team == team) && is_inside(zone.box, position)) {
            return true;
        }
    }
    return false;
}

} // namespace

GameServer::GameServer(GameServerConfig config, MovementRules rules, CollisionWorld world)
    : config_(config), movement_(rules), world_(std::move(world)), history_(config.history_ticks),
      match_(config.match_config) {
    sessions_.reserve(config_.max_clients);
    history_.reserve_players(config_.max_clients);
    world_.reserve_boxes(world_.boxes().size() + config_.max_clients);
    world_.build_bvh();
    combat_wall_bvh_.build(config_.combat_walls);
    combat_world_scratch_.targets.reserve(config_.max_clients);
    grenades_.reserve(net::kMaxGrenadesPerSnapshot);
    snapshot_packet_views_.reserve(config_.max_clients);
    snapshot_scratch_.resize(config_.max_clients);
    snapshot_buffers_.resize(config_.max_clients);
    for (std::size_t i = 0; i < snapshot_scratch_.size(); ++i) {
        snapshot_scratch_[i].players.reserve(config_.max_clients);
        snapshot_scratch_[i].dropped.reserve(DroppedWeapons::kMaxDropped);
        snapshot_scratch_[i].grenades.reserve(net::kMaxGrenadesPerSnapshot);
        snapshot_scratch_[i].smoke_holes.reserve(net::kMaxSmokeHolesPerSnapshot);
        snapshot_scratch_[i].chat.reserve(net::kMaxChatPerSnapshot);
        snapshot_buffers_[i].reserve(16 * 1024);
    }
    map_hash_ = collision_fingerprint(world_);
    for (const WeaponDef& def : weapon_catalog()) {
        weapons_.emplace_back(def);
    }
    std::random_device entropy;
    for (uint64_t& word : cookie_secret_) {
        word = (static_cast<uint64_t>(entropy()) << 32) ^ entropy();
    }
    shot_secret_ = config_.shot_seed_secret != 0
                       ? config_.shot_seed_secret
                       : (static_cast<uint64_t>(entropy()) << 32) ^ entropy();
    next_session_generation_ = ((static_cast<uint64_t>(entropy()) << 32) ^ entropy()) | 1u;
}

uint64_t GameServer::challenge_cookie(const net::Endpoint& endpoint, int64_t window) const {
    // Keyed mix of address, port and time window with a per-process random secret.
    // shortcut: splitmix-style keyed hash, not a MAC; switch to SipHash if cookies are ever
    // attacked offline (they only gate slot allocation and expire within 20 s).
    const auto mix = [](uint64_t x) {
        x ^= x >> 30;
        x *= 0xbf58476d1ce4e5b9ULL;
        x ^= x >> 27;
        x *= 0x94d049bb133111ebULL;
        return x ^ (x >> 31);
    };
    uint64_t h = mix(cookie_secret_[0] ^ static_cast<uint64_t>(window));
    for (const char c : endpoint.address) {
        h = mix(h ^ static_cast<unsigned char>(c));
    }
    h = mix(h ^ endpoint.port ^ cookie_secret_[1]);
    return h == 0 ? 1 : h;
}

bool GameServer::valid_cookie(const net::Endpoint& endpoint, uint64_t cookie, double now) const {
    const auto window = static_cast<int64_t>(std::floor(now / 10.0));
    return cookie != 0 && (cookie == challenge_cookie(endpoint, window) ||
                           cookie == challenge_cookie(endpoint, window - 1));
}

bool GameServer::accept_action_sequence(ClientSession& session, net::ActionReplayClass replay_class,
                                        uint64_t session_generation, uint32_t sequence) {
    if (session_generation != session.session_generation) {
        ++session.actions_rejected;
        return false;
    }
    const auto index = static_cast<std::size_t>(replay_class);
    if (!session.replay_windows[index].accept(sequence)) {
        ++session.actions_rejected;
        return false;
    }
    return true;
}

bool GameServer::challenge_allowed(const net::Endpoint& endpoint, double now) {
    const double window = std::max(config_.challenge_window_seconds, 0.001);
    const uint32_t limit = config_.challenge_responses_per_window;

    for (ChallengeBucket& bucket : challenge_buckets_) {
        if (bucket.occupied && now - bucket.window_start >= window) {
            bucket.occupied = false;
            bucket.count = 0;
            bucket.window_start = 0.0;
        }
    }

    if (limit == 0) {
        return false;
    }

    for (ChallengeBucket& bucket : challenge_buckets_) {
        if (bucket.occupied && bucket.endpoint == endpoint) {
            if (bucket.count >= limit) {
                return false;
            }
            ++bucket.count;
            return true;
        }
    }

    for (ChallengeBucket& bucket : challenge_buckets_) {
        if (!bucket.occupied) {
            bucket.endpoint = endpoint;
            bucket.window_start = now;
            bucket.count = 1;
            bucket.occupied = true;
            return true;
        }
    }

    return false;
}

ClientSession* GameServer::find_session(const net::Endpoint& endpoint) {
    for (ClientSession& session : sessions_) {
        if (session.endpoint == endpoint) {
            return &session;
        }
    }
    return nullptr;
}

game::Team GameServer::choose_team() const {
    int terrorists = 0;
    int counter_terrorists = 0;
    for (const game::MatchPlayer& player : match_.players()) {
        if (player.team == game::Team::terrorists) {
            ++terrorists;
        } else if (player.team == game::Team::counter_terrorists) {
            ++counter_terrorists;
        }
    }
    return terrorists <= counter_terrorists ? game::Team::terrorists
                                            : game::Team::counter_terrorists;
}

ClientSession* GameServer::find_or_create_session(const net::Endpoint& endpoint, double now) {
    if (ClientSession* existing = find_session(endpoint)) {
        existing->last_seen = now;
        return existing;
    }

    if (sessions_.size() >= config_.max_clients) {
        log::warn("Rejected client {}: server full", endpoint.to_string());
        return nullptr;
    }

    ClientSession created;
    created.player_id = next_player_id_++;
    created.name = "Player " + std::to_string(created.player_id);
    created.session_generation = next_session_generation_++;
    created.endpoint = endpoint;
    created.last_seen = now;
    created.team = choose_team();
    const std::size_t spawn_index = created.team == game::Team::terrorists
                                        ? next_terrorist_spawn_++
                                        : next_counter_terrorist_spawn_++;
    const SpawnPoint spawn = free_spawn_for(config_, created.team, spawn_index, sessions_,
                                            created.player_id, movement_, world_);
    created.state.grounded = true;
    created.state.position = spawn.position;
    created.last_yaw_degrees = spawn.yaw_degrees;
    created.health = 100.0f;
    created.armor = 0.0f;
    created.alive = true;

    match_.add_player(created.player_id, created.team, created.name);
    if (match_.phase() == game::RoundPhase::warmup) {
        match_.start();
        last_round_number_ = match_.round_number();
    }

    give_default_loadout(created);
    history_.register_player(created.player_id);
    sessions_.push_back(std::move(created));
    prepare_snapshot_player_slot(sessions_.size() - 1, sessions_.back().name);
    log::info("Client connected: {} as player {} ({})", endpoint.to_string(),
              sessions_.back().player_id,
              sessions_.back().team == game::Team::terrorists ? "T" : "CT");
    return &sessions_.back();
}

std::vector<ServerMessage> GameServer::handle_packet(const net::Endpoint& from,
                                                     std::span<const uint8_t> data, double now) {
    if (data.size() > config_.max_packet_bytes) {
        return {};
    }
    const auto type = net::peek_packet_type(data);
    if (!type.has_value()) {
        return {};
    }

    const auto packet_allowed = [&](ClientSession& session) {
        if (now - session.packet_window_start >= 1.0) {
            session.packet_window_start = now;
            session.packets_in_window = 0;
        }
        ++session.packets_in_window;
        if (session.packets_in_window > config_.max_packets_per_second) {
            ++session.packets_rejected;
            return false;
        }
        return true;
    };

    switch (*type) {
    case net::PacketType::client_hello: {
        net::ClientHello hello;
        if (!net::deserialize_client_hello(data, hello)) {
            return {};
        }
        // New clients must echo a cookie sent to their address before they get a slot.
        if (find_session(from) == nullptr && !valid_cookie(from, hello.cookie, now)) {
            if (!challenge_allowed(from, now)) {
                return {};
            }
            ServerMessage challenge;
            challenge.endpoint = from;
            challenge.data = net::serialize_server_challenge(
                {challenge_cookie(from, static_cast<int64_t>(std::floor(now / 10.0)))});
            return {std::move(challenge)};
        }
        ClientSession* session = find_or_create_session(from, now);
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
        if (!hello.name.empty()) {
            if (!net::valid_player_name(hello.name)) {
                ++session->actions_rejected;
                return {};
            }
            session->name = hello.name;
            if (game::MatchPlayer* player = match_.find_player(session->player_id)) {
                player->name = session->name;
            }
        } else {
            session->name = "Player";
            if (game::MatchPlayer* player = match_.find_player(session->player_id)) {
                player->name = session->name;
            }
        }
        net::ServerWelcome welcome;
        welcome.player_id = session->player_id;
        welcome.server_tick = server_tick_;
        welcome.server_time = server_time_;
        welcome.tick_rate = static_cast<uint16_t>(std::lround(1.0 / config_.tick_seconds));
        welcome.catalog_hash = weapon_catalog_hash();
        welcome.map_hash = map_hash_;
        welcome.session_generation = session->session_generation;
        ServerMessage response;
        response.endpoint = from;
        response.data = net::serialize_server_welcome(welcome);
        return {std::move(response)};
    }

    case net::PacketType::input_command: {
        net::InputCommand command;
        if (!net::deserialize_input_command(data, command)) {
            return {};
        }
        ClientSession* session = find_session(from); // only a completed handshake owns a slot
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
        session->last_seen = now;
        handle_input_command(*session, command, now);
        return {};
    }

    case net::PacketType::input_batch: {
        std::vector<net::InputCommand> commands;
        if (!net::deserialize_input_batch(data, commands)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
        session->last_seen = now;
        for (const net::InputCommand& command : commands) {
            handle_input_command(*session, command, now);
        }
        return {};
    }

    case net::PacketType::time_pong: {
        net::TimePong pong;
        if (!net::deserialize_time_pong(data, pong)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
        session->last_seen = now;
        if (session->has_pending_time_ping &&
            pong.sequence == session->pending_time_ping_sequence) {
            const double rtt = now - session->pending_time_ping_sent;
            if (rtt >= 0.0 && rtt <= 2.0) {
                session->rtt_seconds =
                    session->has_rtt ? session->rtt_seconds * 0.8 + rtt * 0.2 : rtt;
                session->has_rtt = true;
            }
            session->pending_time_ping_sequence = 0;
            session->has_pending_time_ping = false;
        }
        return {};
    }

    case net::PacketType::time_ping: {
        net::TimePing ping;
        if (!net::deserialize_time_ping(data, ping)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
        session->last_seen = now;
        net::TimePong pong;
        pong.sequence = ping.sequence;
        pong.client_time = ping.client_time;
        pong.server_time = server_time_;
        pong.server_tick = server_tick_;
        ServerMessage response;
        response.endpoint = from;
        response.data = net::serialize_time_pong(pong);
        return {std::move(response)};
    }

    case net::PacketType::shot_request: {
        net::ShotRequest shot;
        if (!net::deserialize_shot_request(data, shot)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
        session->last_seen = now;
        ++session->shots_received;
        if (shot.session_generation != session->session_generation) {
            ++session->shots_rejected;
            return {};
        }
        // Replays and impossible ticks are rejected on arrival; everything else is decided when
        // the shot's input tick is simulated (process_actions).
        const bool replay = session->has_last_shot_sequence &&
                            !net::serial_after(shot.sequence, session->last_shot_sequence);
        const uint32_t shot_from_latest =
            net::serial_delta(session->last_client_tick, shot.client_tick);
        const uint32_t shot_age =
            net::serial_delta(shot.client_tick, session->last_processed_client_tick);
        const bool too_new = session->last_client_tick != 0 &&
                             shot_from_latest < net::kSerialHalfRange &&
                             shot_from_latest > kMaxShotLeadTicks;
        const bool too_old = shot_age < net::kSerialHalfRange && shot_age > kMaxShotAgeTicks;
        if (replay || too_new || too_old) {
            ++session->shots_rejected;
            return {};
        }
        session->last_shot_sequence = shot.sequence;
        session->has_last_shot_sequence = true;
        PendingAction action;
        action.kind = PendingAction::Kind::shot;
        action.shot = shot;
        if (!queue_action(*session, action)) {
            ++session->shots_rejected;
        }
        return {};
    }

    case net::PacketType::throw_grenade: {
        net::ThrowRequest request;
        if (!net::deserialize_throw_request(data, request)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
        session->last_seen = now;
        if (request.session_generation != session->session_generation) {
            ++session->throws_rejected;
            return {};
        }
        // Same arrival rules as shots: no replays, no ticks far ahead or long gone.
        const bool replay = session->has_last_throw_sequence &&
                            !net::serial_after(request.sequence, session->last_throw_sequence);
        const uint32_t throw_from_latest =
            net::serial_delta(session->last_client_tick, request.client_tick);
        const uint32_t throw_age =
            net::serial_delta(request.client_tick, session->last_processed_client_tick);
        const bool too_new = session->last_client_tick != 0 &&
                             throw_from_latest < net::kSerialHalfRange &&
                             throw_from_latest > kMaxShotLeadTicks;
        const bool too_old = throw_age < net::kSerialHalfRange && throw_age > kMaxShotAgeTicks;
        if (replay || too_new || too_old) {
            ++session->throws_rejected;
            return {};
        }
        session->last_throw_sequence = request.sequence;
        session->has_last_throw_sequence = true;
        PendingAction action;
        action.kind = PendingAction::Kind::throw_grenade;
        action.throw_request = request;
        if (!queue_action(*session, action)) {
            ++session->throws_rejected;
        }
        return {};
    }

    case net::PacketType::chat_request: {
        net::ChatRequest request;
        if (!net::deserialize_chat_request(data, request)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
        session->last_seen = now;
        if (!accept_action_sequence(*session, net::ActionReplayClass::economy,
                                    request.session_generation, request.sequence)) {
            return {};
        }
        handle_chat(*session, request);
        return {};
    }

    case net::PacketType::buy_request: {
        net::BuyRequest request;
        if (!net::deserialize_buy_request(data, request)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
        session->last_seen = now;
        if (!accept_action_sequence(*session, net::ActionReplayClass::economy,
                                    request.session_generation, request.sequence)) {
            return {};
        }
        handle_buy(*session, request);
        return {};
    }

    case net::PacketType::plant_request: {
        net::PlantRequest request;
        if (!net::deserialize_plant_request(data, request)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
        session->last_seen = now;
        if (!accept_action_sequence(*session, net::ActionReplayClass::match,
                                    request.session_generation, request.sequence)) {
            return {};
        }
        handle_plant(*session, request);
        return {};
    }

    case net::PacketType::defuse_request: {
        net::DefuseRequest request;
        if (!net::deserialize_defuse_request(data, request)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
        session->last_seen = now;
        if (!accept_action_sequence(*session, net::ActionReplayClass::match,
                                    request.session_generation, request.sequence)) {
            return {};
        }
        handle_defuse(*session, request);
        return {};
    }

    case net::PacketType::drop_request: {
        net::DropRequest request;
        if (!net::deserialize_drop_request(data, request)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
        session->last_seen = now;
        if (!accept_action_sequence(*session, net::ActionReplayClass::weapon,
                                    request.session_generation, request.sequence)) {
            return {};
        }
        PendingAction action;
        action.kind = PendingAction::Kind::drop;
        action.sequence = request.sequence;
        if (!queue_action(*session, action)) {
            ++session->actions_rejected;
        }
        return {};
    }

    case net::PacketType::team_request: {
        net::TeamRequest request;
        if (!net::deserialize_team_request(data, request)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
        session->last_seen = now;
        if (!accept_action_sequence(*session, net::ActionReplayClass::match,
                                    request.session_generation, request.sequence)) {
            return {};
        }
        handle_team(*session, request);
        return {};
    }

    case net::PacketType::disconnect: {
        net::DisconnectRequest request;
        if (!net::deserialize_disconnect(data, request)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr || session->bot) {
            return {};
        }
        if (!packet_allowed(*session) ||
            !accept_action_sequence(*session, net::ActionReplayClass::lifecycle,
                                    request.session_generation, request.sequence)) {
            return {};
        }
        session->last_seen = now;
        const uint32_t player_id = session->player_id;
        log::info("player {} disconnected", player_id);
        release_session(*session, true);
        erase_session(player_id);
        return {};
    }

    case net::PacketType::reload_request: {
        net::ReloadRequest request;
        if (!net::deserialize_reload_request(data, request)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
        session->last_seen = now;
        if (!accept_action_sequence(*session, net::ActionReplayClass::weapon,
                                    request.session_generation, request.sequence)) {
            return {};
        }
        PendingAction action;
        action.kind = PendingAction::Kind::reload;
        action.sequence = request.sequence;
        if (!queue_action(*session, action)) {
            ++session->actions_rejected;
        }
        return {};
    }

    case net::PacketType::select_weapon: {
        net::SelectWeaponRequest request;
        if (!net::deserialize_select_weapon(data, request)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
        session->last_seen = now;
        if (!accept_action_sequence(*session, net::ActionReplayClass::weapon,
                                    request.session_generation, request.sequence)) {
            return {};
        }
        PendingAction action;
        action.kind = PendingAction::Kind::select;
        action.sequence = request.sequence;
        action.slot = request.slot;
        if (!queue_action(*session, action)) {
            ++session->actions_rejected;
        }
        return {};
    }

    default:
        return {};
    }
}

Weapon& GameServer::active_weapon(ClientSession& session) {
    const WeaponId id = session.active_weapon_id();
    return weapons_[is_valid_weapon(id) ? id : default_melee()];
}

const Weapon& GameServer::active_weapon(const ClientSession& session) const {
    const WeaponId id = session.active_weapon_id();
    return weapons_[is_valid_weapon(id) ? id : default_melee()];
}

WeaponState& GameServer::active_weapon_state(ClientSession& session) {
    return session.weapon_states[static_cast<std::size_t>(session.active_slot)];
}

const WeaponState& GameServer::active_weapon_state(const ClientSession& session) const {
    return session.weapon_states[static_cast<std::size_t>(session.active_slot)];
}

void GameServer::give_weapon(ClientSession& session, WeaponId id, bool make_active) {
    if (!is_valid_weapon(id)) {
        return;
    }
    const WeaponSlot slot = weapon_def(id).slot;
    const auto index = static_cast<std::size_t>(slot);
    session.loadout[index] = id;
    weapons_[id].reset(session.weapon_states[index]);
    if (make_active) {
        session.active_slot = slot;
        weapons_[id].deploy(session.weapon_states[index], server_time_);
    }
}

void GameServer::drop_weapon(ClientSession& session, WeaponSlot slot) {
    const auto index = static_cast<std::size_t>(slot);
    const WeaponId id = session.loadout[index];
    if (slot == WeaponSlot::melee || slot == WeaponSlot::equipment || !is_valid_weapon(id)) {
        return;
    }
    const WeaponState& s = session.weapon_states[index];
    const Vec3& p = session.state.position;
    const Vec3& v = session.state.velocity;
    dropped_.drop(id, s.ammo_in_mag, s.reserve_ammo, {p.x, p.y, p.z + 56.0f},
                  session.last_yaw_degrees, {v.x, v.y, v.z});
    session.loadout[index] = kNoWeapon;
    session.weapon_states[index].reloading = false;
    if (session.active_slot == slot) {
        for (const WeaponSlot next : {WeaponSlot::primary, WeaponSlot::secondary,
                                      WeaponSlot::equipment, WeaponSlot::melee}) {
            if (session.weapon_in(next) != kNoWeapon) {
                session.active_slot = next;
                active_weapon(session).deploy(active_weapon_state(session), server_time_);
                break;
            }
        }
    }
}

void GameServer::tick_dropped_weapons() {
    dropped_.step(static_cast<float>(config_.tick_seconds),
                  [this](float x, float y, float z) { return world_.floor_height(x, y, z); });
    for (ClientSession& session : sessions_) {
        if (!session.alive) {
            continue;
        }
        const Vec3& p = session.state.position;
        if (const auto taken = dropped_.take_near({p.x, p.y, p.z}, [&](WeaponId id) {
                return session.weapon_in(weapon_def(id).slot) == kNoWeapon;
            })) {
            const auto index = static_cast<std::size_t>(weapon_def(taken->weapon).slot);
            give_weapon(session, taken->weapon, false);
            session.weapon_states[index].ammo_in_mag = taken->ammo_in_mag;
            session.weapon_states[index].reserve_ammo = taken->reserve_ammo;
        }
    }
}

void GameServer::give_default_loadout(ClientSession& session) {
    session.loadout.fill(kNoWeapon);
    session.grenades = {};
    give_weapon(session, default_melee(static_cast<uint8_t>(session.team)), false);
    give_weapon(session, default_pistol(static_cast<uint8_t>(session.team)), true);
}

void GameServer::handle_select_weapon(ClientSession& session,
                                      const net::SelectWeaponRequest& request) {
    if (!session.alive) {
        ++session.actions_rejected;
        return;
    }
    const auto slot = static_cast<WeaponSlot>(request.slot);
    if (request.slot >= static_cast<uint8_t>(WeaponSlot::count) ||
        session.weapon_in(slot) == kNoWeapon) {
        ++session.actions_rejected;
        return;
    }
    if (session.active_slot != slot) {
        // Switching cancels an in-progress reload on the weapon being put away.
        active_weapon_state(session).reloading = false;
        session.active_slot = slot;
        active_weapon(session).deploy(active_weapon_state(session), server_time_);
        reset_scope(session);
    }
}

void GameServer::handle_reload(ClientSession& session, const net::ReloadRequest& request) {
    (void)request;
    if (!session.alive) {
        ++session.actions_rejected;
        return;
    }
    Weapon& weapon = active_weapon(session);
    if (!weapon.start_reload(active_weapon_state(session), server_time_)) {
        ++session.actions_rejected;
        return;
    }
    reset_scope(session);
}

bool GameServer::queue_action(ClientSession& session, PendingAction action) {
    if (session.actions.size() >= kMaxPendingActions) {
        return false;
    }
    action.received_tick = server_tick_;
    session.actions.push_back(action);
    return true;
}

void GameServer::reset_scope(ClientSession& session) {
    session.scoped = false;
}

void GameServer::apply_zoom_input(ClientSession& session, const net::InputCommand& command) {
    if (!command.zoom) {
        session.scoped = false;
        session.scope_needs_release = false;
        return;
    }
    const Weapon& weapon = active_weapon(session);
    if (!session.alive || weapon.def().zoom_fov <= 0.0f || session.scope_needs_release ||
        active_weapon_state(session).reloading) {
        session.scoped = false;
        return;
    }
    if (!session.scoped) {
        session.scoped = true;
        session.scope_start_client_tick = command.client_tick;
    }
}

uint32_t GameServer::server_tick_for(const ClientSession& session, uint32_t client_tick) const {
    for (std::size_t i = session.command_ticks.size(); i > 0; --i) {
        const auto& command_tick = session.command_ticks[i - 1];
        if (command_tick.first == client_tick ||
            net::serial_before(command_tick.first, client_tick)) {
            return command_tick.second;
        }
    }
    return server_tick_;
}

// Runs queued weapon actions in arrival order. A shot waits (and blocks the actions behind it)
// until the server has simulated the input command for its client tick, so it is resolved from
// the exact position the client fired from.
void GameServer::process_actions(ClientSession& session) {
    while (!session.actions.empty()) {
        const PendingAction action = session.actions.front();
        const bool is_throw = action.kind == PendingAction::Kind::throw_grenade;
        const uint32_t action_tick =
            is_throw ? action.throw_request.client_tick : action.shot.client_tick;
        if ((action.kind == PendingAction::Kind::shot || is_throw) &&
            net::serial_before(session.last_processed_client_tick, action_tick)) {
            if (net::serial_delta(action.received_tick, server_tick_) <= kPendingTimeoutTicks &&
                net::serial_delta(action.received_tick, server_tick_) < net::kSerialHalfRange) {
                return; // its input has not been simulated yet
            }
            session.actions.pop_front();
            ++(is_throw ? session.throws_rejected : session.shots_rejected); // input never came
            continue;
        }
        session.actions.pop_front();
        switch (action.kind) {
        case PendingAction::Kind::shot:
            handle_shot(session, action.shot);
            break;
        case PendingAction::Kind::throw_grenade:
            handle_throw(session, action.throw_request);
            break;
        case PendingAction::Kind::reload:
            session.plant_seconds = 0.0;
            session.defuse_seconds = 0.0;
            handle_reload(session, {});
            break;
        case PendingAction::Kind::select:
            session.plant_seconds = 0.0;
            session.defuse_seconds = 0.0;
            handle_select_weapon(session, {0, action.slot});
            break;
        case PendingAction::Kind::drop:
            // G drops the held gun. With the knife out it drops the bomb instead, so a carrier
            // can still throw their rifle.
            if (!session.alive) {
                ++session.actions_rejected;
            } else if (session.active_slot != WeaponSlot::melee &&
                       session.active_slot != WeaponSlot::equipment) {
                session.plant_seconds = 0.0;
                session.defuse_seconds = 0.0;
                drop_weapon(session, session.active_slot);
                reset_scope(session);
            } else if (!match_.drop_bomb(session.player_id, session.state.position)) {
                ++session.actions_rejected;
            }
            break;
        }
    }
}

void GameServer::handle_input_command(ClientSession& session, const net::InputCommand& command,
                                      double now) {
    (void)now;
    if (session.has_last_processed_command &&
        !net::serial_after(command.sequence, session.last_processed_command)) {
        ++session.commands_rejected;
        return;
    }
    // ±10 ms at 128 Hz is about two ticks. Four ticks covers that reorder and a short batch.
    // Anything older is a replay, not jitter. Also cap far-future jumps in `client_tick`.
    constexpr uint32_t kMaxReorderTicks = 4;
    constexpr uint32_t kMaxInputLeadTicks = 128;
    const uint32_t reorder_age = net::serial_delta(command.client_tick, session.last_client_tick);
    if (session.last_client_tick != 0 && reorder_age < net::kSerialHalfRange &&
        reorder_age > kMaxReorderTicks) {
        ++session.commands_rejected;
        return;
    }
    const uint32_t forward_lead = net::serial_delta(session.last_client_tick, command.client_tick);
    if (session.has_last_client_tick && forward_lead < net::kSerialHalfRange &&
        forward_lead > kMaxInputLeadTicks) {
        ++session.commands_rejected;
        return;
    }

    std::size_t place = 0;
    for (; place < session.commands.size(); ++place) {
        if (session.commands[place].sequence == command.sequence) {
            ++session.commands_rejected;
            return;
        }
        if (net::serial_before(command.sequence, session.commands[place].sequence)) {
            break;
        }
    }
    if (!session.has_last_client_tick ||
        net::serial_after(command.client_tick, session.last_client_tick)) {
        session.last_client_tick = command.client_tick;
    }
    session.has_last_client_tick = true;
    if (!session.commands.insert(place, command)) {
        ++session.commands_rejected;
        return;
    }
    ++session.commands_received;

    while (session.commands.size() > kMaxQueuedCommands) {
        session.commands.pop_front();
        ++session.commands_rejected;
    }
}

void GameServer::handle_chat(ClientSession& session, const net::ChatRequest& request) {
    constexpr double kChatCooldownSeconds = 0.5;
    constexpr double kChatShownSeconds = 6.0;
    if (server_time_ < session.next_chat_time) {
        ++session.actions_rejected;
        return;
    }
    session.next_chat_time = server_time_ + kChatCooldownSeconds;
    if (chat_.size() >= net::kMaxChatPerSnapshot) {
        chat_.erase(chat_.begin());
    }
    chat_.push_back({next_chat_id_++, session.player_id, session.team, request.team_only,
                     request.text, server_time_ + kChatShownSeconds});
    if (next_chat_id_ == 0) {
        next_chat_id_ = 1;
    }
}

void GameServer::handle_buy(ClientSession& session, const net::BuyRequest& request) {
    if (!is_in_buy_zone(config_, session.state.position, session.team)) {
        ++session.actions_rejected;
        return;
    }

    const auto team = static_cast<uint8_t>(session.team);
    int cost = -1;
    std::optional<GrenadeType> bought_grenade;
    for (uint8_t index = 0; index < net::kGrenadeTypes; ++index) {
        const auto type = static_cast<GrenadeType>(index);
        if (grenade_buy_code(type) == request.item) {
            bought_grenade = type;
            break;
        }
    }
    const std::size_t grenade_type = bought_grenade ? static_cast<std::size_t>(*bought_grenade) : 0;
    if (request.item == net::kBuyBodyArmor) {
        cost = session.armor >= 100.0f ? -1 : net::kBodyArmorPrice;
    } else if (request.item == net::kBuyKevlarHelmet) {
        if (session.helmet && session.armor >= 100.0f) {
            cost = -1;
        } else if (session.helmet) {
            cost = net::kBodyArmorPrice; // refill only; the helmet is already owned
        } else if (session.armor > 0.0f) {
            cost = net::kHelmetUpgradePrice;
        } else {
            cost = net::kKevlarHelmetPrice;
        }
    } else if (request.item == net::kBuyDefuseKit) {
        cost = session.team == game::Team::counter_terrorists && !session.has_defuse_kit
                   ? net::kDefuseKitPrice
                   : -1;
    } else if (bought_grenade) {
        cost = !grenade_for_team(*bought_grenade, team) ||
                       session.grenades[grenade_type] >= kGrenadeLimit[grenade_type]
                   ? -1
                   : kGrenadePrice[grenade_type];
    } else if (weapon_available_to(request.item, team) &&
               weapon_def(request.item).slot != WeaponSlot::melee &&
               session.weapon_in(weapon_def(request.item).slot) != request.item) {
        cost = weapon_def(request.item).price;
    }

    if (cost < 0 || !session.alive || !match_.try_buy(session.player_id, cost)) {
        ++session.actions_rejected;
        return;
    }

    if (request.item == net::kBuyBodyArmor) {
        session.armor = 100.0f;
    } else if (request.item == net::kBuyKevlarHelmet) {
        session.armor = 100.0f;
        session.helmet = true;
    } else if (request.item == net::kBuyDefuseKit) {
        session.has_defuse_kit = true;
    } else if (bought_grenade) {
        ++session.grenades[grenade_type];
    } else {
        const WeaponSlot slot = weapon_def(request.item).slot;
        if ((slot == WeaponSlot::primary || slot == WeaponSlot::secondary) &&
            session.weapon_in(slot) != kNoWeapon) {
            drop_weapon(session, slot);
        }
        give_weapon(session, request.item, true);
    }
    log::info("player {} bought item {} for ${}", session.player_id, request.item, cost);
}

bool GameServer::spectate_candidate(const ClientSession& self, const ClientSession& other) const {
    if (!other.alive || other.player_id == self.player_id) {
        return false;
    }
    if (self.team == game::Team::none || match_.phase() != game::RoundPhase::live) {
        return true;
    }
    bool teammate_alive = false;
    for (const ClientSession& candidate : sessions_) {
        if (candidate.alive && candidate.player_id != self.player_id &&
            candidate.team == self.team) {
            teammate_alive = true;
            break;
        }
    }
    return teammate_alive ? other.team == self.team : true;
}

void GameServer::refresh_spectate(ClientSession& session) {
    if (session.alive && session.team != game::Team::none) {
        session.spectate_target = 0;
        return;
    }
    if (const ClientSession* current = find_session_by_id(sessions_, session.spectate_target)) {
        if (spectate_candidate(session, *current)) {
            return;
        }
    }
    for (const ClientSession& other : sessions_) {
        if (spectate_candidate(session, other)) {
            session.spectate_target = other.player_id;
            return;
        }
    }
    session.spectate_target = 0;
}

void GameServer::cycle_spectate(ClientSession& session) {
    std::vector<uint32_t> candidates;
    for (const ClientSession& other : sessions_) {
        if (spectate_candidate(session, other)) {
            candidates.push_back(other.player_id);
        }
    }
    if (candidates.empty()) {
        session.spectate_target = 0;
        return;
    }
    std::size_t next = 0;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (candidates[i] == session.spectate_target) {
            next = (i + 1) % candidates.size();
            break;
        }
    }
    session.spectate_target = candidates[next];
}

[[nodiscard]] WeaponSlot gun_to_drop(const ClientSession& session);

void GameServer::handle_team(ClientSession& session, const net::TeamRequest& request) {
    if (request.team == net::kTeamSpectateNext) {
        if (session.alive && session.team != game::Team::none) {
            ++session.actions_rejected;
            return;
        }
        cycle_spectate(session);
        return;
    }
    if (request.team > net::kTeamCounterTerrorist) {
        ++session.actions_rejected;
        return;
    }
    const auto want = static_cast<game::Team>(request.team);
    if (want == session.team) {
        ++session.actions_rejected;
        return;
    }

    const bool in_live = match_.phase() == game::RoundPhase::live;
    if (session.alive && session.team != game::Team::none) {
        (void)match_.drop_bomb(session.player_id, session.state.position);
        if (want == game::Team::none || in_live) {
            drop_weapon(session, gun_to_drop(session));
            match_.retire_from_round(session.player_id);
            session.alive = false;
            session.health = 0.0f;
            session.helmet = false;
            session.has_defuse_kit = false;
            session.died_last_round = true;
        }
    }

    session.team = want;
    match_.add_player(session.player_id, want, session.name);
    if (game::MatchPlayer* player = match_.find_player(session.player_id)) {
        player->alive = false;
        player->has_bomb = false;
    }

    if (want == game::Team::none) {
        session.alive = false;
        session.health = 0.0f;
        refresh_spectate(session);
        log::info("player {} is spectating", session.player_id);
        return;
    }

    if (match_.phase() == game::RoundPhase::freeze_time ||
        match_.phase() == game::RoundPhase::warmup) {
        if (game::MatchPlayer* player = match_.find_player(session.player_id)) {
            player->alive = true;
        }
        respawn_session(session);
        session.spectate_target = 0;
        log::info("player {} joined {}", session.player_id,
                  want == game::Team::terrorists ? "T" : "CT");
        return;
    }

    session.alive = false;
    session.health = 0.0f;
    refresh_spectate(session);
    log::info("player {} will spawn on {} next round", session.player_id,
              want == game::Team::terrorists ? "T" : "CT");
}

uint32_t GameServer::add_bot(game::Team team, std::string name, bool objective, bool combat) {
    if (team != game::Team::terrorists && team != game::Team::counter_terrorists) {
        return 0;
    }
    if (sessions_.size() >= config_.max_clients) {
        log::warn("Rejected bot {}: server full", name);
        return 0;
    }

    ClientSession created;
    created.player_id = next_player_id_++;
    created.bot = true;
    created.bot_objective = objective;
    created.bot_combat = combat;
    created.name = name.empty() ? "Bot " + std::to_string(created.player_id) : std::move(name);
    if (!net::valid_player_name(created.name)) {
        created.name = "Bot";
    }
    created.endpoint = {"bot", static_cast<uint16_t>(created.player_id)};
    created.last_seen = server_time_;
    created.team = team;
    const std::size_t spawn_index =
        team == game::Team::terrorists ? next_terrorist_spawn_++ : next_counter_terrorist_spawn_++;
    const SpawnPoint spawn =
        free_spawn_for(config_, team, spawn_index, sessions_, created.player_id, movement_, world_);
    created.state.grounded = true;
    created.state.position = spawn.position;
    created.last_yaw_degrees = spawn.yaw_degrees;
    created.bot_yaw_degrees = spawn.yaw_degrees;
    created.bot_pitch_degrees = 0.0f;
    created.health = 100.0f;
    created.alive = true;

    match_.add_player(created.player_id, created.team, created.name);
    if (match_.phase() == game::RoundPhase::warmup) {
        match_.start();
        last_round_number_ = match_.round_number();
    }
    give_default_loadout(created);
    history_.register_player(created.player_id);
    sessions_.push_back(std::move(created));
    prepare_snapshot_player_slot(sessions_.size() - 1, sessions_.back().name);
    log::info("Bot joined: {} as player {} ({})", sessions_.back().name, sessions_.back().player_id,
              team == game::Team::terrorists ? "T" : "CT");
    return sessions_.back().player_id;
}

void GameServer::release_session(ClientSession& session, bool leave_round) {
    (void)match_.drop_bomb(session.player_id, session.state.position);
    if (leave_round && session.alive && session.team != game::Team::none) {
        drop_weapon(session, WeaponSlot::primary);
        drop_weapon(session, WeaponSlot::secondary);
        match_.retire_from_round(session.player_id);
    }
    history_.remove_player(session.player_id);
    match_.remove_player(session.player_id);
}

void GameServer::erase_session(uint32_t player_id) {
    sessions_.erase(std::remove_if(sessions_.begin(), sessions_.end(),
                                   [player_id](const ClientSession& session) {
                                       return session.player_id == player_id;
                                   }),
                    sessions_.end());
}

void GameServer::drive_bot(ClientSession& session) {
    if ((!session.bot_objective && !session.bot_combat) || !session.alive) {
        return;
    }
    if (session.bot_combat && match_.phase() == game::RoundPhase::freeze_time &&
        !session.bot_bought_this_round &&
        is_in_buy_zone(config_, session.state.position, session.team)) {
        session.bot_bought_this_round = true;
        const auto team_id = static_cast<uint8_t>(session.team);
        const auto try_buy_weapon = [&](const char* id) -> bool {
            const std::optional<WeaponId> w = find_weapon(id);
            if (!w || !weapon_available_to(*w, team_id)) {
                return false;
            }
            if (!match_.try_buy(session.player_id, weapon_def(*w).price)) {
                return false;
            }
            give_weapon(session, *w, true);
            return true;
        };
        if (session.weapon_in(WeaponSlot::primary) == kNoWeapon) {
            if (!try_buy_weapon(session.team == game::Team::terrorists ? "galil" : "rifle")) {
                if (!try_buy_weapon(session.team == game::Team::terrorists ? "mac10" : "mp7")) {
                    (void)try_buy_weapon("ump45");
                }
            }
        }
        if (!session.helmet) {
            const int helmet_cost =
                session.armor > 0.0f ? net::kHelmetUpgradePrice : net::kKevlarHelmetPrice;
            if (match_.try_buy(session.player_id, helmet_cost)) {
                session.armor = 100.0f;
                session.helmet = true;
            } else if (session.armor < 50.0f &&
                       match_.try_buy(session.player_id, net::kBodyArmorPrice)) {
                session.armor = 100.0f;
            }
        }
        if (session.team == game::Team::counter_terrorists && !session.has_defuse_kit &&
            match_.try_buy(session.player_id, net::kDefuseKitPrice)) {
            session.has_defuse_kit = true;
        }
    }
    if (match_.phase() != game::RoundPhase::live) {
        return;
    }

    const game::MatchPlayer* player = match_.find_player(session.player_id);
    const game::BombState& bomb = match_.bomb();
    const bool planting = session.bot_objective && player != nullptr && player->has_bomb;
    const bool defusing = session.bot_objective && session.team == game::Team::counter_terrorists &&
                          bomb.planted && !bomb.defused && !bomb.exploded;
    const bool fetching = session.bot_objective && session.team == game::Team::terrorists &&
                          !planting && bomb.dropped;

    const Vec3 goal = planting ? bombsite_center(config_) : bomb.position;
    const bool has_objective_goal = planting || defusing || fetching;
    const bool at_objective_goal =
        has_objective_goal && (planting ? is_on_bombsite(config_, session.state.position)
                                        : length(session.state.position - goal) <= 36.0f);
    const bool holding_objective_action = at_objective_goal && (planting || defusing);

    net::InputCommand command;
    command.sequence = session.last_processed_command + 1;
    command.client_tick = session.covered_client_tick + 1;
    command.yaw_degrees = session.bot_combat ? session.bot_yaw_degrees : session.last_yaw_degrees;
    command.pitch_degrees =
        static_cast<int8_t>(std::clamp(std::lround(session.bot_pitch_degrees), -89l, 89l));

    const Vec3 eye = session.state.position + Vec3{0.0f, 0.0f, movement_.eye_height(session.state)};

    bool engaging = false;
    Vec3 aim_point{};
    if (session.bot_combat && !holding_objective_action &&
        server_time_ >= session.bot_blind_until) {
        const ClientSession* best_enemy = nullptr;
        float best_dist_sq = 1.0e30f;
        Vec3 best_point{};
        for (const ClientSession& other : sessions_) {
            if (!other.alive || other.team == session.team || other.team == game::Team::none) {
                continue;
            }
            const float dist_sq = length_squared(other.state.position - session.state.position);
            if (dist_sq >= best_dist_sq) {
                continue;
            }
            const Vec3 chest = other.state.position + Vec3{0.0f, 0.0f, 44.0f};
            const Vec3 head = other.state.position + Vec3{0.0f, 0.0f, 60.0f};
            if (bot_can_see(eye, chest)) {
                best_enemy = &other;
                best_dist_sq = dist_sq;
                best_point = chest;
            } else if (bot_can_see(eye, head)) {
                best_enemy = &other;
                best_dist_sq = dist_sq;
                best_point = head;
            }
        }
        if (best_enemy != nullptr) {
            engaging = true;
            aim_point = best_point;
            if (session.bot_target_id != best_enemy->player_id) {
                session.bot_target_id = best_enemy->player_id;
                session.bot_target_seen_since = server_time_;
                session.bot_burst_left = 0;
            }
        } else {
            session.bot_target_id = 0;
            session.bot_burst_left = 0;
        }
    } else if (session.bot_combat) {
        session.bot_target_id = 0;
        session.bot_burst_left = 0;
    }

    if (engaging) {
        const Vec3 delta = aim_point - eye;
        const float horiz = std::max(length_2d(delta), 1.0e-4f);
        const float want_yaw = std::atan2(delta.y, delta.x) * (180.0f / kPi);
        const float want_pitch =
            std::clamp(std::atan2(delta.z, horiz) * (180.0f / kPi), -89.0f, 89.0f);
        const auto turn_step = [](float current, float target, float max_step) {
            float diff = std::fmod(target - current + 540.0f, 360.0f) - 180.0f;
            if (std::abs(diff) <= max_step) {
                return target;
            }
            return current + (diff > 0.0f ? max_step : -max_step);
        };
        const float max_turn = 240.0f * static_cast<float>(config_.tick_seconds);
        session.bot_yaw_degrees = turn_step(session.bot_yaw_degrees, want_yaw, max_turn);
        session.bot_pitch_degrees =
            std::clamp(turn_step(session.bot_pitch_degrees, want_pitch, max_turn), -89.0f, 89.0f);
        command.yaw_degrees = session.bot_yaw_degrees;
        command.pitch_degrees =
            static_cast<int8_t>(std::clamp(std::lround(session.bot_pitch_degrees), -89l, 89l));

        // Counter-strafe to zero movement inaccuracy while duelling. An objective bot keeps walking
        // to its site or bomb instead, otherwise two bots that see each other across a small map
        // stand still until the round times out.
        command.movement.wish_dir = {};
        if (has_objective_goal && !at_objective_goal) {
            Vec3 to_goal = goal - session.state.position;
            to_goal.z = 0.0f;
            command.movement.wish_dir = steer_bot_direction(session, to_goal, movement_, world_);
        }
        command.use = holding_objective_action;

        const float yaw_err =
            std::abs(std::fmod(want_yaw - session.bot_yaw_degrees + 540.0f, 360.0f) - 180.0f);
        const float pitch_err = std::abs(want_pitch - session.bot_pitch_degrees);
        constexpr double kBotReactionSeconds = 0.22;
        if (server_time_ - session.bot_target_seen_since >= kBotReactionSeconds &&
            yaw_err <= 6.0f && pitch_err <= 6.0f) {
            WeaponState& ws = active_weapon_state(session);
            const Weapon& w = active_weapon(session);
            if (!ws.reloading && ws.ammo_in_mag == 0 && ws.reserve_ammo > 0) {
                PendingAction reload_action;
                reload_action.kind = PendingAction::Kind::reload;
                reload_action.sequence = ++session.bot_shot_sequence;
                (void)queue_action(session, reload_action);
            } else if (!ws.reloading && ws.ammo_in_mag > 0 && server_time_ >= ws.next_fire_time &&
                       server_time_ >= session.bot_burst_pause_until &&
                       server_time_ >= session.next_attack_time) {
                if (session.bot_burst_left <= 0) {
                    session.bot_burst_left = w.def().automatic ? 4 : 1;
                }
                const float yaw_rad = session.bot_yaw_degrees * (kPi / 180.0f);
                const float pitch_rad = session.bot_pitch_degrees * (kPi / 180.0f);
                const Vec3 dir{std::cos(pitch_rad) * std::cos(yaw_rad),
                               std::cos(pitch_rad) * std::sin(yaw_rad), std::sin(pitch_rad)};
                PendingAction shot_action;
                shot_action.kind = PendingAction::Kind::shot;
                shot_action.shot.sequence = ++session.bot_shot_sequence;
                shot_action.shot.client_tick = command.client_tick;
                shot_action.shot.origin = eye;
                shot_action.shot.direction = dir;
                shot_action.shot.weapon_id = session.active_weapon_id();
                if (queue_action(session, shot_action)) {
                    --session.bot_burst_left;
                    if (session.bot_burst_left <= 0) {
                        session.bot_burst_pause_until = server_time_ + 0.22;
                    }
                }
            }
        }
    } else if (has_objective_goal) {
        if (!at_objective_goal) {
            Vec3 delta = goal - session.state.position;
            delta.z = 0.0f;
            const Vec3 wish = steer_bot_direction(session, delta, movement_, world_);
            command.movement.wish_dir = wish;
            if (bot_can_see(eye, goal)) {
                const Vec3 aim_dir = length_squared(wish) > 1.0e-6f ? wish : delta;
                command.yaw_degrees = std::atan2(aim_dir.y, aim_dir.x) * (180.0f / kPi);
                session.bot_yaw_degrees = command.yaw_degrees;
            }
        }
        command.use = holding_objective_action;
    } else if (decoy_noise_active_) {
        if (bot_can_see(eye, decoy_noise_)) {
            const Vec3 delta = decoy_noise_ - session.state.position;
            command.yaw_degrees = std::atan2(delta.y, delta.x) * (180.0f / kPi);
            session.bot_yaw_degrees = command.yaw_degrees;
        }
    } else if (session.bot_combat) {
        // Patrol toward the bombsite (or bomb) so combat bots find engagements instead of camping
        // spawn.
        const Vec3 patrol = bomb.planted ? bomb.position : bombsite_center(config_);
        Vec3 delta = patrol - session.state.position;
        delta.z = 0.0f;
        if (length_2d(delta) > 96.0f) {
            const Vec3 wish = steer_bot_direction(session, delta, movement_, world_);
            command.movement.wish_dir = wish;
            if (bot_can_see(eye, goal)) {
                const Vec3 aim_dir = length_squared(wish) > 1.0e-6f ? wish : delta;
                command.yaw_degrees = std::atan2(aim_dir.y, aim_dir.x) * (180.0f / kPi);
                session.bot_yaw_degrees = command.yaw_degrees;
            }
        }
    }
    handle_input_command(session, command, server_time_);
}

bool GameServer::wall_blocked(const Vec3& from, const Vec3& to) const {
    return segment_blocked(from, to, config_.combat_walls, combat_wall_bvh_);
}

// Records that `victim` was hurt from `source`, for the directional damage arrows.
// Friendly-fire damage multipliers (a teammate hurts you less than an enemy does).
constexpr float kFriendlyBulletScale = 0.33f;
constexpr float kFriendlyGrenadeScale = 0.85f;
constexpr float kFriendlyFireScale = 0.4f;

static void note_damage(ClientSession& victim, const Vec3& source) {
    const Vec3 to = source - victim.state.position;
    if (length_2d(to) > 1.0f) {
        const float yaw = std::atan2(to.y, to.x) * (180.0f / kPi);
        victim.damage_yaw = static_cast<uint8_t>(
            std::lround(std::fmod(yaw + 360.0f, 360.0f) * (256.0f / 360.0f)) & 0xFF);
    }
    ++victim.damage_serial;
}

void GameServer::add_smoke_hole(const Vec3& position, float radius, double seconds) {
    constexpr std::size_t kMaxSmokeHoles = 64;
    for (const ServerGrenade& live : grenades_) {
        if (live.grenade.type == GrenadeType::smoke && live.detonated_at >= 0.0 &&
            length(live.grenade.position - position) < kSmokeRadius + radius) {
            if (smoke_holes_.size() >= kMaxSmokeHoles) {
                smoke_holes_.erase(smoke_holes_.begin());
            }
            smoke_holes_.push_back({position, radius, server_time_ + seconds});
            return;
        }
    }
}

bool GameServer::bot_can_see(const Vec3& from, const Vec3& to) const {
    std::array<Vec3, net::kMaxGrenadesPerSnapshot> centres{};
    std::size_t count = 0;
    for (const ServerGrenade& live : grenades_) {
        if (live.grenade.type != GrenadeType::smoke || live.detonated_at < 0.0) {
            continue;
        }
        const double age = server_time_ - live.detonated_at;
        if (age > kSmokeBloomSeconds && age < kSmokeDuration - kSmokeFadeSeconds) {
            centres[count++] = live.grenade.position;
        }
    }
    if (count > 0 && smoke_blocks_sight(from, to, std::span<const Vec3>{centres.data(), count},
                                        std::span<const SmokeHole>{smoke_holes_})) {
        return false;
    }
    return !wall_blocked(from, to);
}

void GameServer::handle_plant(ClientSession& session, const net::PlantRequest& request) {
    (void)request;
    // A single packet must not finish a plant. The hold is read from input commands.
    ++session.actions_rejected;
}

void GameServer::advance_plant(ClientSession& session, bool fresh, bool use_held,
                               const MovementInput& input) {
    if (!fresh) {
        return;
    }
    const game::MatchPlayer* player = match_.find_player(session.player_id);
    const bool moving =
        input.jump || length(Vec3{input.wish_dir.x, input.wish_dir.y, 0.0f}) > 0.01f;
    const bool holding = use_held && !moving && session.alive && player != nullptr &&
                         player->has_bomb && player->team == game::Team::terrorists &&
                         match_.phase() == game::RoundPhase::live && !match_.bomb().planted &&
                         is_on_bombsite(config_, session.state.position);
    if (!holding) {
        session.plant_seconds = 0.0;
        return;
    }
    session.plant_seconds += config_.tick_seconds;
    if (session.plant_seconds + 1.0e-9 < match_.config().plant_time) {
        return;
    }
    session.plant_seconds = 0.0;
    if (match_.plant_bomb(session.player_id, session.state.position)) {
        log::info("player {} planted the bomb", session.player_id);
    }
}

void GameServer::advance_defuse(ClientSession& session, bool fresh, bool use_held,
                                const MovementInput& input) {
    if (!fresh) {
        return;
    }
    const bool moving =
        input.jump || length(Vec3{input.wish_dir.x, input.wish_dir.y, 0.0f}) > 0.01f;
    const game::BombState& bomb = match_.bomb();
    const bool holding =
        use_held && !moving && session.alive && session.team == game::Team::counter_terrorists &&
        match_.phase() == game::RoundPhase::live && bomb.planted && !bomb.defused &&
        !bomb.exploded && length(session.state.position - bomb.position) <= kMaxDefuseDistance;
    if (!holding) {
        session.defuse_seconds = 0.0;
        return;
    }
    session.defuse_seconds += config_.tick_seconds;
    const double needed =
        session.has_defuse_kit ? match_.config().defuse_time_kit : match_.config().defuse_time;
    if (session.defuse_seconds + 1.0e-9 < needed) {
        return;
    }
    session.defuse_seconds = 0.0;
    if (match_.defuse_bomb(session.player_id)) {
        log::info("player {} defused the bomb", session.player_id);
    }
}

void GameServer::handle_defuse(ClientSession& session, const net::DefuseRequest& request) {
    (void)request;
    // A single packet must not finish a defuse. The hold is read from input commands.
    ++session.actions_rejected;
}

void GameServer::handle_shot(ClientSession& shooter, const net::ShotRequest& shot) {
    if (match_.phase() != game::RoundPhase::live || !shooter.alive || shooter.health <= 0.0f ||
        server_time_ < shooter.next_attack_time || shooter.plant_seconds > 0.0 ||
        shooter.defuse_seconds > 0.0) {
        ++shooter.shots_rejected;
        return;
    }

    // Direction: finite (checked by the deserializer), roughly unit length, within the pitch clamp.
    const float direction_length = length(shot.direction);
    if (!(direction_length > 0.5f && direction_length < 2.0f)) {
        ++shooter.shots_rejected;
        return;
    }
    const Vec3 direction = shot.direction * (1.0f / direction_length);
    if (std::abs(direction.z) > kMaxShotDirectionZ) {
        ++shooter.shots_rejected;
        return;
    }

    // The weapon the client fired must still be the server's active weapon (a switch or drop queued
    // after the shot runs after it, so an honest client always matches).
    if (shot.weapon_id != shooter.active_weapon_id()) {
        ++shooter.shots_rejected;
        return;
    }

    // Authoritative origin: the server's eye position at the shot's input tick. The client's
    // origin is only compared against it to reject manipulated packets.
    const uint32_t shooter_tick = server_tick_for(shooter, shot.client_tick);
    MovementState shooter_state = shooter.state;
    if (const auto historical = history_.rewind(shooter.player_id, shooter_tick)) {
        shooter_state = historical->state;
    }
    const Vec3 eye = shooter_state.position + Vec3{0.0f, 0.0f, movement_.eye_height(shooter_state)};
    if (!(length(shot.origin - eye) <= kMaxShotOriginError)) {
        ++shooter.shots_rejected;
        return;
    }

    Weapon& weapon = active_weapon(shooter);
    WeaponState& weapon_state = active_weapon_state(shooter);
    weapon.tick(weapon_state, server_time_);
    FireContext fire_context;
    fire_context.origin = eye;
    fire_context.direction = direction;
    fire_context.horizontal_speed = length_2d(shooter_state.velocity);
    fire_context.grounded = shooter_state.grounded;
    fire_context.crouched = shooter_state.ducking > 0.5f;
    if (const auto land_tick = history_.latest_landing_tick(shooter.player_id, shooter_tick)) {
        const uint32_t delta = net::serial_delta(*land_tick, shooter_tick);
        const double age =
            delta < net::kSerialHalfRange ? static_cast<double>(delta) * config_.tick_seconds : 0.0;
        fire_context.seconds_since_land = static_cast<float>(age);
    }
    fire_context.scoped = false;
    for (std::size_t i = shooter.scope_history.size(); i > 0; --i) {
        const ClientSession::ScopeSample& sample = shooter.scope_history[i - 1];
        if (sample.client_tick == shot.client_tick ||
            net::serial_before(sample.client_tick, shot.client_tick)) {
            const bool fresh_scope =
                !shooter.has_scoped_shot ||
                net::serial_after(sample.start_tick, shooter.last_scoped_shot_tick);
            fire_context.scoped =
                fresh_scope && scope_settled(sample.scoped, sample.start_tick, shot.client_tick,
                                             config_.tick_seconds);
            break;
        }
    }
    // Server-owned randomness: keyed by a secret the client never sees, the player and the
    // server's own count of accepted shots. Nothing in the packet changes it.
    fire_context.rng_seed = shot_secret_ ^ (uint64_t{shooter.player_id} * 0xD6E8FEB86659FD93ULL) ^
                            (shooter.shots_accepted * 0x9E3779B97F4A7C15ULL);

    ShotEvent fired;
    if (!weapon.try_fire(weapon_state, server_time_, fire_context, fired)) {
        ++shooter.shots_rejected;
        return;
    }
    ++shooter.shots_accepted;
    shooter.last_shot_direction = fired.direction;
    shooter.last_shot_scoped = fire_context.scoped;
    shooter.last_shot_spread_degrees = fired.spread_degrees;
    if (weapon.def().zoom_fov > 0.0f) {
        // Bolt cycles: out of the scope until the zoom input is released and pressed again.
        shooter.scoped = false;
        shooter.scope_needs_release = true;
        if (fire_context.scoped) {
            shooter.has_scoped_shot = true;
            shooter.last_scoped_shot_tick = shot.client_tick;
        }
    }

    uint32_t rewind_tick = shooter_tick;
    const double measured_rewind = shooter.has_rtt ? shooter.rtt_seconds + 0.05 : kMaxRewindSeconds;
    const double rewind_limit = std::clamp(measured_rewind, 0.05, kMaxRewindSeconds);
    const auto max_rewind_ticks =
        static_cast<uint32_t>(std::max(1.0, rewind_limit / config_.tick_seconds));
    const uint32_t min_tick =
        server_ticks_elapsed_ >= max_rewind_ticks ? server_tick_ - max_rewind_ticks : 0;
    if (rewind_tick != min_tick && net::serial_before(rewind_tick, min_tick)) {
        rewind_tick = min_tick;
    }
    if (rewind_tick != server_tick_ && net::serial_after(rewind_tick, server_tick_)) {
        rewind_tick = server_tick_;
    }

    // Resolve along the server-computed direction so authoritative spread and recoil
    // apply; the client only supplies its view direction. Damage accumulates across pellets.
    combat_world_scratch_.targets.clear();
    CombatWorld& world = combat_world_scratch_;
    world.shared_walls = &config_.combat_walls;
    world.shared_wall_bvh = &combat_wall_bvh_;
    for (const ClientSession& other : sessions_) {
        if (other.player_id == shooter.player_id || !other.alive) {
            continue;
        }
        MovementState target_state = other.state;
        if (const auto historical = history_.rewind(other.player_id, rewind_tick)) {
            target_state = historical->state;
        }
        CombatTarget target;
        target.id = other.player_id;
        target.health = other.health;
        target.armor = other.armor;
        target.helmet = other.helmet;
        target.alive = other.alive;
        // Friendly fire is on but reduced; the shooter never gets here.
        target.damage_taken_scale = other.team != game::Team::none && other.team == shooter.team
                                        ? kFriendlyBulletScale
                                        : 1.0f;
        target.hitboxes = make_player_hitboxes(target_state.position, target_state.ducking);
        world.targets.push_back(target);
    }

    struct PelletContext {
        CombatWorld* world;
        const WeaponDef* definition;
        uint32_t rewind_tick;
        uint32_t shooter_id;
        double server_time;
        Vec3 eye;
        uint64_t seed;
    } pellet_context{&world,       &weapon.def(), rewind_tick, shooter.player_id,
                     server_time_, eye,           fired.seed};
    {
        // The bullet opens a small gap where it crosses a cloud (closest approach to its centre).
        for (const ServerGrenade& live : grenades_) {
            if (live.grenade.type != GrenadeType::smoke || live.detonated_at < 0.0) {
                continue;
            }
            const float t = dot(live.grenade.position - eye, fired.direction);
            const Vec3 closest = eye + fired.direction * std::max(t, 0.0f);
            if (t > 0.0f && length(closest - live.grenade.position) < kSmokeRadius) {
                add_smoke_hole(closest, kSmokeBulletHoleRadius,
                               static_cast<double>(kSmokeBulletHoleSeconds));
            }
        }
    }
    weapon.for_each_pellet_direction(
        fired, &pellet_context, [](void* opaque, const Vec3& pellet_direction) {
            auto& context = *static_cast<PelletContext*>(opaque);
            ShotEvent event;
            event.origin = context.eye;
            event.direction = pellet_direction;
            event.seed = context.seed;
            event.time = context.server_time;
            const ResolvedShot result = resolve_shot(event, *context.definition, *context.world);
            if (result.hit_target) {
                std::array<char, 192> message{};
                const auto formatted = std::format_to_n(
                    message.data(), message.size(),
                    "player {} hit player {} {} for {:.1f} (rewind {})", context.shooter_id,
                    result.target_id, hit_group_name(result.group), result.damage,
                    context.rewind_tick);
                log::write(
                    log::Level::info,
                    std::string_view{message.data(),
                                     std::min<std::size_t>(static_cast<std::size_t>(formatted.size),
                                                           message.size())});
            }
        });

    for (const CombatTarget& resolved_target : world.targets) {
        ClientSession* target = find_session_by_id(sessions_, resolved_target.id);
        if (target == nullptr || !target->alive) {
            continue;
        }
        if (resolved_target.health < target->health) {
            note_damage(*target, eye);
        }
        target->health = resolved_target.health;
        target->armor = resolved_target.armor;
        target->helmet = resolved_target.helmet;
        target->alive = resolved_target.alive;
        if (!target->alive) {
            kill_session(*target, shooter.player_id, weapon.def().kill_reward);
        }
    }
}

// The gun a body or a team-switch leaves behind. Equipment (the Zeus) stays, like the knife.
[[nodiscard]] WeaponSlot gun_to_drop(const ClientSession& session) {
    const bool held_gun = session.active_slot != WeaponSlot::melee &&
                          session.active_slot != WeaponSlot::equipment &&
                          session.weapon_in(session.active_slot) != kNoWeapon;
    if (held_gun) {
        return session.active_slot;
    }
    if (session.weapon_in(WeaponSlot::primary) != kNoWeapon) {
        return WeaponSlot::primary;
    }
    return session.weapon_in(WeaponSlot::secondary) != kNoWeapon ? WeaponSlot::secondary
                                                                 : WeaponSlot::melee;
}

void GameServer::kill_session(ClientSession& victim, uint32_t killer_id, int kill_reward) {
    victim.alive = false;
    victim.health = 0.0f;
    victim.plant_seconds = 0.0;
    victim.defuse_seconds = 0.0;
    // The body drops its gun: the held one, else the best it carries. Grenades are lost.
    drop_weapon(victim, gun_to_drop(victim));
    victim.grenades = {};
    victim.has_defuse_kit = false;
    victim.helmet = false;
    victim.died_last_round = true;
    reset_scope(victim);
    victim.last_killer_id = killer_id;
    match_.on_player_killed(killer_id, victim.player_id, kill_reward, victim.state.position);
}

void GameServer::tick_bomb() {
    for (ClientSession& session : sessions_) {
        if (!session.alive) {
            continue;
        }
        (void)match_.try_pickup_bomb(session.player_id, session.state.position);
    }
}

void GameServer::handle_throw(ClientSession& thrower, const net::ThrowRequest& request) {
    const std::size_t type = request.grenade; // < kGrenadeTypes (deserializer)
    const float direction_length = length(request.direction);
    if (match_.phase() != game::RoundPhase::live || !thrower.alive || thrower.grenades[type] == 0 ||
        server_time_ < thrower.next_throw_time || thrower.plant_seconds > 0.0 ||
        thrower.defuse_seconds > 0.0 || !(direction_length > 0.5f && direction_length < 2.0f) ||
        grenades_.size() >= net::kMaxGrenadesPerSnapshot) {
        ++thrower.throws_rejected;
        return;
    }
    const Vec3 direction = request.direction * (1.0f / direction_length);
    if (std::abs(direction.z) > kMaxShotDirectionZ) {
        ++thrower.throws_rejected;
        return;
    }
    // Thrown from the server's eye and velocity at the request's input tick, like a shot.
    MovementState state = thrower.state;
    if (const auto historical =
            history_.rewind(thrower.player_id, server_tick_for(thrower, request.client_tick))) {
        state = historical->state;
    }
    const Vec3 eye = state.position + Vec3{0.0f, 0.0f, movement_.eye_height(state)};
    ServerGrenade live;
    live.id = next_grenade_id_++;
    if (next_grenade_id_ == 0) {
        next_grenade_id_ = 1;
    }
    live.thrower_id = thrower.player_id;
    live.grenade = throw_grenade(static_cast<GrenadeType>(type), eye, direction, state.velocity,
                                 request.lob ? 0.5f : 1.0f);
    grenades_.push_back(live);
    --thrower.grenades[type];
    ++thrower.throws_accepted;
    thrower.next_throw_time = server_time_ + kThrowCooldownSeconds;
    thrower.next_attack_time = server_time_ + kThrowRecoverySeconds;
    reset_scope(thrower);
}

void GameServer::tick_grenades() {
    const auto dt = static_cast<float>(config_.tick_seconds);
    // Bots already ran this tick, so a decoy that fires now is heard on the next tick.
    decoy_noise_active_ = false;
    for (ServerGrenade& live : grenades_) {
        if (live.detonated_at < 0.0 && step_grenade(live.grenade, dt, world_)) {
            live.detonated_at = server_time_;
            if (live.grenade.type == GrenadeType::decoy) {
                live.next_noise_time = server_time_;
            }
            detonate(live);
        }
    }

    std::erase_if(smoke_holes_,
                  [this](const SmokeHole& hole) { return hole.expires <= server_time_; });
    std::erase_if(chat_, [this](const ChatLine& line) { return line.expires <= server_time_; });
    const auto smoke_covers = [this](const Vec3& centre) {
        for (const ServerGrenade& other : grenades_) {
            if (other.grenade.type != GrenadeType::smoke || other.detonated_at < 0.0) {
                continue;
            }
            if (length(other.grenade.position - centre) <= kSmokeRadius) {
                return true;
            }
        }
        return false;
    };
    for (ServerGrenade& live : grenades_) {
        if (live.detonated_at < 0.0) {
            continue;
        }
        const bool fire = live.grenade.type == GrenadeType::molotov ||
                          live.grenade.type == GrenadeType::incendiary;
        if (fire) {
            // A smoke that pops on this same tick puts the fire out before it deals damage.
            // The erase below removes the patch; backdating the stamp can cross zero and
            // look like the grenade is still in the air.
            if (smoke_covers(live.grenade.position)) {
                continue;
            }
            const Vec3 origin = live.grenade.position;
            for (ClientSession& session : sessions_) {
                if (!session.alive) {
                    continue;
                }
                const float distance = length(Vec3{session.state.position.x - origin.x,
                                                   session.state.position.y - origin.y, 0.0f});
                const float per_second = fire_damage_per_second(distance);
                if (per_second <= 0.0f) {
                    continue;
                }
                const Vec3 body = session.state.position + Vec3{0.0f, 0.0f, 36.0f};
                if (wall_blocked(origin + Vec3{0.0f, 0.0f, 36.0f}, body)) {
                    continue;
                }
                float scale = 1.0f;
                if (session.player_id != live.thrower_id) {
                    const ClientSession* thrower = find_session_by_id(sessions_, live.thrower_id);
                    if (thrower != nullptr && thrower->team != game::Team::none &&
                        thrower->team == session.team) {
                        scale = kFriendlyFireScale;
                    }
                }
                session.health -= per_second * dt * scale; // fire ignores armor
                note_damage(session, origin);
                if (session.health <= 0.0f) {
                    kill_session(session, live.thrower_id, kFireKillReward);
                }
            }
        } else if (live.grenade.type == GrenadeType::decoy &&
                   server_time_ + 1.0e-9 >= live.next_noise_time) {
            decoy_noise_active_ = true;
            decoy_noise_ = live.grenade.position;
            live.next_noise_time += static_cast<double>(kDecoyInterval);
        }
    }

    std::erase_if(grenades_, [this, &smoke_covers](const ServerGrenade& live) {
        if (live.detonated_at < 0.0) {
            return false;
        }
        const bool fire = live.grenade.type == GrenadeType::molotov ||
                          live.grenade.type == GrenadeType::incendiary;
        if (fire && smoke_covers(live.grenade.position)) {
            return true;
        }
        const double shown = live.grenade.type == GrenadeType::smoke ? kSmokeDuration
                             : live.grenade.type == GrenadeType::molotov ||
                                     live.grenade.type == GrenadeType::incendiary
                                 ? kFireDuration
                             : live.grenade.type == GrenadeType::decoy ? kDecoyDuration
                                                                       : kExplosionShownSeconds;
        return server_time_ - live.detonated_at >= shown;
    });
}

void GameServer::detonate(const ServerGrenade& live) {
    const Vec3 origin = live.grenade.position + Vec3{0.0f, 0.0f, 4.0f};
    if (live.grenade.type == GrenadeType::he) {
        add_smoke_hole(origin, kSmokeHeHoleRadius, static_cast<double>(kSmokeHeHoleSeconds));
    }
    for (ClientSession& session : sessions_) {
        if (!session.alive) {
            continue;
        }
        if (live.grenade.type == GrenadeType::he) {
            const Vec3 body = session.state.position + Vec3{0.0f, 0.0f, 36.0f};
            const float damage_raw = he_damage(length(body - origin));
            if (damage_raw <= 0.0f || wall_blocked(origin, body)) {
                continue;
            }
            float damage = damage_raw;
            if (session.player_id != live.thrower_id) {
                const ClientSession* thrower = find_session_by_id(sessions_, live.thrower_id);
                if (thrower != nullptr && thrower->team != game::Team::none &&
                    thrower->team == session.team) {
                    damage *= kFriendlyGrenadeScale;
                }
            }
            if (session.armor > 0.0f) { // same armour rule as bullets with no penetration
                const float absorbed = damage * 0.5f;
                damage -= absorbed;
                session.armor = std::max(0.0f, session.armor - absorbed * 0.5f);
                if (session.armor <= 0.0f) {
                    session.helmet = false;
                }
            }
            session.health -= damage;
            note_damage(session, origin);
            if (session.health <= 0.0f) {
                kill_session(session, live.thrower_id, kHeKillReward);
            }
        } else if (live.grenade.type == GrenadeType::flash) {
            const Vec3 eye =
                session.state.position + Vec3{0.0f, 0.0f, movement_.eye_height(session.state)};
            const float yaw = session.last_yaw_degrees * (kPi / 180.0f);
            const float pitch = static_cast<float>(session.last_pitch_degrees) * (kPi / 180.0f);
            const Vec3 forward{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw),
                               std::sin(pitch)};
            const float strength = flash_strength(eye, forward, origin, bot_can_see(eye, origin));
            if (strength > 0.02f) {
                ++session.flash_serial;
                session.flash_amount = static_cast<uint8_t>(std::lround(strength * 255.0f));
                session.bot_blind_until = std::max(
                    session.bot_blind_until, server_time_ + static_cast<double>(strength) * 3.0);
            }
        }
    }
}

void GameServer::respawn_session(ClientSession& session) {
    const game::MatchPlayer* match_player = match_.find_player(session.player_id);
    if (match_player == nullptr) {
        return;
    }
    session.team = match_player->team;
    if (match_player->team == game::Team::none || !match_player->alive) {
        session.alive = false;
        session.health = 0.0f;
        return;
    }
    const bool pistol_round = match_.is_pistol_round();
    session.team = match_player->team;
    if (pistol_round || session.died_last_round) {
        give_default_loadout(session);
    } else {
        // Survivors keep their guns (refilled) and spawn holding their best weapon.
        for (std::size_t i = 0; i < session.loadout.size(); ++i) {
            if (is_valid_weapon(session.loadout[i])) {
                weapons_[session.loadout[i]].reset(session.weapon_states[i]);
            }
        }
        session.active_slot = session.weapon_in(WeaponSlot::primary) != kNoWeapon
                                  ? WeaponSlot::primary
                                  : WeaponSlot::secondary;
    }

    const std::size_t spawn_index = session.team == game::Team::terrorists
                                        ? next_terrorist_spawn_++
                                        : next_counter_terrorist_spawn_++;
    const SpawnPoint spawn = free_spawn_for(config_, session.team, spawn_index, sessions_,
                                            session.player_id, movement_, world_);
    session.state = MovementState{};
    session.state.position = spawn.position;
    session.state.grounded = true;
    session.last_yaw_degrees = spawn.yaw_degrees;
    session.bot_yaw_degrees = spawn.yaw_degrees;
    session.bot_pitch_degrees = 0.0f;
    session.bot_target_id = 0;
    session.bot_bought_this_round = false;
    session.bot_blind_until = 0.0;
    session.bot_burst_left = 0;
    session.bot_burst_pause_until = 0.0;
    session.health = 100.0f;
    if (pistol_round || session.died_last_round) {
        session.armor = 0.0f;
        session.helmet = false;
        session.has_defuse_kit = false;
    }
    session.plant_seconds = 0.0;
    session.defuse_seconds = 0.0;
    session.alive = true;
    session.died_last_round = false;
    session.actions.clear();
    session.scope_history.clear();
    reset_scope(session);
    session.last_killer_id = 0;
}

void GameServer::respawn_all() {
    grenades_.clear();
    for (ClientSession& session : sessions_) {
        session.alive = false;
    }
    for (ClientSession& session : sessions_) {
        respawn_session(session);
    }
}

void GameServer::sync_session_from_match(ClientSession& session) {
    const game::MatchPlayer* player = match_.find_player(session.player_id);
    if (player == nullptr) {
        return;
    }
    session.team = player->team;
    if (!player->alive) {
        session.alive = false;
        session.health = 0.0f;
    }
}

void GameServer::log_match_events() {
    const game::RoundPhase phase = match_.phase();
    if (phase != logged_phase_) {
        logged_phase_ = phase;
        static constexpr const char* kPhase[] = {"warmup",    "freeze time", "live",
                                                 "round end", "halftime",    "match end"};
        static constexpr const char* kReason[] = {"none",
                                                  "terrorists win by elimination",
                                                  "counter-terrorists win by elimination",
                                                  "bomb exploded",
                                                  "bomb defused",
                                                  "time expired"};
        const auto reason = static_cast<std::size_t>(match_.end_reason());
        if (phase == game::RoundPhase::round_end) {
            log::info("Round {} over: {} (T {} - CT {})", match_.round_number(),
                      reason < std::size(kReason) ? kReason[reason] : "?",
                      match_.score(game::Team::terrorists),
                      match_.score(game::Team::counter_terrorists));
        } else {
            log::info(
                "Round {}: {}{} (T {} - CT {})", match_.round_number(),
                kPhase[static_cast<std::size_t>(phase)], match_.in_overtime() ? " [overtime]" : "",
                match_.score(game::Team::terrorists), match_.score(game::Team::counter_terrorists));
        }
    }
    const bool planted = match_.bomb().planted;
    if (planted != logged_bomb_planted_) {
        logged_bomb_planted_ = planted;
        if (planted) {
            log::info("Round {}: bomb planted", match_.round_number());
        }
    }
}

void GameServer::tick(double now) {
    match_.tick(config_.tick_seconds);
    log_match_events();
    const uint32_t round_number = static_cast<uint32_t>(match_.round_number());
    if (round_number != last_round_number_) {
        last_round_number_ = round_number;
        dropped_.clear();
        respawn_all();
    }

    ++server_tick_;
    ++server_ticks_elapsed_;

    for (auto it = sessions_.begin(); it != sessions_.end();) {
        ClientSession& session = *it;
        if (session.bot) {
            session.last_seen = now;
        }
        if (now - session.last_seen > config_.client_timeout_seconds) {
            log::info("Client timed out: {} (player {})", session.endpoint.to_string(),
                      session.player_id);
            release_session(session, false);
            it = sessions_.erase(it);
            continue;
        }

        drive_bot(session);
        sync_session_from_match(session);
        for (std::size_t i = 0; i < session.loadout.size(); ++i) {
            if (is_valid_weapon(session.loadout[i])) {
                weapons_[session.loadout[i]].tick(session.weapon_states[i], server_time_);
            }
        }

        // One fresh input per tick. A second is applied only while earlier ticks received
        // nothing, so a jitter burst drains and inputs applied never exceed ticks simulated.
        ++session.ticks_simulated;
        const bool was_airborne = !session.state.grounded;
        const int runs =
            session.commands.size() >= 2 && session.inputs_applied + 1 < session.ticks_simulated
                ? 2
                : 1;
        for (int run = 0; run < runs; ++run) {
            MovementInput input{};
            bool step_use = false;
            bool fresh_use = false;
            bool consumed = false;
            if (!session.commands.empty()) {
                const net::InputCommand command = session.commands.front();
                session.commands.pop_front();
                if (!session.has_last_processed_command ||
                    net::serial_after(command.sequence, session.last_processed_command)) {
                    session.last_processed_command = command.sequence;
                    session.has_last_processed_command = true;
                    input = command.movement;
                    input.max_speed =
                        weapon_def(session.active_weapon_id()).move_speed; // never the client's
                    session.last_input = input;
                    session.has_last_input = true;
                    session.last_use = command.use;
                    step_use = command.use;
                    fresh_use = true;
                    // This client tick was already stepped while its packet was late.
                    if (session.covered_client_tick > 0 &&
                        !net::serial_after(command.client_tick, session.covered_client_tick)) {
                        input = MovementInput{};
                        step_use = false;
                        fresh_use = false;
                    }
                    if (net::serial_after(command.client_tick, session.covered_client_tick)) {
                        session.covered_client_tick = command.client_tick;
                    }
                    session.last_yaw_degrees = command.yaw_degrees;
                    session.last_pitch_degrees = command.pitch_degrees;
                    session.last_processed_client_tick = command.client_tick;
                    apply_zoom_input(session, command);
                    session.scope_history.push_back_overwrite(
                        {command.client_tick, session.scoped, session.scope_start_client_tick});
                    ++session.inputs_applied;
                    session.command_ticks.push_back_overwrite({command.client_tick, server_tick_});
                    consumed = true;
                }
            }
            // No fresh command: keep holding the last wish so a one-tick gap does not stop the
            // player. That hold counts as the step for the next client tick, so the late packet
            // is acknowledged without moving a second time.
            if (!consumed && session.has_last_input) {
                input = session.last_input;
                step_use = session.last_use;
                ++session.inputs_applied;
                ++session.covered_client_tick;
            }

            const bool can_move =
                match_.phase() == game::RoundPhase::live && session.alive && session.health > 0.0f;
            if (!can_move) {
                input = MovementInput{};
                step_use = false;
                if (fresh_use) {
                    session.plant_seconds = 0.0;
                    session.defuse_seconds = 0.0;
                }
                fresh_use = false;
            }

            if (session.alive) {
                // Other players are temporary boxes on top of the static world, removed after the
                // step (no per-player copy of the map).
                const std::size_t static_boxes = world_.boxes().size();
                for (const ClientSession& other : sessions_) {
                    if (&other == &session || !other.alive) {
                        continue;
                    }
                    const Vec3 half = movement_.hull_half_extents(other.state);
                    world_.add_box(
                        {{other.state.position.x - half.x, other.state.position.y - half.y,
                          other.state.position.z},
                         {other.state.position.x + half.x, other.state.position.y + half.y,
                          other.state.position.z + half.z * 2.0f}});
                }

                const MovementState previous = session.state;
                const MovementStep step = movement_.step(session.state, input, world_);
                world_.truncate_boxes(static_boxes);
                session.state = step.state;
                if (step.landed) {
                    // Hard landings hurt (armor does not help). A fall that kills credits no one.
                    session.health -= fall_damage(-previous.velocity.z);
                    if (session.health <= 0.0f && session.alive) {
                        kill_session(session, session.player_id, 0);
                    }
                }

                const MovementValidationResult validation =
                    validate_tick(previous, session.state, movement_.rules());
                if (!validation.ok) {
                    session.state = previous;
                    ++session.validation_failures;
                    log::warn("Movement rejected for player {}: {}", session.player_id,
                              validation.reason);
                }
            }
            advance_plant(session, fresh_use, step_use, input);
            advance_defuse(session, fresh_use, step_use, input);
        }

        history_.record(session.player_id, server_tick_, session.state,
                        was_airborne && session.state.grounded);
        ++it;
    }

    // Weapon actions run after every player has moved and been recorded this tick, so a shot sees
    // the same world state the history (and lag compensation) holds.
    for (ClientSession& session : sessions_) {
        process_actions(session);
    }
    tick_grenades();

    if (server_ticks_elapsed_ > config_.history_ticks) {
        const uint64_t expire_elapsed =
            server_ticks_elapsed_ - static_cast<uint64_t>(config_.history_ticks);
        history_.expire_before(static_cast<uint32_t>(expire_elapsed));
    }

    tick_dropped_weapons();
    tick_bomb();
    for (ClientSession& session : sessions_) {
        refresh_spectate(session);
    }
    server_time_ += config_.tick_seconds;
}

void GameServer::prepare_snapshot_player_slot(std::size_t index, const std::string& name) {
    for (net::WorldSnapshot& snapshot : snapshot_scratch_) {
        if (snapshot.players.size() <= index) {
            snapshot.players.resize(index + 1);
        }
        snapshot.players[index].name.reserve(name.size());
    }
}

void GameServer::build_snapshot_into(net::WorldSnapshot& snapshot) const {
    snapshot.server_time = server_time_;
    snapshot.server_tick = server_tick_;
    snapshot.round_phase = static_cast<uint8_t>(match_.phase());
    snapshot.round_end_reason = static_cast<uint8_t>(match_.end_reason());
    snapshot.round_number = static_cast<uint16_t>(match_.round_number());
    snapshot.score_terrorists = static_cast<int16_t>(match_.score(game::Team::terrorists));
    snapshot.score_counter_terrorists =
        static_cast<int16_t>(match_.score(game::Team::counter_terrorists));
    snapshot.phase_time_left = static_cast<float>(match_.phase_time_left());
    const auto& dropped_items = dropped_.items();
    snapshot.dropped.resize(dropped_items.size());
    for (std::size_t i = 0; i < dropped_items.size(); ++i) {
        const DroppedWeapon& d = dropped_items[i];
        snapshot.dropped[i] = {d.serial,
                               static_cast<uint8_t>(d.weapon),
                               {d.position[0], d.position[1], d.position[2]},
                               d.yaw_degrees};
    }

    const game::BombState& bomb = match_.bomb();
    snapshot.bomb.planted = bomb.planted;
    snapshot.bomb.defused = bomb.defused;
    snapshot.bomb.exploded = bomb.exploded;
    snapshot.bomb.dropped = bomb.dropped;
    snapshot.bomb.position = bomb.position;
    snapshot.bomb.timer = static_cast<float>(bomb.timer);
    double planting = 0.0;
    for (const ClientSession& session : sessions_) {
        planting = std::max(planting, session.plant_seconds);
    }
    const double plant_time = match_.config().plant_time;
    snapshot.bomb.plant_progress =
        plant_time > 0.0 ? static_cast<float>(std::min(1.0, planting / plant_time)) : 0.0f;
    double defusing = 0.0;
    for (const ClientSession& session : sessions_) {
        const double needed =
            session.has_defuse_kit ? match_.config().defuse_time_kit : match_.config().defuse_time;
        if (needed > 0.0) {
            defusing = std::max(defusing, session.defuse_seconds / needed);
        }
    }
    snapshot.bomb.defuse_progress = static_cast<float>(std::min(1.0, defusing));
    snapshot.bomb.planter_id = bomb.planter_id;
    snapshot.bomb.defuser_id = bomb.defuser_id;

    snapshot.players.resize(sessions_.size());
    for (std::size_t i = 0; i < sessions_.size(); ++i) {
        const ClientSession& session = sessions_[i];
        net::PlayerSnapshot& player = snapshot.players[i];
        player.player_id = session.player_id;
        player.position = session.state.position;
        player.velocity = session.state.velocity;
        player.health = session.health;
        player.armor = session.armor;
        player.ducking = session.state.ducking;
        player.stamina = session.state.stamina;
        player.grounded = session.state.grounded;
        player.jump_held = session.state.jump_held;
        player.team = static_cast<uint8_t>(session.team);
        player.alive = session.alive;
        const game::MatchPlayer* match_player = match_.find_player(session.player_id);
        if (match_player != nullptr) {
            player.money = match_player->money;
        }
        const WeaponState& weapon_state = active_weapon_state(session);
        player.active_weapon = session.active_weapon_id();
        player.primary_weapon = session.weapon_in(WeaponSlot::primary);
        player.secondary_weapon = session.weapon_in(WeaponSlot::secondary);
        player.equipment_weapon = session.weapon_in(WeaponSlot::equipment);
        player.ammo = static_cast<uint16_t>(std::max(0, weapon_state.ammo_in_mag));
        player.reserve = static_cast<uint16_t>(std::max(0, weapon_state.reserve_ammo));
        player.reloading = weapon_state.reloading;
        player.last_processed_command = session.last_processed_command;
        player.yaw_degrees = session.last_yaw_degrees;
        player.pitch_degrees = session.last_pitch_degrees;
        player.name = session.name;
        player.kills = match_player != nullptr ? match_player->kills : 0;
        player.deaths = match_player != nullptr ? match_player->deaths : 0;
        player.ping_ms =
            session.has_rtt
                ? static_cast<uint16_t>(std::clamp(session.rtt_seconds * 1000.0, 0.0, 65535.0))
                : 0;
        player.last_killer_id = session.last_killer_id;
        player.grenades = session.grenades;
        player.flash_serial = session.flash_serial;
        player.flash_amount = session.flash_amount;
        player.damage_serial = session.damage_serial;
        player.damage_yaw = session.damage_yaw;
        player.has_bomb = match_player != nullptr && match_player->has_bomb;
        player.has_defuse_kit = session.has_defuse_kit;
        player.helmet = session.helmet;
        player.spectate_target = session.spectate_target;
        player.position_known = true;
        player.audible = true;
    }
    snapshot.grenades.resize(grenades_.size());
    for (std::size_t i = 0; i < grenades_.size(); ++i) {
        const ServerGrenade& live = grenades_[i];
        net::GrenadeSnapshot g;
        g.id = live.id;
        g.type = static_cast<uint8_t>(live.grenade.type);
        const bool burning = live.grenade.type == GrenadeType::molotov ||
                             live.grenade.type == GrenadeType::incendiary;
        g.state = live.detonated_at < 0.0                   ? net::GrenadeState::flying
                  : live.grenade.type == GrenadeType::smoke ? net::GrenadeState::smoking
                  : burning                                 ? net::GrenadeState::burning
                  : live.grenade.type == GrenadeType::decoy ? net::GrenadeState::decoying
                                                            : net::GrenadeState::exploded;
        g.position = live.grenade.position;
        g.thrower_id = live.thrower_id;
        snapshot.grenades[i] = g;
    }
    // The newest holes win when more than the packet can carry are open.
    const std::size_t hole_count =
        std::min<std::size_t>(smoke_holes_.size(), net::kMaxSmokeHolesPerSnapshot);
    snapshot.smoke_holes.resize(hole_count);
    for (std::size_t i = 0; i < hole_count; ++i) {
        const SmokeHole& hole = smoke_holes_[smoke_holes_.size() - hole_count + i];
        snapshot.smoke_holes[i] = {hole.position, hole.radius};
    }
}

net::WorldSnapshot GameServer::build_snapshot() const {
    net::WorldSnapshot snapshot;
    build_snapshot_into(snapshot);
    return snapshot;
}

bool GameServer::enemy_visible_to(const ClientSession& viewer, const ClientSession& enemy) const {
    const ClientSession* observer = &viewer;
    if (!viewer.alive && viewer.spectate_target != 0) {
        for (const ClientSession& candidate : sessions_) {
            if (candidate.player_id == viewer.spectate_target && candidate.alive) {
                observer = &candidate;
                break;
            }
        }
    }
    if (!observer->alive) {
        return false;
    }

    const Vec3 eye =
        observer->state.position + Vec3{0.0f, 0.0f, movement_.eye_height(observer->state)};
    const float height = 72.0f - 18.0f * std::clamp(enemy.state.ducking, 0.0f, 1.0f);
    const Vec3 feet = enemy.state.position;
    const std::array<Vec3, 11> samples{{
        {0.0f, 0.0f, 12.0f},
        {0.0f, 0.0f, height * 0.5f},
        {0.0f, 0.0f, height - 6.0f},
        {-7.0f, -7.0f, height * 0.58f},
        {-7.0f, 7.0f, height * 0.58f},
        {7.0f, -7.0f, height * 0.58f},
        {7.0f, 7.0f, height * 0.58f},
        {-5.0f, -5.0f, height * 0.88f},
        {-5.0f, 5.0f, height * 0.88f},
        {5.0f, -5.0f, height * 0.88f},
        {5.0f, 5.0f, height * 0.88f},
    }};
    for (const Vec3& sample : samples) {
        if (bot_can_see(eye, feet + sample)) {
            return true;
        }
    }
    return false;
}

bool GameServer::enemy_audible_to(const ClientSession& viewer, const ClientSession& enemy) const {
    if (!enemy.alive) {
        return false;
    }
    const ClientSession* observer = &viewer;
    if (!viewer.alive && viewer.spectate_target != 0) {
        for (const ClientSession& candidate : sessions_) {
            if (candidate.player_id == viewer.spectate_target && candidate.alive) {
                observer = &candidate;
                break;
            }
        }
    }
    return length_squared(enemy.state.position - observer->state.position) <=
           audio::kGunshotRange * audio::kGunshotRange;
}

void GameServer::build_snapshot_for_into(game::Team viewer, net::WorldSnapshot& snapshot) const {
    build_snapshot_into(snapshot);
    for (std::size_t i = 0; i < snapshot.players.size(); ++i) {
        net::PlayerSnapshot& player = snapshot.players[i];
        const ClientSession& target = sessions_[i];
        if (viewer == game::Team::none || target.team != viewer) {
            player.money = net::kMoneyHidden;
            player.grenades = {}; // the other team's utility is not revealed
        }
        if (viewer == game::Team::none || target.team == viewer) {
            player.position_known = true;
            player.audible = true;
            continue;
        }

        bool visible = false;
        bool audible = false;
        for (const ClientSession& observer : sessions_) {
            if (observer.bot || !observer.alive || observer.team != viewer) {
                continue;
            }
            visible = visible || enemy_visible_to(observer, target);
            audible = audible || enemy_audible_to(observer, target);
            if (visible && audible) {
                break;
            }
        }
        if (visible) {
            player.position_known = true;
            player.audible = audible;
        } else {
            hide_enemy_snapshot_state(player, audible);
        }
    }
}

void GameServer::build_snapshot_for_viewer_into(const ClientSession& viewer,
                                                net::WorldSnapshot& snapshot) const {
    build_snapshot_into(snapshot);
    snapshot.chat.clear();
    for (const ChatLine& line : chat_) {
        if (!line.team_only || line.team == viewer.team) {
            snapshot.chat.push_back({line.id, line.sender, line.team_only, line.text});
        }
    }
    for (std::size_t i = 0; i < snapshot.players.size(); ++i) {
        net::PlayerSnapshot& player = snapshot.players[i];
        const ClientSession& target = sessions_[i];
        if (&target != &viewer) { // damage arrows are private to the player who was hit
            player.damage_serial = 0;
            player.damage_yaw = 0;
        }
        if (viewer.team != game::Team::none && target.team != viewer.team) {
            player.money = net::kMoneyHidden;
            player.grenades = {};
            const bool visible = enemy_visible_to(viewer, target);
            const bool audible = enemy_audible_to(viewer, target);
            if (!visible) {
                hide_enemy_snapshot_state(player, audible);
                continue;
            }
            player.position_known = true;
            player.audible = audible;
            continue;
        }
        if (viewer.team == game::Team::none || target.team == viewer.team) {
            if (target.team != viewer.team) {
                player.money = net::kMoneyHidden;
                player.grenades = {};
            }
            player.position_known = true;
            player.audible = true;
        }
    }
}

net::WorldSnapshot GameServer::build_snapshot_for(game::Team viewer) const {
    net::WorldSnapshot snapshot;
    build_snapshot_for_into(viewer, snapshot);
    return snapshot;
}

std::vector<ServerMessage> GameServer::build_time_sync_packets(double now) {
    std::vector<ServerMessage> packets;
    for (ClientSession& session : sessions_) {
        if (session.bot || now < session.next_time_ping_time) {
            continue;
        }
        net::TimePing ping;
        ping.sequence = session.next_time_ping_sequence++;
        ping.client_time = now;
        session.pending_time_ping_sequence = ping.sequence;
        session.pending_time_ping_sent = now;
        session.has_pending_time_ping = true;
        session.next_time_ping_time = now + 1.0;
        packets.push_back({session.endpoint, net::serialize_time_ping(ping)});
    }
    return packets;
}

std::vector<std::pair<net::Endpoint, std::vector<uint8_t>>>
GameServer::build_snapshot_packets() const {
    std::vector<std::pair<net::Endpoint, std::vector<uint8_t>>> packets;
    if (sessions_.empty()) {
        return packets;
    }

    packets.reserve(sessions_.size());
    for (std::size_t i = 0; i < sessions_.size(); ++i) {
        const ClientSession& session = sessions_[i];
        if (session.bot) {
            continue;
        }
        net::WorldSnapshot snapshot;
        build_snapshot_for_viewer_into(session, snapshot);
        packets.emplace_back(session.endpoint, net::serialize_snapshot(snapshot));
    }
    return packets;
}

std::span<const SnapshotPacketView> GameServer::build_snapshot_packet_views() const {
    snapshot_packet_views_.clear();
    for (std::size_t i = 0; i < sessions_.size(); ++i) {
        const ClientSession& session = sessions_[i];
        if (session.bot) {
            continue;
        }
        build_snapshot_for_viewer_into(session, snapshot_scratch_[i]);
        net::serialize_snapshot(snapshot_scratch_[i], snapshot_buffers_[i]);
        const std::vector<uint8_t>& data = snapshot_buffers_[i];
        snapshot_packet_views_.push_back(
            {&session.endpoint, std::span<const uint8_t>{data.data(), data.size()}});
    }
    return snapshot_packet_views_;
}

} // namespace ose::server

namespace ose::server {

std::string GameServer::debug_command(const std::string& line) {
    std::istringstream in(line);
    std::string verb;
    in >> verb;
    ClientSession* human = nullptr;
    for (ClientSession& session : sessions_) {
        if (!session.bot) {
            human = &session;
            break;
        }
    }
    if (human == nullptr) {
        return "no human player";
    }
    if (verb == "tp") {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        in >> x >> y >> z;
        human->state.position = {x, y, z};
        human->state.velocity = {};
        return "teleported";
    }
    if (verb == "hurt") {
        float amount = 10.0f, from_yaw = 0.0f;
        in >> amount >> from_yaw;
        const float rad = from_yaw * (kPi / 180.0f);
        note_damage(*human,
                    human->state.position + Vec3{std::cos(rad), std::sin(rad), 0.0f} * 100.0f);
        human->health -= amount;
        if (human->health <= 0.0f && human->alive) {
            kill_session(*human, 0, 0);
        }
        return "hurt";
    }
    if (verb == "killbots") {
        for (ClientSession& session : sessions_) {
            if (session.bot && session.alive) {
                kill_session(session, human->player_id, 0);
            }
        }
        return "bots killed";
    }
    if (verb == "info") {
        std::ostringstream out;
        out << "pos " << human->state.position.x << ' ' << human->state.position.y << ' '
            << human->state.position.z << " health " << human->health << " alive " << human->alive
            << " stamina " << human->state.stamina << " tick " << server_tick_;
        return out.str();
    }
    return "debug verbs: tp hurt killbots info";
}

} // namespace ose::server
