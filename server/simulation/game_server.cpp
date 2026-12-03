#include "server/simulation/game_server.h"

#include "engine/core/log.h"
#include "engine/movement/movement_validation.h"
#include "engine/weapons/combat.h"
#include "engine/weapons/weapon_catalog.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ose::server {
namespace {

constexpr std::size_t kMaxQueuedCommands = 64;
constexpr std::size_t kMaxCommandTicks = 256;
constexpr float kMaxShotOriginError = 128.0f;
constexpr double kMaxRewindSeconds = 0.2;
constexpr float kMaxPlantDistance = 128.0f;
constexpr float kMaxDefuseDistance = 64.0f;

constexpr int kRiflePrice = 2700;
constexpr int kArmorPrice = 650;

[[nodiscard]] ClientSession* find_session_by_id(std::vector<ClientSession>& sessions,
                                                uint32_t player_id) {
    for (ClientSession& session : sessions) {
        if (session.player_id == player_id) {
            return &session;
        }
    }
    return nullptr;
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
      pistol_weapon_(make_default_pistol()), rifle_weapon_(make_default_rifle()),
      match_(config.match_config) {}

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
    created.endpoint = endpoint;
    created.last_seen = now;
    created.team = choose_team();
    const std::size_t spawn_index = created.team == game::Team::terrorists
                                        ? next_terrorist_spawn_++
                                        : next_counter_terrorist_spawn_++;
    const SpawnPoint spawn = spawn_for(config_, created.team, spawn_index);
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

    created.weapon_slot = WeaponSlot::pistol;
    created.has_rifle = false;
    pistol_weapon_.reset(created.pistol_state);
    rifle_weapon_.reset(created.rifle_state);
    sessions_.push_back(std::move(created));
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
        ClientSession* session = find_or_create_session(from, now);
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
        if (!hello.name.empty()) {
            session->name = hello.name.substr(0, 32);
            if (game::MatchPlayer* player = match_.find_player(session->player_id)) {
                player->name = session->name;
            }
        }
        net::ServerWelcome welcome;
        welcome.player_id = session->player_id;
        welcome.server_tick = server_tick_;
        welcome.server_time = server_time_;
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
        ClientSession* session = find_or_create_session(from, now);
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
        handle_input_command(*session, command, now);
        return {};
    }

    case net::PacketType::input_batch: {
        std::vector<net::InputCommand> commands;
        if (!net::deserialize_input_batch(data, commands)) {
            return {};
        }
        ClientSession* session = find_or_create_session(from, now);
        if (session == nullptr || !packet_allowed(*session)) {
            return {};
        }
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
        if (pong.sequence == session->pending_time_ping_sequence) {
            const double rtt = now - session->pending_time_ping_sent;
            if (rtt >= 0.0 && rtt <= 2.0) {
                session->rtt_seconds =
                    session->has_rtt ? session->rtt_seconds * 0.8 + rtt * 0.2 : rtt;
                session->has_rtt = true;
            }
            session->pending_time_ping_sequence = 0;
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
        handle_shot(*session, shot);
        return {};
    }

    case net::PacketType::buy_request: {
        net::BuyRequest request;
        if (!net::deserialize_buy_request(data, request)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr) {
            return {};
        }
        session->last_seen = now;
        handle_buy(*session, request);
        return {};
    }

    case net::PacketType::plant_request: {
        net::PlantRequest request;
        if (!net::deserialize_plant_request(data, request)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr) {
            return {};
        }
        session->last_seen = now;
        handle_plant(*session, request);
        return {};
    }

    case net::PacketType::defuse_request: {
        net::DefuseRequest request;
        if (!net::deserialize_defuse_request(data, request)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr) {
            return {};
        }
        session->last_seen = now;
        handle_defuse(*session, request);
        return {};
    }

    case net::PacketType::reload_request: {
        net::ReloadRequest request;
        if (!net::deserialize_reload_request(data, request)) {
            return {};
        }
        ClientSession* session = find_session(from);
        if (session == nullptr) {
            return {};
        }
        session->last_seen = now;
        handle_reload(*session, request);
        return {};
    }

    default:
        return {};
    }
}

