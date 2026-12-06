#include "server/simulation/game_server.h"

#include "engine/core/log.h"
#include "engine/movement/movement_validation.h"
#include "engine/weapons/combat.h"
#include "engine/weapons/scope.h"
#include "engine/weapons/weapon_catalog.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <utility>

namespace ose::server {
namespace {

constexpr std::size_t kMaxQueuedCommands = 64;
constexpr std::size_t kTargetQueuedCommands = 2;
constexpr int kMaxCommandCredit = 16; // 0.125 s at 128 Hz of catch-up after a stall
constexpr std::size_t kMaxCommandTicks = 256;
// The bullet always starts at the server's eye position. The client's reported origin is only a
// tamper check: honest clients predict the same position (errors are a few units at most).
constexpr float kMaxShotOriginError = 64.0f;
constexpr std::size_t kMaxPendingActions = 32;
constexpr uint32_t kMaxShotLeadTicks = 16; // shot tick ahead of the newest input received
constexpr uint32_t kMaxShotAgeTicks = 256; // shot tick behind the newest simulated input
constexpr uint32_t kPendingTimeoutTicks = 256;
// Direction must be a unit-ish vector no steeper than the 89 degree pitch clamp.
constexpr float kMaxShotDirectionZ = 0.99985f; // sin(89.0 deg) rounded up
constexpr double kMaxRewindSeconds = 0.2;
constexpr float kMaxPlantDistance = 128.0f;
constexpr float kMaxDefuseDistance = 64.0f;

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
      match_(config.match_config) {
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

    give_default_loadout(created);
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
        // New clients must echo a cookie sent to their address before they get a slot.
        if (find_session(from) == nullptr && !valid_cookie(from, hello.cookie, now)) {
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
            session->name = hello.name.substr(0, 10);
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
        ++session->shots_received;
        // Replays and impossible ticks are rejected on arrival; everything else is decided when
        // the shot's input tick is simulated (process_actions).
        const bool replay = shot.sequence <= session->last_shot_sequence;
        const bool too_new = shot.client_tick > session->last_client_tick + kMaxShotLeadTicks;
        const bool too_old =
            shot.client_tick + kMaxShotAgeTicks < session->last_processed_client_tick;
        if (replay || too_new || too_old) {
            ++session->shots_rejected;
            return {};
        }
        session->last_shot_sequence = shot.sequence;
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
        // Same arrival rules as shots: no replays, no ticks far ahead or long gone.
        const bool replay = request.sequence <= session->last_throw_sequence;
        const bool too_new = request.client_tick > session->last_client_tick + kMaxShotLeadTicks;
        const bool too_old =
            request.client_tick + kMaxShotAgeTicks < session->last_processed_client_tick;
        if (replay || too_new || too_old) {
            ++session->throws_rejected;
            return {};
        }
        session->last_throw_sequence = request.sequence;
        PendingAction action;
        action.kind = PendingAction::Kind::throw_grenade;
        action.throw_request = request;
        if (!queue_action(*session, action)) {
            ++session->throws_rejected;
        }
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
        PendingAction action;
        action.kind = PendingAction::Kind::drop;
        if (!queue_action(*session, action)) {
            ++session->actions_rejected;
        }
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
        PendingAction action;
        action.kind = PendingAction::Kind::reload;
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
        PendingAction action;
        action.kind = PendingAction::Kind::select;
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
    if (slot == WeaponSlot::melee || !is_valid_weapon(id)) {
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
        for (const WeaponSlot next :
             {WeaponSlot::primary, WeaponSlot::secondary, WeaponSlot::melee}) {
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
    session.loadout = {kNoWeapon, kNoWeapon, kNoWeapon};
    session.grenades = {};
    give_weapon(session, default_melee(static_cast<uint8_t>(session.team)), false);
    give_weapon(session, default_pistol(static_cast<uint8_t>(session.team)), true);
}

void GameServer::handle_select_weapon(ClientSession& session,
                                      const net::SelectWeaponRequest& request) {
    const auto slot = static_cast<WeaponSlot>(request.slot);
    if (request.slot > 2 || session.weapon_in(slot) == kNoWeapon) {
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
    for (auto it = session.command_ticks.rbegin(); it != session.command_ticks.rend(); ++it) {
        if (it->first <= client_tick) {
            return it->second;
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
            action_tick > session.last_processed_client_tick) {
            if (server_tick_ - action.received_tick <= kPendingTimeoutTicks) {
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
            handle_reload(session, {});
            break;
        case PendingAction::Kind::select:
            handle_select_weapon(session, {0, action.slot});
            break;
        case PendingAction::Kind::drop:
            if (session.alive && session.active_slot != WeaponSlot::melee) {
                drop_weapon(session, session.active_slot);
                reset_scope(session);
            } else {
                ++session.actions_rejected;
            }
            break;
        }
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

    const auto team = static_cast<uint8_t>(session.team);
    int cost = -1;
    const bool grenade = request.item >= net::kBuyGrenadeFirst &&
                         request.item < net::kBuyGrenadeFirst + net::kGrenadeTypes;
    const std::size_t grenade_type = grenade ? request.item - net::kBuyGrenadeFirst : 0;
    if (request.item == net::kBuyBodyArmor) {
        cost = session.armor >= 100.0f ? -1 : net::kBodyArmorPrice;
    } else if (grenade) {
        cost = session.grenades[grenade_type] >= kGrenadeLimit[grenade_type]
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
    } else if (grenade) {
        ++session.grenades[grenade_type];
    } else {
        give_weapon(session, request.item, true);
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
    if (match_.phase() != game::RoundPhase::live || !shooter.alive || shooter.health <= 0.0f ||
        server_time_ < shooter.next_attack_time) {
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
    fire_context.scoped = false;
    for (auto it = shooter.scope_history.rbegin(); it != shooter.scope_history.rend(); ++it) {
        if (it->client_tick <= shot.client_tick) {
            const bool fresh_scope =
                !shooter.has_scoped_shot || it->start_tick > shooter.last_scoped_shot_tick;
            fire_context.scoped =
                fresh_scope &&
                scope_settled(it->scoped, it->start_tick, shot.client_tick, config_.tick_seconds);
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
    const uint32_t min_tick = server_tick_ > max_rewind_ticks ? server_tick_ - max_rewind_ticks : 0;
    rewind_tick = std::clamp(rewind_tick, min_tick, server_tick_);

    CombatWorld world;
    world.shared_walls = &config_.combat_walls;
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

    // Resolve along the server-computed direction so authoritative spread and recoil
    // apply; the client only supplies its view direction.
    // Every pellet (one for most weapons) is resolved along the server-computed
    // spread/recoil-adjusted direction; the client only supplies its view direction.
    // Damage accumulates in `world`, so a shotgun blast sums all pellet hits.
    for (const Vec3& pellet_direction : weapon.pellet_directions(fired)) {
        ShotEvent event;
        event.origin = eye;
        event.direction = pellet_direction;
        event.seed = fired.seed;
        event.time = server_time_;
        const ResolvedShot result = resolve_shot(event, weapon.def(), world);
        if (result.hit_target) {
            log::info("player {} hit player {} {} for {:.1f} (rewind {})", shooter.player_id,
                      result.target_id, hit_group_name(result.group), result.damage, rewind_tick);
        }
    }

    for (const CombatTarget& resolved_target : world.targets) {
        ClientSession* target = find_session_by_id(sessions_, resolved_target.id);
        if (target == nullptr || !target->alive) {
            continue;
        }
        target->health = resolved_target.health;
        target->armor = resolved_target.armor;
        target->alive = resolved_target.alive;
        if (!target->alive) {
            kill_session(*target, shooter.player_id, weapon.def().kill_reward);
        }
    }
}

void GameServer::kill_session(ClientSession& victim, uint32_t killer_id, int kill_reward) {
    victim.alive = false;
    victim.health = 0.0f;
    // The body drops its gun: the held one, else the best it carries. Grenades are lost.
    drop_weapon(victim, victim.active_slot != WeaponSlot::melee ? victim.active_slot
                        : victim.weapon_in(WeaponSlot::primary) != kNoWeapon
                            ? WeaponSlot::primary
                            : WeaponSlot::secondary);
    victim.grenades = {};
    victim.died_last_round = true;
    reset_scope(victim);
    victim.last_killer_id = killer_id;
    match_.on_player_killed(killer_id, victim.player_id, kill_reward);
}

void GameServer::handle_throw(ClientSession& thrower, const net::ThrowRequest& request) {
    const std::size_t type = request.grenade; // < kGrenadeTypes (deserializer)
    const float direction_length = length(request.direction);
    if (match_.phase() != game::RoundPhase::live || !thrower.alive || thrower.grenades[type] == 0 ||
        server_time_ < thrower.next_throw_time ||
        !(direction_length > 0.5f && direction_length < 2.0f) ||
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
    for (ServerGrenade& live : grenades_) {
        if (live.detonated_at < 0.0 && step_grenade(live.grenade, dt, world_)) {
            live.detonated_at = server_time_;
            detonate(live);
        }
    }
    std::erase_if(grenades_, [this](const ServerGrenade& live) {
        if (live.detonated_at < 0.0) {
            return false;
        }
        const double shown =
            live.grenade.type == GrenadeType::smoke ? kSmokeDuration : kExplosionShownSeconds;
        return server_time_ - live.detonated_at >= shown;
    });
}

void GameServer::detonate(const ServerGrenade& live) {
    const Vec3 origin = live.grenade.position + Vec3{0.0f, 0.0f, 4.0f};
    for (ClientSession& session : sessions_) {
        if (!session.alive) {
            continue;
        }
        if (live.grenade.type == GrenadeType::he) {
            const Vec3 body = session.state.position + Vec3{0.0f, 0.0f, 36.0f};
            const float damage_raw = he_damage(length(body - origin));
            if (damage_raw <= 0.0f || segment_blocked(origin, body, config_.combat_walls)) {
                continue;
            }
            float damage = damage_raw;
            if (session.armor > 0.0f) { // same armour rule as bullets with no penetration
                const float absorbed = damage * 0.5f;
                damage -= absorbed;
                session.armor = std::max(0.0f, session.armor - absorbed * 0.5f);
            }
            session.health -= damage;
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
            const float strength = flash_strength(
                eye, forward, origin, !segment_blocked(origin, eye, config_.combat_walls));
            if (strength > 0.02f) {
                ++session.flash_serial;
                session.flash_amount = static_cast<uint8_t>(std::lround(strength * 255.0f));
            }
        }
    }
}

void GameServer::respawn_session(ClientSession& session) {
    const game::MatchPlayer* match_player = match_.find_player(session.player_id);
    if (match_player == nullptr) {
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
    session.actions.clear();
    session.scope_history.clear();
    reset_scope(session);
    session.last_killer_id = 0;
}

void GameServer::respawn_all() {
    grenades_.clear();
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
        dropped_.clear();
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
        for (std::size_t i = 0; i < session.loadout.size(); ++i) {
            if (is_valid_weapon(session.loadout[i])) {
                weapons_[session.loadout[i]].tick(session.weapon_states[i], server_time_);
            }
        }

        // One input per tick, plus one extra while a backlog stands and credit allows, so a burst
        // after a late packet drains instead of becoming a permanent input delay.
        session.command_credit = std::min(session.command_credit + 1, kMaxCommandCredit);
        const int runs =
            session.commands.size() > kTargetQueuedCommands && session.command_credit >= 2 ? 2 : 1;
        for (int run = 0; run < runs; ++run) {
            MovementInput input{};
            bool processed = false;
            if (!session.commands.empty()) {
                const net::InputCommand command = session.commands.front();
                session.commands.pop_front();
                if (command.sequence > session.last_processed_command) {
                    session.last_processed_command = command.sequence;
                    input = command.movement;
                    input.max_speed =
                        weapon_def(session.active_weapon_id()).move_speed; // never the client's
                    session.last_input = input;
                    session.has_last_input = true;
                    session.last_yaw_degrees = command.yaw_degrees;
                    session.last_pitch_degrees = command.pitch_degrees;
                    session.last_processed_client_tick = command.client_tick;
                    apply_zoom_input(session, command);
                    session.scope_history.push_back(
                        {command.client_tick, session.scoped, session.scope_start_client_tick});
                    while (session.scope_history.size() > kMaxCommandTicks) {
                        session.scope_history.pop_front();
                    }
                    session.command_credit = std::max(session.command_credit - 1, 0);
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

                const MovementValidationResult validation =
                    validate_tick(previous, session.state, movement_.rules());
                if (!validation.ok) {
                    session.state = previous;
                    ++session.validation_failures;
                    log::warn("Movement rejected for player {}: {}", session.player_id,
                              validation.reason);
                }
            }
        }

        history_.record(session.player_id, server_tick_, session.state);
        ++it;
    }

    // Weapon actions run after every player has moved and been recorded this tick, so a shot sees
    // the same world state the history (and lag compensation) holds.
    for (ClientSession& session : sessions_) {
        process_actions(session);
    }
    tick_grenades();

    if (server_tick_ > config_.history_ticks) {
        history_.expire_before(server_tick_ - static_cast<uint32_t>(config_.history_ticks));
    }

    tick_dropped_weapons();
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
    for (const DroppedWeapon& d : dropped_.items()) {
        snapshot.dropped.push_back({d.serial,
                                    static_cast<uint8_t>(d.weapon),
                                    {d.position[0], d.position[1], d.position[2]},
                                    d.yaw_degrees});
    }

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
        player.active_weapon = session.active_weapon_id();
        player.primary_weapon = session.weapon_in(WeaponSlot::primary);
        player.secondary_weapon = session.weapon_in(WeaponSlot::secondary);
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
        snapshot.players.push_back(player);
    }
    for (const ServerGrenade& live : grenades_) {
        net::GrenadeSnapshot g;
        g.id = live.id;
        g.type = static_cast<uint8_t>(live.grenade.type);
        g.state = live.detonated_at < 0.0                   ? net::GrenadeState::flying
                  : live.grenade.type == GrenadeType::smoke ? net::GrenadeState::smoking
                                                            : net::GrenadeState::exploded;
        g.position = live.grenade.position;
        g.thrower_id = live.thrower_id;
        snapshot.grenades.push_back(g);
    }
    return snapshot;
}

net::WorldSnapshot GameServer::build_snapshot_for(game::Team viewer) const {
    net::WorldSnapshot snapshot = build_snapshot();
    for (net::PlayerSnapshot& player : snapshot.players) {
        if (player.team != static_cast<uint8_t>(viewer)) {
            player.money = net::kMoneyHidden;
            player.grenades = {}; // the other team's utility is not revealed
        }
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

    // One serialized snapshot per team (none / attackers / defenders), built on first use.
    std::array<std::vector<uint8_t>, 3> per_team;
    packets.reserve(sessions_.size());
    for (const ClientSession& session : sessions_) {
        const auto team = static_cast<std::size_t>(session.team);
        std::vector<uint8_t>& serialized = per_team[team < per_team.size() ? team : 0];
        if (serialized.empty()) {
            serialized = net::serialize_snapshot(build_snapshot_for(session.team));
        }
        packets.emplace_back(session.endpoint, serialized);
    }
    return packets;
}

} // namespace ose::server