Weapon& GameServer::active_weapon(ClientSession& session) {
    return session.weapon_slot == WeaponSlot::rifle ? rifle_weapon_ : pistol_weapon_;
}

const Weapon& GameServer::active_weapon(const ClientSession& session) const {
    return session.weapon_slot == WeaponSlot::rifle ? rifle_weapon_ : pistol_weapon_;
}

WeaponState& GameServer::active_weapon_state(ClientSession& session) {
    return session.weapon_slot == WeaponSlot::rifle ? session.rifle_state : session.pistol_state;
}

const WeaponState& GameServer::active_weapon_state(const ClientSession& session) const {
    return session.weapon_slot == WeaponSlot::rifle ? session.rifle_state : session.pistol_state;
}

void GameServer::handle_reload(ClientSession& session, const net::ReloadRequest& request) {
    (void)request;
    Weapon& weapon = active_weapon(session);
    if (!weapon.start_reload(active_weapon_state(session), server_time_)) {
        ++session.actions_rejected;
    }
}

void GameServer::handle_input_command(ClientSession& session, const net::InputCommand& command,
                                      double now) {
    (void)now;
    if (command.sequence <= session.last_processed_command) {
        ++session.commands_rejected;
        return;
    }
    if (!session.commands.empty() && command.sequence <= session.commands.back().sequence) {
        ++session.commands_rejected;
        return;
    }
    if (session.last_client_tick != 0 && command.client_tick + 1 < session.last_client_tick) {
        ++session.commands_rejected;
        return;
    }

    session.last_client_tick = std::max(session.last_client_tick, command.client_tick);
    session.commands.push_back(command);
    ++session.commands_received;

    while (session.commands.size() > kMaxQueuedCommands) {
        session.commands.pop_front();
        ++session.commands_rejected;
    }
}

void GameServer::handle_buy(ClientSession& session, const net::BuyRequest& request) {
    if (!is_in_buy_zone(config_, session.state.position, session.team)) {
        ++session.actions_rejected;
        return;
    }

    int cost = -1;
    if (request.item == 0) {
        cost = kRiflePrice;
    } else if (request.item == 1) {
        cost = kArmorPrice;
    }

    if (cost < 0 || !session.alive || !match_.try_buy(session.player_id, cost)) {
        ++session.actions_rejected;
        return;
    }

    if (request.item == 0) {
        session.has_rifle = true;
        session.weapon_slot = WeaponSlot::rifle;
        rifle_weapon_.reset(session.rifle_state);
    } else if (request.item == 1) {
        session.armor = 100.0f;
    }
    log::info("player {} bought item {} for ${}", session.player_id, request.item, cost);
}

void GameServer::handle_plant(ClientSession& session, const net::PlantRequest& request) {
    if (match_.phase() != game::RoundPhase::live || !session.alive ||
        session.team != game::Team::terrorists) {
        ++session.actions_rejected;
        return;
    }
    if (!is_on_bombsite(config_, request.position)) {
        ++session.actions_rejected;
        return;
    }
    if (length(request.position - session.state.position) > kMaxPlantDistance) {
        ++session.actions_rejected;
        return;
    }
    if (!match_.plant_bomb(session.player_id, request.position)) {
        ++session.actions_rejected;
        return;
    }
    log::info("player {} planted the bomb", session.player_id);
}

void GameServer::handle_defuse(ClientSession& session, const net::DefuseRequest& request) {
    (void)request;
    if (match_.phase() != game::RoundPhase::live || !session.alive ||
        session.team != game::Team::counter_terrorists || !match_.bomb().planted) {
        ++session.actions_rejected;
        return;
    }
    if (length(session.state.position - match_.bomb().position) > kMaxDefuseDistance) {
        ++session.actions_rejected;
        return;
    }
    if (!match_.defuse_bomb(session.player_id)) {
        ++session.actions_rejected;
        return;
    }
    log::info("player {} defused the bomb", session.player_id);
}

void GameServer::handle_shot(ClientSession& shooter, const net::ShotRequest& shot) {
    ++shooter.shots_received;
    if (match_.phase() != game::RoundPhase::live || !shooter.alive || shooter.health <= 0.0f) {
        ++shooter.shots_rejected;
        return;
    }

    const Vec3 direction = normalized(shot.direction);
    if (length_squared(direction) < kEpsilon) {
        ++shooter.shots_rejected;
        return;
    }

    MovementState shooter_state = shooter.state;
    if (const auto historical = history_.rewind(shooter.player_id, server_tick_)) {
        shooter_state = historical->state;
    }
    const Vec3 expected_origin =
        shooter_state.position + Vec3{0.0f, 0.0f, movement_.eye_height(shooter_state)};
    if (length(shot.origin - expected_origin) > kMaxShotOriginError) {
        ++shooter.shots_rejected;
        return;
    }

    Weapon& weapon = active_weapon(shooter);
    WeaponState& weapon_state = active_weapon_state(shooter);
    weapon.tick(weapon_state, server_time_);
    FireContext fire_context;
    fire_context.origin = shot.origin;
    fire_context.direction = direction;
    fire_context.horizontal_speed = length_2d(shooter_state.velocity);
    fire_context.grounded = shooter_state.grounded;
    fire_context.crouched = shooter_state.ducking > 0.5f;
    fire_context.rng_seed = shot.sequence;

    ShotEvent fired;
    if (!weapon.try_fire(weapon_state, server_time_, fire_context, fired)) {
        ++shooter.shots_rejected;
        return;
    }

    uint32_t rewind_tick = server_tick_;
    for (auto it = shooter.command_ticks.rbegin(); it != shooter.command_ticks.rend(); ++it) {
        if (it->first <= shot.client_tick) {
            rewind_tick = it->second;
            break;
        }
    }
    const double measured_rewind = shooter.has_rtt ? shooter.rtt_seconds + 0.05 : kMaxRewindSeconds;
    const double rewind_limit = std::clamp(measured_rewind, 0.05, kMaxRewindSeconds);
    const auto max_rewind_ticks =
        static_cast<uint32_t>(std::max(1.0, rewind_limit / config_.tick_seconds));
    const uint32_t min_tick = server_tick_ > max_rewind_ticks ? server_tick_ - max_rewind_ticks : 0;
    rewind_tick = std::clamp(rewind_tick, min_tick, server_tick_);

    CombatWorld world;
    world.walls = config_.combat_walls;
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
        target.alive = other.alive;
        target.hitboxes = make_player_hitboxes(target_state.position, target_state.ducking);
        world.targets.push_back(target);
    }

    ShotEvent event;
    event.origin = shot.origin;
    event.direction = direction;
    event.seed = shot.sequence;
    event.time = server_time_;

    const ResolvedShot result = resolve_shot(event, weapon.def(), world);
    if (!result.hit_target) {
        log::debug("player {} shot missed (rewind tick {})", shooter.player_id, rewind_tick);
        return;
    }

    if (ClientSession* target = find_session_by_id(sessions_, result.target_id)) {
        for (const CombatTarget& resolved_target : world.targets) {
            if (resolved_target.id == result.target_id) {
                target->health = resolved_target.health;
                target->armor = resolved_target.armor;
                target->alive = resolved_target.alive;
                break;
            }
        }
        if (!target->alive) {
            target->died_last_round = true;
            target->last_killer_id = shooter.player_id;
            match_.on_player_killed(shooter.player_id, target->player_id);
        }
        log::info("player {} hit player {} {} for {:.1f} (hp {:.0f}, rewind {})", shooter.player_id,
                  result.target_id, hit_group_name(result.group), result.damage, target->health,
                  rewind_tick);
    }
}

void GameServer::respawn_session(ClientSession& session) {
    const game::MatchPlayer* match_player = match_.find_player(session.player_id);
    if (match_player == nullptr) {
        return;
    }
    const bool pistol_round = match_.is_pistol_round();
    if (pistol_round || session.died_last_round || !session.has_rifle) {
        session.has_rifle = false;
        session.weapon_slot = WeaponSlot::pistol;
        pistol_weapon_.reset(session.pistol_state);
    } else {
        session.weapon_slot = WeaponSlot::rifle;
        rifle_weapon_.reset(session.rifle_state);
    }

    session.team = match_player->team;
    const std::size_t spawn_index = session.team == game::Team::terrorists
                                        ? next_terrorist_spawn_++
                                        : next_counter_terrorist_spawn_++;
    const SpawnPoint spawn = spawn_for(config_, session.team, spawn_index);
    session.state = MovementState{};
    session.state.position = spawn.position;
    session.state.grounded = true;
    session.last_yaw_degrees = spawn.yaw_degrees;
    session.health = 100.0f;
    if (pistol_round || session.died_last_round) {
        session.armor = 0.0f;
    }
    session.alive = true;
    session.died_last_round = false;
    session.last_killer_id = 0;
}

void GameServer::respawn_all() {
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

void GameServer::tick(double now) {
    match_.tick(config_.tick_seconds);
    const uint32_t round_number = static_cast<uint32_t>(match_.round_number());
    if (round_number != last_round_number_) {
        last_round_number_ = round_number;
        respawn_all();
    }

    ++server_tick_;

    for (auto it = sessions_.begin(); it != sessions_.end();) {
        ClientSession& session = *it;
        if (now - session.last_seen > config_.client_timeout_seconds) {
            log::info("Client timed out: {} (player {})", session.endpoint.to_string(),
                      session.player_id);
            history_.remove_player(session.player_id);
            match_.remove_player(session.player_id);
            it = sessions_.erase(it);
            continue;
        }

        sync_session_from_match(session);
        pistol_weapon_.tick(session.pistol_state, server_time_);
        rifle_weapon_.tick(session.rifle_state, server_time_);

        MovementInput input{};
        bool processed = false;
        if (!session.commands.empty()) {
            const net::InputCommand command = session.commands.front();
            session.commands.pop_front();
            if (command.sequence > session.last_processed_command) {
                session.last_processed_command = command.sequence;
                input = command.movement;
                session.last_input = input;
                session.has_last_input = true;
                session.last_yaw_degrees = command.yaw_degrees;
                session.command_ticks.emplace_back(command.client_tick, server_tick_);
                while (session.command_ticks.size() > kMaxCommandTicks) {
                    session.command_ticks.pop_front();
                }
                processed = true;
            }
        }
        if (!processed && session.has_last_input) {
            input = session.last_input;
        }

        const bool can_move =
            match_.phase() == game::RoundPhase::live && session.alive && session.health > 0.0f;
        if (!can_move) {
            input = MovementInput{};
        }

        if (session.alive) {
            CollisionWorld move_world = world_;
            for (const ClientSession& other : sessions_) {
                if (&other == &session || !other.alive) {
                    continue;
                }
                const Vec3 half = movement_.hull_half_extents(other.state);
                move_world.add_box(
                    {{other.state.position.x - half.x, other.state.position.y - half.y,
                      other.state.position.z},
                     {other.state.position.x + half.x, other.state.position.y + half.y,
                      other.state.position.z + half.z * 2.0f}});
            }

            const MovementState previous = session.state;
            const MovementStep step = movement_.step(session.state, input, move_world);
            session.state = step.state;

            const MovementValidationResult validation =
                validate_tick(previous, session.state, movement_.rules());
            if (!validation.ok) {
                session.state = previous;
                ++session.validation_failures;
                log::warn("Movement rejected for player {}: {}", session.player_id,
                          validation.reason);
            }
        }

        history_.record(session.player_id, server_tick_, session.state);
        ++it;
    }

    if (server_tick_ > config_.history_ticks) {
        history_.expire_before(server_tick_ - static_cast<uint32_t>(config_.history_ticks));
    }

    server_time_ += config_.tick_seconds;
}

net::WorldSnapshot GameServer::build_snapshot() const {
    net::WorldSnapshot snapshot;
    snapshot.server_time = server_time_;
    snapshot.server_tick = server_tick_;
    snapshot.round_phase = static_cast<uint8_t>(match_.phase());
    snapshot.round_end_reason = static_cast<uint8_t>(match_.end_reason());
    snapshot.round_number = static_cast<uint16_t>(match_.round_number());
    snapshot.score_terrorists = static_cast<int16_t>(match_.score(game::Team::terrorists));
    snapshot.score_counter_terrorists =
        static_cast<int16_t>(match_.score(game::Team::counter_terrorists));
    snapshot.phase_time_left = static_cast<float>(match_.phase_time_left());

    const game::BombState& bomb = match_.bomb();
    snapshot.bomb.planted = bomb.planted;
    snapshot.bomb.defused = bomb.defused;
    snapshot.bomb.exploded = bomb.exploded;
    snapshot.bomb.position = bomb.position;
    snapshot.bomb.timer = static_cast<float>(bomb.timer);
    snapshot.bomb.planter_id = bomb.planter_id;
    snapshot.bomb.defuser_id = bomb.defuser_id;

    snapshot.players.reserve(sessions_.size());
    for (const ClientSession& session : sessions_) {
        net::PlayerSnapshot player;
        player.player_id = session.player_id;
        player.position = session.state.position;
        player.velocity = session.state.velocity;
        player.health = session.health;
        player.armor = session.armor;
        player.ducking = session.state.ducking;
        player.grounded = session.state.grounded;
        player.jump_held = session.state.jump_held;
        player.team = static_cast<uint8_t>(session.team);
        player.alive = session.alive;
        const game::MatchPlayer* match_player = match_.find_player(session.player_id);
        if (match_player != nullptr) {
            player.money = match_player->money;
        }
        const WeaponState& weapon_state = active_weapon_state(session);
        player.weapon_slot = static_cast<uint8_t>(session.weapon_slot);
        player.ammo = static_cast<uint16_t>(std::max(0, weapon_state.ammo_in_mag));
        player.reserve = static_cast<uint16_t>(std::max(0, weapon_state.reserve_ammo));
        player.reloading = weapon_state.reloading;
        player.last_processed_command = session.last_processed_command;
        player.yaw_degrees = session.last_yaw_degrees;
        player.name = session.name;
        player.kills = match_player != nullptr ? match_player->kills : 0;
        player.deaths = match_player != nullptr ? match_player->deaths : 0;
        player.ping_ms =
            session.has_rtt
                ? static_cast<uint16_t>(std::clamp(session.rtt_seconds * 1000.0, 0.0, 65535.0))
                : 0;
        player.last_killer_id = session.last_killer_id;
        snapshot.players.push_back(player);
    }
    return snapshot;
}

std::vector<ServerMessage> GameServer::build_time_sync_packets(double now) {
    std::vector<ServerMessage> packets;
    for (ClientSession& session : sessions_) {
        if (now < session.next_time_ping_time) {
            continue;
        }
        net::TimePing ping;
        ping.sequence = session.next_time_ping_sequence++;
        ping.client_time = now;
        session.pending_time_ping_sequence = ping.sequence;
        session.pending_time_ping_sent = now;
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

    const std::vector<uint8_t> serialized = net::serialize_snapshot(build_snapshot());
    packets.reserve(sessions_.size());
    for (const ClientSession& session : sessions_) {
        packets.emplace_back(session.endpoint, serialized);
    }
    return packets;
}

} // namespace ose::server
