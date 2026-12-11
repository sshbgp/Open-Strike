#include "engine/networking/udp_socket.h"
#include "server/simulation/game_server.h"
#include "server/simulation/listen_server.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <new>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <malloc.h>
#endif

namespace allocation_probe {
std::atomic<bool> enabled = false;
std::atomic<std::size_t> allocations = 0;

void record() {
    if (enabled.load(std::memory_order_relaxed)) {
        allocations.fetch_add(1, std::memory_order_relaxed);
    }
}

void* allocate(std::size_t size) {
    if (void* memory = std::malloc(size == 0 ? 1 : size)) {
        record();
        return memory;
    }
    throw std::bad_alloc{};
}

void* allocate_aligned(std::size_t size, std::size_t alignment) {
#if defined(_WIN32)
    void* memory = _aligned_malloc(size == 0 ? 1 : size, alignment);
#else
    void* memory = nullptr;
    if (posix_memalign(&memory, alignment, size == 0 ? alignment : size) != 0) {
        memory = nullptr;
    }
#endif
    if (memory != nullptr) {
        record();
        return memory;
    }
    throw std::bad_alloc{};
}

void deallocate_aligned(void* memory) noexcept {
#if defined(_WIN32)
    _aligned_free(memory);
#else
    std::free(memory);
#endif
}
} // namespace allocation_probe

void* operator new(std::size_t size) {
    return allocation_probe::allocate(size);
}
void* operator new[](std::size_t size) {
    return allocation_probe::allocate(size);
}
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    if (void* memory = std::malloc(size == 0 ? 1 : size)) {
        allocation_probe::record();
        return memory;
    }
    return nullptr;
}
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
    if (void* memory = std::malloc(size == 0 ? 1 : size)) {
        allocation_probe::record();
        return memory;
    }
    return nullptr;
}
void operator delete(void* memory) noexcept {
    std::free(memory);
}
void operator delete[](void* memory) noexcept {
    std::free(memory);
}
void operator delete(void* memory, std::size_t) noexcept {
    std::free(memory);
}
void operator delete[](void* memory, std::size_t) noexcept {
    std::free(memory);
}
void* operator new(std::size_t size, std::align_val_t alignment) {
    return allocation_probe::allocate_aligned(size, static_cast<std::size_t>(alignment));
}
void* operator new[](std::size_t size, std::align_val_t alignment) {
    return allocation_probe::allocate_aligned(size, static_cast<std::size_t>(alignment));
}
void operator delete(void* memory, std::align_val_t) noexcept {
    allocation_probe::deallocate_aligned(memory);
}
void operator delete[](void* memory, std::align_val_t) noexcept {
    allocation_probe::deallocate_aligned(memory);
}
void operator delete(void* memory, std::size_t, std::align_val_t) noexcept {
    allocation_probe::deallocate_aligned(memory);
}
void operator delete[](void* memory, std::size_t, std::align_val_t) noexcept {
    allocation_probe::deallocate_aligned(memory);
}

namespace {

using namespace ose;
using namespace ose::server;
using namespace ose::net;

[[nodiscard]] MovementRules test_rules() {
    MovementRules rules;
    rules.fixed_dt = 1.0f / 128.0f;
    return rules;
}

[[nodiscard]] GameServerConfig test_config(uint32_t max_clients = 2) {
    GameServerConfig config;
    config.max_clients = max_clients;
    config.tick_seconds = 1.0 / 128.0;
    config.client_timeout_seconds = 10.0;
    config.history_ticks = 256;

    config.terrorist_spawn = {0.0f, 0.0f, 0.0f};
    config.counter_terrorist_spawn = {50.0f, 0.0f, 0.0f};
    config.bombsite = {{-100.0f, -100.0f, 0.0f}, {100.0f, 100.0f, 72.0f}};

    config.match_config.freeze_time = 0.0;
    config.match_config.round_time = 1000.0;
    config.match_config.bomb_timer = 40.0;
    config.match_config.round_end_delay = 1000.0;
    config.match_config.halftime_delay = 1000.0;
    config.match_config.buy_time = 1000.0;
    config.match_config.max_rounds = 24;
    config.match_config.plant_time = config.tick_seconds; // one still use-tick plants
    config.match_config.defuse_time = config.tick_seconds;
    config.match_config.defuse_time_kit = config.tick_seconds;
    return config;
}

[[nodiscard]] InputCommand input_command(uint32_t sequence, uint32_t client_tick,
                                         Vec3 wish_dir = {1.0f, 0.0f, 0.0f}) {
    InputCommand cmd;
    cmd.sequence = sequence;
    cmd.client_tick = client_tick;
    cmd.movement.wish_dir = wish_dir;
    return cmd;
}

[[nodiscard]] const WeaponState& primary_state(const GameServer& game) {
    return game.sessions().front().weapon_states[static_cast<std::size_t>(WeaponSlot::primary)];
}

[[nodiscard]] const ClientSession* session_by_id(const GameServer& game, uint32_t player_id) {
    for (const ClientSession& session : game.sessions()) {
        if (session.player_id == player_id) {
            return &session;
        }
    }
    return nullptr;
}

void deliver(GameServer& game, const Endpoint& from, std::vector<uint8_t> data, double now) {
    uint64_t generation = 0;
    for (const ClientSession& session : game.sessions()) {
        if (session.endpoint == from) {
            generation = session.session_generation;
            break;
        }
    }
    const auto type = peek_packet_type(data);
    if (type.has_value()) {
        switch (*type) {
        case PacketType::buy_request: {
            BuyRequest value;
            if (deserialize_buy_request(data, value)) {
                value.session_generation = generation;
                data = serialize_buy_request(value);
            }
            break;
        }
        case PacketType::plant_request: {
            PlantRequest value;
            if (deserialize_plant_request(data, value)) {
                value.session_generation = generation;
                data = serialize_plant_request(value);
            }
            break;
        }
        case PacketType::defuse_request: {
            DefuseRequest value;
            if (deserialize_defuse_request(data, value)) {
                value.session_generation = generation;
                data = serialize_defuse_request(value);
            }
            break;
        }
        case PacketType::drop_request: {
            DropRequest value;
            if (deserialize_drop_request(data, value)) {
                value.session_generation = generation;
                data = serialize_drop_request(value);
            }
            break;
        }
        case PacketType::team_request: {
            TeamRequest value;
            if (deserialize_team_request(data, value)) {
                value.session_generation = generation;
                data = serialize_team_request(value);
            }
            break;
        }
        case PacketType::disconnect: {
            DisconnectRequest value;
            if (deserialize_disconnect(data, value)) {
                value.session_generation = generation;
                data = serialize_disconnect(value);
            }
            break;
        }
        case PacketType::reload_request: {
            ReloadRequest value;
            if (deserialize_reload_request(data, value)) {
                value.session_generation = generation;
                data = serialize_reload_request(value);
            }
            break;
        }
        case PacketType::select_weapon: {
            SelectWeaponRequest value;
            if (deserialize_select_weapon(data, value)) {
                value.session_generation = generation;
                data = serialize_select_weapon(value);
            }
            break;
        }
        case PacketType::shot_request: {
            ShotRequest value;
            if (deserialize_shot_request(data, value)) {
                value.session_generation = generation;
                data = serialize_shot_request(value);
            }
            break;
        }
        case PacketType::throw_grenade: {
            ThrowRequest value;
            if (deserialize_throw_request(data, value)) {
                value.session_generation = generation;
                data = serialize_throw_request(value);
            }
            break;
        }
        default:
            break;
        }
    }
    (void)game.handle_packet(from, data, now);
}

// Like a real client: the input for `tick` is simulated before a shot on that tick is resolved.
void hold_use(GameServer& game, const Endpoint& from, uint32_t tick, Vec3 wish = {}) {
    InputCommand cmd = input_command(tick, tick, wish);
    cmd.use = true;
    deliver(game, from, serialize_input_command(cmd), 0.0);
    game.tick(0.0);
}

void send_still_input(GameServer& game, const Endpoint& from, uint32_t tick) {
    InputCommand cmd;
    cmd.sequence = tick;
    cmd.client_tick = tick;
    (void)game.handle_packet(from, serialize_input_command(cmd), 0.0);
    game.tick(0.0);
}

[[nodiscard]] ServerWelcome welcome_from(const std::vector<ServerMessage>& messages) {
    ServerWelcome welcome;
    if (!messages.empty()) {
        (void)deserialize_server_welcome(messages.front().data, welcome);
    }
    return welcome;
}

// Full handshake: hello -> challenge -> hello with the cookie. Returns the final reply.
[[nodiscard]] std::vector<ServerMessage> connect(GameServer& game, const Endpoint& from,
                                                 double now) {
    auto reply = game.handle_packet(from, serialize_client_hello({}), now);
    ServerChallenge challenge;
    if (reply.size() == 1 && deserialize_server_challenge(reply.front().data, challenge)) {
        ClientHello hello;
        hello.cookie = challenge.cookie;
        reply = game.handle_packet(from, serialize_client_hello(hello), now);
    }
    return reply;
}

} // namespace

// Idles the server past the slowest weapon draw (spawn pistol or a just-bought gun).
static void wait_for_draw(GameServer& game) {
    for (int i = 0; i < 168; ++i) {
        game.tick(0.0);
    }
}

TEST(GameServer, IndependentActionReplayClassesDoNotBlock) {
    GameServer game{test_config(1), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 6209};
    (void)connect(game, endpoint, 0.0);
    const uint64_t generation = game.sessions().front().session_generation;

    BuyRequest economy{100, kBuyBodyArmor, generation};
    SelectWeaponRequest weapon{100, 2, generation};
    (void)game.handle_packet(endpoint, serialize_select_weapon(weapon), 0.0);
    (void)game.handle_packet(endpoint, serialize_buy_request(economy), 0.0);

    EXPECT_FLOAT_EQ(game.sessions().front().armor, 100.0f);
}

TEST(GameServer, ActionSessionGenerationMismatchAndReconnectFreshState) {
    GameServer game{test_config(1), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 6210};
    (void)connect(game, endpoint, 0.0);
    ASSERT_EQ(game.client_count(), 1u);
    const uint64_t old_generation = game.sessions().front().session_generation;

    BuyRequest mismatch{1, kBuyBodyArmor, old_generation ^ 1u};
    (void)game.handle_packet(endpoint, serialize_buy_request(mismatch), 0.0);
    EXPECT_FLOAT_EQ(game.sessions().front().armor, 0.0f);

    deliver(game, endpoint, serialize_disconnect({1}), 0.0);
    EXPECT_EQ(game.client_count(), 0u);

    (void)connect(game, endpoint, 0.0);
    ASSERT_EQ(game.client_count(), 1u);
    const uint64_t new_generation = game.sessions().front().session_generation;
    EXPECT_NE(new_generation, old_generation);

    DisconnectRequest old_disconnect{2, old_generation};
    (void)game.handle_packet(endpoint, serialize_disconnect(old_disconnect), 0.0);
    EXPECT_EQ(game.client_count(), 1u);

    BuyRequest old_session_buy{1, kBuyBodyArmor, old_generation};
    (void)game.handle_packet(endpoint, serialize_buy_request(old_session_buy), 0.0);
    EXPECT_FLOAT_EQ(game.sessions().front().armor, 0.0f);

    BuyRequest valid{1, kBuyBodyArmor, new_generation};
    (void)game.handle_packet(endpoint, serialize_buy_request(valid), 0.0);
    EXPECT_FLOAT_EQ(game.sessions().front().armor, 100.0f);
}

TEST(GameServer, RejectsUnsafeNamesAndAcceptsEmptyNameFallback) {
    GameServer game{test_config(), test_rules(), CollisionWorld{}};
    const Endpoint invalid_endpoint{"127.0.0.1", 5008};
    const Endpoint valid_endpoint{"127.0.0.1", 5009};

    auto challenge = game.handle_packet(invalid_endpoint, serialize_client_hello({}), 0.0);
    ASSERT_EQ(challenge.size(), 1u);
    ServerChallenge cookie;
    ASSERT_TRUE(deserialize_server_challenge(challenge.front().data, cookie));

    ClientHello invalid;
    invalid.cookie = cookie.cookie;
    invalid.name = "bad\nname";
    EXPECT_TRUE(game.handle_packet(invalid_endpoint, serialize_client_hello(invalid), 0.0).empty());
    EXPECT_EQ(game.client_count(), 0u);

    challenge = game.handle_packet(valid_endpoint, serialize_client_hello({}), 0.0);
    ASSERT_EQ(challenge.size(), 1u);
    ASSERT_TRUE(deserialize_server_challenge(challenge.front().data, cookie));
    ClientHello empty;
    empty.cookie = cookie.cookie;
    auto welcome = game.handle_packet(valid_endpoint, serialize_client_hello(empty), 0.0);
    ASSERT_EQ(welcome.size(), 1u);
    ASSERT_EQ(game.client_count(), 1u);
    EXPECT_EQ(game.sessions().front().name, "Player");
}

TEST(GameServer, HandshakeAssignsStablePlayerId) {
    GameServer game{test_config(), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 5000};

    const auto first = connect(game, endpoint, 0.0);
    ASSERT_EQ(first.size(), 1u);
    const ServerWelcome a = welcome_from(first);
    EXPECT_EQ(a.player_id, 1u);

    const auto second = connect(game, endpoint, 0.0);
    ASSERT_EQ(second.size(), 1u);
    const ServerWelcome b = welcome_from(second);
    EXPECT_EQ(b.player_id, 1u);
    EXPECT_EQ(game.client_count(), 1u);
}

TEST(GameServer, AssignsPlayersAndBuildsSnapshots) {
    GameServer game{test_config(), test_rules(), CollisionWorld{}};
    const Endpoint a{"127.0.0.1", 5001};
    const Endpoint b{"127.0.0.1", 5002};
    const Endpoint c{"127.0.0.1", 5003};

    EXPECT_EQ(welcome_from(connect(game, a, 0.0)).player_id, 1u);
    EXPECT_EQ(welcome_from(connect(game, b, 0.0)).player_id, 2u);
    EXPECT_TRUE(connect(game, c, 0.0).empty());
    EXPECT_EQ(game.client_count(), 2u);

    deliver(game, a, serialize_input_command(input_command(1, 1)), 0.0);
    deliver(game, b, serialize_input_command(input_command(1, 1)), 0.0);

    game.tick(0.0);
    const WorldSnapshot snapshot = game.build_snapshot();
    ASSERT_EQ(snapshot.players.size(), 2u);
    EXPECT_EQ(snapshot.players[0].player_id, 1u);
    EXPECT_EQ(snapshot.players[1].player_id, 2u);
    EXPECT_EQ(snapshot.players[0].last_processed_command, 1u);
    EXPECT_GT(snapshot.players[0].position.x, 0.0f);
    EXPECT_GT(snapshot.players[1].position.x, 0.0f);
    EXPECT_FLOAT_EQ(snapshot.players[0].health, 100.0f);

    EXPECT_EQ(game.build_snapshot_packets().size(), 2u);
    const auto packet_views = game.build_snapshot_packet_views();
    ASSERT_EQ(packet_views.size(), 2u);
    WorldSnapshot recipient_snapshot;
    ASSERT_TRUE(deserialize_snapshot(packet_views.front().data, recipient_snapshot));
    const auto visible_enemy =
        std::find_if(recipient_snapshot.players.begin(), recipient_snapshot.players.end(),
                     [](const PlayerSnapshot& player) { return player.player_id == 2; });
    ASSERT_NE(visible_enemy, recipient_snapshot.players.end());
    EXPECT_TRUE(visible_enemy->position_known);
    EXPECT_EQ(game.history().size(), 2u);

    const auto rewound = game.history().rewind(1, 1);
    ASSERT_TRUE(rewound.has_value());
    EXPECT_FLOAT_EQ(rewound->state.position.x, snapshot.players[0].position.x);
}

TEST(GameServer, OccludedEnemySnapshotKeepsOnlyQuantizedAudibleState) {
    GameServerConfig config = test_config(2);
    config.terrorist_spawn = {-200.0f, 0.0f, 0.0f};
    config.counter_terrorist_spawn = {200.0f, 0.0f, 0.0f};
    config.combat_walls.push_back({{{-16.0f, -100.0f, 0.0f}, {16.0f, 100.0f, 128.0f}}, {}, 1.0f});
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint a{"127.0.0.1", 5004};
    const Endpoint b{"127.0.0.1", 5005};
    (void)connect(game, a, 0.0);
    (void)connect(game, b, 0.0);

    const auto packets = game.build_snapshot_packet_views();
    ASSERT_EQ(packets.size(), 2u);
    WorldSnapshot snapshot;
    ASSERT_TRUE(deserialize_snapshot(packets[0].data, snapshot));
    const auto enemy =
        std::find_if(snapshot.players.begin(), snapshot.players.end(),
                     [](const PlayerSnapshot& player) { return player.player_id == 2; });
    ASSERT_NE(enemy, snapshot.players.end());
    EXPECT_FALSE(enemy->position_known);
    EXPECT_TRUE(enemy->audible);
    EXPECT_NE(enemy->position.x, 200.0f);
    EXPECT_EQ(enemy->position.x / 128.0f, std::round(enemy->position.x / 128.0f));
    EXPECT_FLOAT_EQ(enemy->health, 0.0f);
    EXPECT_EQ(enemy->primary_weapon, 0xFF);
    EXPECT_EQ(enemy->money, kMoneyHidden);
}

TEST(GameServer, OccludedEnemyBeyondAudioRangeHasNoPositionOrWeaponData) {
    GameServerConfig config = test_config(2);
    config.terrorist_spawn = {0.0f, 0.0f, 0.0f};
    config.counter_terrorist_spawn = {6000.0f, 0.0f, 0.0f};
    config.combat_walls.push_back(
        {{{2900.0f, -100.0f, 0.0f}, {3100.0f, 100.0f, 128.0f}}, {}, 1.0f});
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint a{"127.0.0.1", 5006};
    const Endpoint b{"127.0.0.1", 5007};
    (void)connect(game, a, 0.0);
    (void)connect(game, b, 0.0);

    const auto packets = game.build_snapshot_packet_views();
    ASSERT_EQ(packets.size(), 2u);
    WorldSnapshot snapshot;
    ASSERT_TRUE(deserialize_snapshot(packets[0].data, snapshot));
    const auto enemy =
        std::find_if(snapshot.players.begin(), snapshot.players.end(),
                     [](const PlayerSnapshot& player) { return player.player_id == 2; });
    ASSERT_NE(enemy, snapshot.players.end());
    EXPECT_FALSE(enemy->position_known);
    EXPECT_FALSE(enemy->audible);
    EXPECT_FLOAT_EQ(enemy->position.x, 0.0f);
    EXPECT_EQ(enemy->active_weapon, 0xFF);
    EXPECT_EQ(enemy->ammo, 0);
}

TEST(GameServer, WarmTickActionsAndSnapshotViewsDoNotAllocate) {
    GameServerConfig config = test_config(3);
    config.match_config.starting_money = 16000;
    config.counter_terrorist_spawns = {
        {{50.0f, 0.0f, 0.0f}, 0.0f},
        {{200.0f, 0.0f, 0.0f}, 0.0f},
    };
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint a{"127.0.0.1", 5051};
    const Endpoint b{"127.0.0.1", 5052};
    ASSERT_EQ(welcome_from(connect(game, a, 0.0)).player_id, 1u);
    ASSERT_EQ(welcome_from(connect(game, b, 0.0)).player_id, 2u);
    ASSERT_NE(game.add_bot(game::Team::counter_terrorists, "Sight bot", true), 0u);
    game.tick(0.0);
    for (uint32_t tick = 1; tick <= 168; ++tick) {
        deliver(game, a, serialize_input_command(input_command(tick, tick)), 0.0);
        deliver(game, b, serialize_input_command(input_command(tick, tick)), 0.0);
        game.tick(0.0);
    }

    deliver(game, a, serialize_buy_request({1, grenade_buy_code(GrenadeType::smoke)}), 0.0);
    deliver(game, a, serialize_buy_request({2, grenade_buy_code(GrenadeType::decoy)}), 0.0);
    ASSERT_EQ(game.match().phase(), game::RoundPhase::live);
    ASSERT_EQ(game.sessions()[0].grenades[static_cast<std::size_t>(GrenadeType::smoke)], 1);
    const uint32_t client_tick = 169;
    deliver(game, a, serialize_input_command(input_command(client_tick, client_tick)), 0.0);

    ShotRequest shot;
    shot.sequence = 1;
    shot.client_tick = client_tick;
    shot.origin = game.sessions()[0].state.position + Vec3{0.0f, 0.0f, 64.0f};
    shot.direction = normalized(Vec3{1.0f, 0.0f, -0.38f});
    shot.weapon_id = game.sessions()[0].active_weapon_id();

    ThrowRequest throw_request;
    throw_request.sequence = 1;
    throw_request.client_tick = client_tick;
    throw_request.grenade = static_cast<uint8_t>(GrenadeType::smoke);
    throw_request.direction = {0.05f, 0.0f, -1.0f};
    deliver(game, a, serialize_shot_request(shot), 0.0);
    deliver(game, a, serialize_throw_request(throw_request), 0.0);
    deliver(game, a, serialize_drop_request({1}), 0.0);
    const auto decoy_input =
        serialize_input_command(input_command(client_tick + 1, client_tick + 1));
    ThrowRequest decoy_throw = throw_request;
    decoy_throw.sequence = 2;
    decoy_throw.client_tick = client_tick + 1;
    decoy_throw.grenade = static_cast<uint8_t>(GrenadeType::decoy);
    decoy_throw.session_generation = game.sessions()[0].session_generation;
    const auto decoy_packet = serialize_throw_request(decoy_throw);

    allocation_probe::allocations.store(0, std::memory_order_relaxed);
    allocation_probe::enabled.store(true, std::memory_order_relaxed);
    game.tick(0.0);
    const uint64_t shots_accepted = game.sessions()[0].shots_accepted;
    const uint64_t throws_accepted = game.sessions()[0].throws_accepted;
    const float target_health = game.sessions()[1].health;
    std::size_t packet_count = 0;
    bool packet_data_nonempty = true;
    for (int i = 0; i < 360; ++i) {
        if (i == 120) {
            (void)game.handle_packet(a, decoy_input, 0.0);
            (void)game.handle_packet(a, decoy_packet, 0.0);
        }
        game.tick(0.0);
        const auto packets = game.build_snapshot_packet_views();
        packet_count = packets.size();
        packet_data_nonempty =
            packet_data_nonempty && !packets.empty() && !packets.front().data.empty();
    }
    allocation_probe::enabled.store(false, std::memory_order_relaxed);
    EXPECT_EQ(shots_accepted, 1u);
    EXPECT_EQ(throws_accepted, 1u);
    EXPECT_LT(target_health, 100.0f);
    ASSERT_EQ(game.grenades().size(), 2u);
    for (const ServerGrenade& grenade : game.grenades()) {
        EXPECT_GE(grenade.detonated_at, 0.0);
    }
    EXPECT_EQ(game.sessions()[0].throws_accepted, 2u);
    EXPECT_EQ(packet_count, 2u);
    EXPECT_TRUE(packet_data_nonempty);
    EXPECT_EQ(allocation_probe::allocations.load(std::memory_order_relaxed), 0u);
}

TEST(GameServer, RejectsDuplicatesAndOutOfOrderCommands) {
    GameServer game{test_config(1), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 6000};

    (void)connect(game, endpoint, 0.0);
    deliver(game, endpoint, serialize_input_command(input_command(1, 1)), 0.0);
    game.tick(0.0);
    EXPECT_EQ(game.sessions().front().last_processed_command, 1u);

    deliver(game, endpoint, serialize_input_command(input_command(1, 1)), 0.0);
    deliver(game, endpoint, serialize_input_command(input_command(3, 3)), 0.0);
    deliver(game, endpoint, serialize_input_command(input_command(2, 2)), 0.0);
    EXPECT_EQ(game.sessions().front().commands_rejected, 1u); // the duplicate; 2 fills the hole
    ASSERT_EQ(game.sessions().front().commands.size(), 2u);
    EXPECT_EQ(game.sessions().front().commands.front().sequence, 2u);
    EXPECT_EQ(game.sessions().front().commands.back().sequence, 3u);

    deliver(game, endpoint, serialize_input_command(input_command(9, 9)), 0.0);
    deliver(game, endpoint, serialize_input_command(input_command(4, 4)), 0.0); // five ticks back
    EXPECT_EQ(game.sessions().front().commands_rejected, 2u);
}

TEST(GameServer, TimesOutClientsAndDropsHistory) {
    GameServerConfig config = test_config(1);
    config.client_timeout_seconds = 0.5;
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 7000};

    (void)connect(game, endpoint, 0.0);
    deliver(game, endpoint, serialize_input_command(input_command(1, 1)), 0.0);
    game.tick(0.0);
    EXPECT_EQ(game.client_count(), 1u);
    EXPECT_EQ(game.history().player_count(), 1u);

    game.tick(1.0);
    EXPECT_EQ(game.client_count(), 0u);
    EXPECT_EQ(game.history().player_count(), 0u);
}

TEST(GameServer, ProcessesForwardCommandsAtFixedRate) {
    GameServer game{test_config(1), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 9000};

    for (uint32_t i = 1; i <= 128; ++i) {
        (void)connect(game, endpoint, 0.0);
        deliver(game, endpoint, serialize_input_command(input_command(i, i)), 0.0);
    }
    for (int i = 0; i < 128; ++i) {
        game.tick(0.0);
    }

    EXPECT_EQ(game.sessions().front().last_processed_command, 128u);
    EXPECT_GT(game.sessions().front().state.position.x, 200.0f);
    EXPECT_LE(game.sessions().front().state.position.x, 250.1f);
}

TEST(GameServer, Processes512ForwardCommands) {
    GameServer game{test_config(1), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 9001};

    for (uint32_t i = 1; i <= 512; ++i) {
        (void)connect(game, endpoint, 0.0);
        deliver(game, endpoint, serialize_input_command(input_command(i, i)), 0.0);
    }
    for (int i = 0; i < 512; ++i) {
        game.tick(0.0);
    }

    EXPECT_EQ(game.sessions().front().last_processed_command, 512u);
    EXPECT_GT(game.sessions().front().state.position.x, 900.0f);
}

TEST(GameServer, JumpCrouchPatternDistance) {
    GameServer game{test_config(1), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 9002};

    for (uint32_t i = 0; i < 512; ++i) {
        InputCommand cmd = input_command(i + 1, i + 1);
        cmd.movement.jump = (i % 96 == 0);
        cmd.movement.crouch = (i % 160 > 120);
        (void)connect(game, endpoint, 0.0);
        deliver(game, endpoint, serialize_input_command(cmd), 0.0);
    }
    for (int i = 0; i < 512; ++i) {
        game.tick(0.0);
    }

    EXPECT_GT(game.sessions().front().state.position.x, 350.0f);
}

TEST(GameServer, AcceptsInputSequenceAndClientTickAcrossUint32Wrap) {
    GameServer game{test_config(1), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 9004};
    (void)connect(game, endpoint, 0.0);

    deliver(game, endpoint,
            serialize_input_command(input_command(std::numeric_limits<uint32_t>::max() - 1,
                                                  std::numeric_limits<uint32_t>::max() - 1)),
            0.0);
    game.tick(0.0);
    deliver(game, endpoint,
            serialize_input_command(input_command(std::numeric_limits<uint32_t>::max(),
                                                  std::numeric_limits<uint32_t>::max())),
            0.0);
    game.tick(0.0);
    deliver(game, endpoint, serialize_input_command(input_command(0, 0)), 0.0);
    game.tick(0.0);

    EXPECT_EQ(game.sessions().front().last_processed_command, 0u);
    EXPECT_EQ(game.sessions().front().last_processed_client_tick, 0u);

    deliver(game, endpoint,
            serialize_input_command(input_command(std::numeric_limits<uint32_t>::max(),
                                                  std::numeric_limits<uint32_t>::max())),
            0.0);
    EXPECT_EQ(game.sessions().front().commands_rejected, 1u);
}

TEST(GameServer, ReorderWindowHandlesUint32Wrap) {
    GameServer game{test_config(1), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 9005};
    (void)connect(game, endpoint, 0.0);

    deliver(game, endpoint,
            serialize_input_command(input_command(1, std::numeric_limits<uint32_t>::max())), 0.0);
    deliver(game, endpoint, serialize_input_command(input_command(2, 3)), 0.0);
    EXPECT_EQ(game.sessions().front().commands_rejected, 0u);
    ASSERT_EQ(game.sessions().front().commands.size(), 2u);

    deliver(game, endpoint,
            serialize_input_command(input_command(3, std::numeric_limits<uint32_t>::max() - 5)),
            0.0);
    EXPECT_EQ(game.sessions().front().commands_rejected, 1u);
}

TEST(GameServer, RejectsBackwardsClientTick) {
    GameServer game{test_config(1), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 9003};

    (void)connect(game, endpoint, 0.0);
    deliver(game, endpoint, serialize_input_command(input_command(1, 100)), 0.0);
    game.tick(0.0);
    deliver(game, endpoint, serialize_input_command(input_command(2, 10)), 0.0);

    EXPECT_EQ(game.sessions().front().commands_rejected, 1u);
}

TEST(GameServer, ServerShotAppliesDamageWithRewind) {
    GameServer game{test_config(2), test_rules(), CollisionWorld{}};
    const Endpoint a{"127.0.0.1", 9100};
    const Endpoint b{"127.0.0.1", 9101};

    ASSERT_EQ(welcome_from(connect(game, a, 0.0)).player_id, 1u);
    ASSERT_EQ(welcome_from(connect(game, b, 0.0)).player_id, 2u);
    wait_for_draw(game);

    // A stands still; B strafes on +Y. A's shot rewinds to tick 1 when B was at y~0.
    deliver(game, a, serialize_input_command(input_command(1, 1, {0.0f, 0.0f, 0.0f})), 0.0);
    deliver(game, b, serialize_input_command(input_command(1, 1, {0.0f, 1.0f, 0.0f})), 0.0);
    game.tick(0.0);

    for (uint32_t i = 2; i <= 33; ++i) {
        deliver(game, b, serialize_input_command(input_command(i, i, {0.0f, 1.0f, 0.0f})), 0.0);
        game.tick(0.0);
    }

    const ClientSession* target_before = session_by_id(game, 2);
    ASSERT_NE(target_before, nullptr);
    EXPECT_GT(target_before->state.position.y, 8.0f);

    ShotRequest shot;
    shot.sequence = 1;
    shot.client_tick = 1;
    shot.origin = {0.0f, 0.0f, 64.0f};
    shot.direction = {1.0f, 0.0f, 0.0f};
    shot.weapon_id = session_by_id(game, 1)->active_weapon_id();
    deliver(game, a, serialize_shot_request(shot), 0.0);
    game.tick(0.0); // shots resolve in the tick

    const ClientSession* target_after = session_by_id(game, 2);
    ASSERT_NE(target_after, nullptr);
    EXPECT_LT(target_after->health, 100.0f);
    EXPECT_FALSE(target_after->alive);

    const WorldSnapshot scored = game.build_snapshot();
    for (const PlayerSnapshot& player : scored.players) {
        if (player.player_id == 1) {
            EXPECT_EQ(player.kills, 1);
        } else if (player.player_id == 2) {
            EXPECT_EQ(player.deaths, 1);
            EXPECT_EQ(player.last_killer_id, 1u);
        }
    }
}

TEST(GameServer, ShotStopsAtAuthoritativeMapWall) {
    GameServerConfig config = test_config(2);
    config.match_config.starting_money = 5000;
    StaticMaterialBox wall;
    wall.box = {{15.0f, -50.0f, 0.0f}, {120.0f, 50.0f, 72.0f}};
    wall.resistance = 1.0f;
    config.combat_walls.push_back(wall);
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint a{"127.0.0.1", 9150};
    const Endpoint b{"127.0.0.1", 9151};
    (void)connect(game, a, 0.0);
    (void)connect(game, b, 0.0);
    game.tick(0.0);

    BuyRequest buy{1, *find_weapon("galil")};
    deliver(game, a, serialize_buy_request(buy), 0.0);
    ASSERT_EQ(game.sessions().front().active_slot, WeaponSlot::primary);
    wait_for_draw(game);
    send_still_input(game, a, 1);

    ShotRequest shot;
    shot.sequence = 1;
    shot.client_tick = 1;
    shot.origin = {0.0f, 0.0f, 64.0f};
    shot.direction = {1.0f, 0.0f, 0.0f};
    shot.weapon_id = *find_weapon("galil");
    deliver(game, a, serialize_shot_request(shot), 0.0);
    game.tick(0.0);
    EXPECT_EQ(game.sessions().front().shots_rejected, 0u);

    const ClientSession* target = session_by_id(game, 2);
    ASSERT_NE(target, nullptr);
    EXPECT_FLOAT_EQ(target->health, 100.0f);
    EXPECT_EQ(primary_state(game).ammo_in_mag, weapon_def(*find_weapon("galil")).magazine - 1);
}

TEST(GameServer, ZeusHitsOnlyNearbyAndIsNotDropped) {
    const WeaponId zeus = *find_weapon("zeus");
    const WeaponId pistol = *find_weapon("glock17");

    auto shoot = [&](GameServer& game, const Endpoint& from) {
        wait_for_draw(game);
        send_still_input(game, from, 1);
        ShotRequest shot;
        shot.sequence = 1;
        shot.client_tick = 1;
        shot.origin = {0.0f, 0.0f, 64.0f};
        shot.direction = {1.0f, 0.0f, 0.0f};
        shot.weapon_id = zeus;
        deliver(game, from, serialize_shot_request(shot), 0.0);
        game.tick(0.0);
    };

    GameServerConfig close = test_config(2);
    close.match_config.starting_money = 1600;
    GameServer near{close, test_rules(), CollisionWorld{}};
    const Endpoint a{"127.0.0.1", 9200};
    const Endpoint b{"127.0.0.1", 9201};
    (void)connect(near, a, 0.0);
    (void)connect(near, b, 0.0);
    near.tick(0.0);
    deliver(near, a, serialize_buy_request(BuyRequest{1, zeus}), 0.0);
    ASSERT_EQ(near.sessions().front().active_slot, WeaponSlot::equipment);
    EXPECT_EQ(near.sessions().front().weapon_in(WeaponSlot::secondary), pistol);
    bool announced = false;
    for (const PlayerSnapshot& player : near.build_snapshot().players) {
        if (player.player_id == 1) {
            EXPECT_EQ(player.equipment_weapon, zeus);
            announced = true;
        }
    }
    EXPECT_TRUE(announced);
    shoot(near, a);
    EXPECT_EQ(near.sessions().front().shots_rejected, 0u);
    const ClientSession* close_target = session_by_id(near, 2);
    ASSERT_NE(close_target, nullptr);
    EXPECT_LT(close_target->health, 100.0f);
    EXPECT_EQ(near.sessions()
                  .front()
                  .weapon_states[static_cast<std::size_t>(WeaponSlot::equipment)]
                  .ammo_in_mag,
              0);

    GameServerConfig far_config = test_config(2);
    far_config.match_config.starting_money = 1600;
    far_config.counter_terrorist_spawn = {400.0f, 0.0f, 0.0f};
    GameServer far{far_config, test_rules(), CollisionWorld{}};
    (void)connect(far, a, 0.0);
    (void)connect(far, b, 0.0);
    far.tick(0.0);
    deliver(far, a, serialize_buy_request(BuyRequest{1, zeus}), 0.0);
    shoot(far, a);
    EXPECT_EQ(far.sessions().front().shots_accepted, 1u);
    EXPECT_EQ(far.sessions().front().shots_rejected, 0u);
    const ClientSession* far_target = session_by_id(far, 2);
    ASSERT_NE(far_target, nullptr);
    EXPECT_FLOAT_EQ(far_target->health, 100.0f);

    deliver(far, a, serialize_disconnect(DisconnectRequest{2}), 0.0);
    far.tick(0.0);
    ASSERT_EQ(far.sessions().size(), 1u);
    bool dropped_pistol = false;
    for (const DroppedWeapon& item : far.dropped_weapons().items()) {
        EXPECT_NE(item.weapon, zeus);
        dropped_pistol = dropped_pistol || item.weapon == pistol;
    }
    EXPECT_TRUE(dropped_pistol);
}

TEST(GameServer, ServerAppliesSpreadToAirborneShots) {
    // Regression: the server must resolve hits along its own spread/recoil-adjusted
    // direction, not the client's raw view ray. A mid-air shot at long range carries
    // ~8 degrees of jump inaccuracy and must not land as a pixel-perfect hit.
    GameServerConfig config = test_config(2);
    config.counter_terrorist_spawn = {2000.0f, 0.0f, 0.0f};
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint a{"127.0.0.1", 9180};
    const Endpoint b{"127.0.0.1", 9181};
    (void)connect(game, a, 0.0);
    (void)connect(game, b, 0.0);
    wait_for_draw(game);

    for (uint32_t i = 1; i <= 8; ++i) {
        InputCommand jump = input_command(i, i, {0.0f, 0.0f, 0.0f});
        jump.movement.jump = true;
        deliver(game, a, serialize_input_command(jump), 0.0);
        game.tick(0.0);
    }

    const ClientSession* shooter = session_by_id(game, 1);
    const ClientSession* target = session_by_id(game, 2);
    ASSERT_NE(shooter, nullptr);
    ASSERT_NE(target, nullptr);
    ASSERT_TRUE(!shooter->state.grounded);

    ShotRequest shot;
    shot.sequence = 1;
    shot.client_tick = 8;
    shot.origin = shooter->state.position + Vec3{0.0f, 0.0f, 64.0f};
    shot.direction = normalized(target->state.position + Vec3{0.0f, 0.0f, 48.0f} - shot.origin);
    shot.weapon_id = shooter->active_weapon_id();
    deliver(game, a, serialize_shot_request(shot), 0.0);
    game.tick(0.0);

    EXPECT_EQ(shooter->shots_accepted, 1u); // the shot was resolved, not dropped
    EXPECT_EQ(shooter->shots_rejected, 0u);
    EXPECT_FLOAT_EQ(target->health, 100.0f);
}

TEST(GameServer, BuyRequiresConfiguredBuyZone) {
    GameServerConfig config = test_config(1);
    config.match_config.starting_money = 5000;
    BuyZone zone;
    zone.box = {{1000.0f, 1000.0f, 0.0f}, {1100.0f, 1100.0f, 72.0f}};
    zone.team = game::Team::terrorists;
    config.buyzones.push_back(zone);
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 9160};
    (void)connect(game, endpoint, 0.0);

    BuyRequest buy{1, kBuyBodyArmor};
    deliver(game, endpoint, serialize_buy_request(buy), 0.0);

    const ClientSession& session = game.sessions().front();
    EXPECT_FLOAT_EQ(session.armor, 0.0f);
    EXPECT_EQ(session.actions_rejected, 1u);
    ASSERT_NE(game.match().find_player(1), nullptr);
    EXPECT_EQ(game.match().find_player(1)->money, 5000);
}

TEST(GameServer, UsesAllSpawnsAndBombsites) {
    GameServerConfig config = test_config(4);
    config.bombsite = {{1000.0f, 1000.0f, 0.0f}, {1100.0f, 1100.0f, 72.0f}};
    config.terrorist_spawns = {{{0.0f, 0.0f, 0.0f}, 0.0f}, {{64.0f, 0.0f, 0.0f}, 90.0f}};
    config.counter_terrorist_spawns = {{{200.0f, 0.0f, 0.0f}, 180.0f},
                                       {{264.0f, 0.0f, 0.0f}, 270.0f}};
    Bombsite site_a;
    site_a.box = {{1000.0f, 1000.0f, 0.0f}, {1100.0f, 1100.0f, 72.0f}};
    site_a.name = "A";
    Bombsite site_b;
    site_b.box = {{-50.0f, -50.0f, 0.0f}, {50.0f, 50.0f, 72.0f}};
    site_b.name = "B";
    config.bombsites = {site_a, site_b};
    GameServer game{config, test_rules(), CollisionWorld{}};
    const std::array<Endpoint, 4> endpoints{
        {{"127.0.0.1", 9170}, {"127.0.0.1", 9171}, {"127.0.0.1", 9172}, {"127.0.0.1", 9173}}};
    for (const Endpoint& endpoint : endpoints) {
        (void)connect(game, endpoint, 0.0);
    }
    game.tick(0.0);

    const ClientSession& p1 = *session_by_id(game, 1);
    const ClientSession& p2 = *session_by_id(game, 2);
    const ClientSession& p3 = *session_by_id(game, 3);
    const ClientSession& p4 = *session_by_id(game, 4);
    EXPECT_FLOAT_EQ(p1.state.position.x, 0.0f);
    EXPECT_FLOAT_EQ(p3.state.position.x, 64.0f);
    EXPECT_FLOAT_EQ(p2.state.position.x, 200.0f);
    EXPECT_FLOAT_EQ(p4.state.position.x, 264.0f);
    EXPECT_FLOAT_EQ(p3.last_yaw_degrees, 90.0f);

    hold_use(game, endpoints[0], 1);
    EXPECT_TRUE(game.match().bomb().planted);

    PlantRequest outside;
    outside.sequence = 2;
    outside.position = {500.0f, 500.0f, 0.0f};
    deliver(game, endpoints[0], serialize_plant_request(outside), 0.0);
    EXPECT_EQ(game.sessions().front().actions_rejected, 1u);
    EXPECT_TRUE(game.match().bomb().planted);
}

TEST(GameServer, RejectsSpoofedShotOrigin) {
    GameServer game{test_config(2), test_rules(), CollisionWorld{}};
    const Endpoint a{"127.0.0.1", 9200};
    const Endpoint b{"127.0.0.1", 9201};
    (void)connect(game, a, 0.0);
    (void)connect(game, b, 0.0);

    deliver(game, a, serialize_input_command(input_command(1, 1)), 0.0);
    game.tick(0.0);

    ShotRequest shot;
    shot.sequence = 1;
    shot.client_tick = 1;
    shot.origin = {1000.0f, 1000.0f, 1000.0f};
    shot.direction = {1.0f, 0.0f, 0.0f};
    shot.weapon_id = session_by_id(game, 1)->active_weapon_id();
    deliver(game, a, serialize_shot_request(shot), 0.0);
    game.tick(0.0);

    const ClientSession* session = session_by_id(game, 1);
    ASSERT_NE(session, nullptr);
    EXPECT_EQ(session->shots_rejected, 1u);
}

TEST(GameServer, RejectsMalformedPackets) {
    GameServer game{test_config(), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 8000};
    const std::vector<uint8_t> garbage{1, 2, 3};
    EXPECT_TRUE(game.handle_packet(endpoint, garbage, 0.0).empty());
    EXPECT_EQ(game.client_count(), 0u);
}

TEST(GameServer, AssignsTeamsAndMatchSnapshot) {
    GameServer game{test_config(2), test_rules(), CollisionWorld{}};
    const Endpoint a{"127.0.0.1", 9300};
    const Endpoint b{"127.0.0.1", 9301};
    (void)connect(game, a, 0.0);
    (void)connect(game, b, 0.0);

    const auto& players = game.match().players();
    ASSERT_EQ(players.size(), 2u);
    EXPECT_EQ(players[0].team, game::Team::terrorists);
    EXPECT_EQ(players[1].team, game::Team::counter_terrorists);

    game.tick(0.0);
    const WorldSnapshot snapshot = game.build_snapshot();
    EXPECT_EQ(snapshot.players[0].team, 1);
    EXPECT_EQ(snapshot.players[1].team, 2);
    EXPECT_EQ(snapshot.players[0].money, 800);
    EXPECT_EQ(snapshot.round_number, 1u);
}

TEST(GameServer, BuyDeductsMoneyAndGrantsArmor) {
    GameServerConfig config = test_config(1);
    config.match_config.starting_money = 5000;
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 9400};
    (void)connect(game, endpoint, 0.0);

    BuyRequest buy;
    buy.sequence = 1;
    buy.item = kBuyBodyArmor;
    deliver(game, endpoint, serialize_buy_request(buy), 0.0);

    EXPECT_FLOAT_EQ(game.sessions().front().armor, 100.0f);
    ASSERT_NE(game.match().find_player(1), nullptr);
    EXPECT_EQ(game.match().find_player(1)->money, 5000 - 650);

    buy.sequence = 2;
    buy.item = 99; // invalid
    deliver(game, endpoint, serialize_buy_request(buy), 0.0);
    EXPECT_EQ(game.sessions().front().actions_rejected, 1u);
}

TEST(GameServer, PlantAndDefuseUpdateMatch) {
    GameServer game{test_config(2), test_rules(), CollisionWorld{}};
    const Endpoint a{"127.0.0.1", 9500};
    const Endpoint b{"127.0.0.1", 9501};
    (void)connect(game, a, 0.0);
    (void)connect(game, b, 0.0);
    game.tick(0.0); // freeze -> live

    hold_use(game, a, 1);
    EXPECT_TRUE(game.match().bomb().planted);

    hold_use(game, b, 1);
    EXPECT_TRUE(game.match().bomb().defused);
    EXPECT_EQ(game.match().score(game::Team::counter_terrorists), 1);
}

TEST(GameServer, BombExplosionEndsRoundAndRespawns) {
    GameServerConfig config = test_config(2);
    config.match_config.bomb_timer = 0.05;
    config.match_config.round_end_delay = 0.05;
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint a{"127.0.0.1", 9600};
    const Endpoint b{"127.0.0.1", 9601};
    (void)connect(game, a, 0.0);
    (void)connect(game, b, 0.0);
    game.tick(0.0);

    hold_use(game, a, 1);
    ASSERT_TRUE(game.match().bomb().planted);

    for (int i = 0; i < 10; ++i) {
        game.tick(0.0);
    }
    EXPECT_TRUE(game.match().bomb().exploded)
        << "phase=" << static_cast<int>(game.match().phase())
        << " timer=" << game.match().bomb().timer << " round=" << game.match().round_number()
        << " tscore=" << game.match().score(game::Team::terrorists);
    EXPECT_EQ(game.match().score(game::Team::terrorists), 1);

    for (int i = 0; i < 20; ++i) {
        game.tick(0.0);
    }
    EXPECT_EQ(game.match().round_number(), 2u);
    EXPECT_EQ(game.sessions().front().health, 100.0f);
    EXPECT_TRUE(game.sessions().front().alive);
}

TEST(GameServer, PlantRejectsInvalidLocationAndTeam) {
    GameServer game{test_config(2), test_rules(), CollisionWorld{}};
    const Endpoint a{"127.0.0.1", 9700};
    const Endpoint b{"127.0.0.1", 9701};
    (void)connect(game, a, 0.0);
    (void)connect(game, b, 0.0);
    game.tick(0.0);

    GameServerConfig offsite = test_config(1);
    offsite.bombsite = {{500.0f, 500.0f, 0.0f}, {600.0f, 600.0f, 72.0f}};
    GameServer away{offsite, test_rules(), CollisionWorld{}};
    const Endpoint lone{"127.0.0.1", 9702};
    (void)connect(away, lone, 0.0);
    away.tick(0.0);
    hold_use(away, lone, 1);
    EXPECT_FALSE(away.match().bomb().planted);

    hold_use(game, b, 1); // CT is not on the planting team
    EXPECT_FALSE(game.match().bomb().planted);
    hold_use(game, a, 1);
    EXPECT_TRUE(game.match().bomb().planted);
}

TEST(GameServer, PistolRoundStartsWithPistol) {
    GameServer game{test_config(1), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 9800};
    (void)connect(game, endpoint, 0.0);
    game.tick(0.0);

    EXPECT_TRUE(game.match().is_pistol_round());
    const ClientSession& session = game.sessions().front();
    EXPECT_EQ(session.active_slot, WeaponSlot::secondary);
    EXPECT_EQ(session.weapon_in(WeaponSlot::primary), kNoWeapon);
    EXPECT_EQ(session.weapon_in(WeaponSlot::melee),
              default_melee(static_cast<uint8_t>(session.team)));
    const WorldSnapshot snapshot = game.build_snapshot();
    ASSERT_EQ(snapshot.players.size(), 1u);
    const WeaponDef& pistol = weapon_def(default_pistol(snapshot.players[0].team));
    EXPECT_EQ(snapshot.players[0].active_weapon, default_pistol(snapshot.players[0].team));
    EXPECT_EQ(snapshot.players[0].primary_weapon, kNoWeapon);
    EXPECT_EQ(snapshot.players[0].ammo, pistol.magazine);
    EXPECT_EQ(snapshot.players[0].reserve, pistol.reserve);
}

TEST(GameServer, BuyRifleFireAndReload) {
    GameServerConfig config = test_config(1);
    config.match_config.starting_money = 5000;
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 9810};
    (void)connect(game, endpoint, 0.0);
    game.tick(0.0); // live

    const WeaponId rifle = *find_weapon("galil");
    BuyRequest buy{1, rifle};
    deliver(game, endpoint, serialize_buy_request(buy), 0.0);
    EXPECT_EQ(game.sessions().front().active_weapon_id(), rifle);
    EXPECT_EQ(game.match().find_player(1)->money, 5000 - weapon_def(rifle).price);
    EXPECT_EQ(primary_state(game).ammo_in_mag, weapon_def(rifle).magazine);
    wait_for_draw(game);
    send_still_input(game, endpoint, 1);

    ShotRequest shot;
    shot.sequence = 1;
    shot.client_tick = 1;
    shot.origin = {0.0f, 0.0f, 64.0f};
    shot.direction = {1.0f, 0.0f, 0.0f};
    shot.weapon_id = rifle;
    deliver(game, endpoint, serialize_shot_request(shot), 0.0);
    ReloadRequest reload{2};
    deliver(game, endpoint, serialize_reload_request(reload), 0.0);
    game.tick(0.0); // the shot, then the reload queued behind it
    EXPECT_EQ(primary_state(game).ammo_in_mag, weapon_def(*find_weapon("galil")).magazine - 1);
    EXPECT_TRUE(primary_state(game).reloading);

    for (int i = 0; i < 400; ++i) {
        game.tick(0.0);
    }
    EXPECT_FALSE(primary_state(game).reloading);
    EXPECT_EQ(primary_state(game).ammo_in_mag, weapon_def(rifle).magazine);
}

TEST(GameServer, BuyRulesSwitchingAndShotgunPellets) {
    // Test-only weapons, registered before the server builds its per-player arsenals.
    WeaponDef defender_only = weapon_def(*find_weapon("rifle"));
    defender_only.id = "test_defender_rifle";
    defender_only.name = "Test Defender Rifle";
    defender_only.team = WeaponTeam::defenders;
    (void)add_weapon(defender_only);
    WeaponDef shotgun_def = weapon_def(*find_weapon("rifle"));
    shotgun_def.id = "test_shotgun";
    shotgun_def.name = "Test Shotgun";
    shotgun_def.category = WeaponCategory::shotgun;
    shotgun_def.team = WeaponTeam::both; // the donor rifle is defenders-only
    shotgun_def.pellets = 9;
    shotgun_def.damage = 22;
    shotgun_def.range = 2000.0f;
    (void)add_weapon(shotgun_def);
    GameServerConfig config = test_config(2);
    config.match_config.starting_money = 16000;
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint attacker{"127.0.0.1", 9830};
    const Endpoint defender{"127.0.0.1", 9831};
    (void)connect(game, attacker, 0.0);
    (void)connect(game, defender, 0.0);
    game.tick(0.0);
    const ClientSession& a = game.sessions().front();
    ASSERT_EQ(a.team, game::Team::terrorists);

    // Defender-only weapon, the free knife and a bad index are rejected for an attacker.
    const WeaponId defender_rifle = *find_weapon("test_defender_rifle");
    deliver(game, attacker, serialize_buy_request({1, defender_rifle}), 0.0);
    deliver(game, attacker, serialize_buy_request({2, default_melee()}), 0.0);
    deliver(game, attacker, serialize_buy_request({3, 200}), 0.0);
    EXPECT_EQ(a.actions_rejected, 3u);
    EXPECT_EQ(a.weapon_in(WeaponSlot::primary), kNoWeapon);

    // A shotgun goes in the primary slot; switching slots works.
    const WeaponId shotgun = *find_weapon("test_shotgun");
    deliver(game, attacker, serialize_buy_request({4, shotgun}), 0.0);
    EXPECT_EQ(a.active_weapon_id(), shotgun);
    deliver(game, attacker, serialize_select_weapon({5, 2}), 0.0);
    game.tick(0.0);
    EXPECT_EQ(a.active_slot, WeaponSlot::melee);
    deliver(game, attacker, serialize_select_weapon({6, 0}), 0.0);
    game.tick(0.0);
    EXPECT_EQ(a.active_slot, WeaponSlot::primary);
    wait_for_draw(game);
    send_still_input(game, attacker, 1);

    // A point-blank blast lands several pellets; their damage sums on the target.
    const ClientSession& d = game.sessions().back();
    ShotRequest shot;
    shot.sequence = 1;
    shot.client_tick = 1;
    shot.origin = a.state.position + Vec3{0.0f, 0.0f, 64.0f};
    shot.direction = normalized(d.state.position + Vec3{0.0f, 0.0f, 40.0f} - shot.origin);
    shot.weapon_id = shotgun;
    deliver(game, attacker, serialize_shot_request(shot), 0.0);
    game.tick(0.0);
    EXPECT_EQ(a.shots_rejected, 0u);
    EXPECT_GT(100.0f - d.health, static_cast<float>(weapon_def(shotgun).damage));
}

TEST(GameServer, PlayerCollisionBlocksMovement) {
    GameServer game{test_config(2), test_rules(), CollisionWorld{}};
    const Endpoint a{"127.0.0.1", 9820};
    const Endpoint b{"127.0.0.1", 9821};
    (void)connect(game, a, 0.0);
    (void)connect(game, b, 0.0);
    game.tick(0.0); // live

    for (uint32_t i = 1; i <= 200; ++i) {
        deliver(game, a, serialize_input_command(input_command(i, i)), 0.0);
        game.tick(0.0);
    }

    const ClientSession* player_a = session_by_id(game, 1);
    const ClientSession* player_b = session_by_id(game, 2);
    ASSERT_NE(player_a, nullptr);
    ASSERT_NE(player_b, nullptr);
    EXPECT_LE(player_a->state.position.x, 20.0f);
    EXPECT_GT(player_a->state.position.x, 8.0f);
    EXPECT_NEAR(player_b->state.position.x, 50.0f, 0.01f);
}
TEST(GameServer, InputBatchRedundancyDeduplicatesCommands) {
    GameServer game{test_config(1), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 6100};

    std::vector<InputCommand> first{input_command(1, 1), input_command(2, 2), input_command(3, 3)};
    (void)connect(game, endpoint, 0.0);
    deliver(game, endpoint, serialize_input_batch(first), 0.0);

    std::vector<InputCommand> second{input_command(2, 2), input_command(3, 3), input_command(4, 4)};
    deliver(game, endpoint, serialize_input_batch(second), 0.0);

    ASSERT_EQ(game.client_count(), 1u);
    const ClientSession& session = game.sessions().front();
    EXPECT_EQ(session.commands_received, 4u);
    EXPECT_EQ(session.commands_rejected, 2u);

    game.tick(0.0);
    EXPECT_EQ(game.sessions().front().last_processed_command, 1u);
}
TEST(GameServer, LimitsRepeatedInitialChallengesPerEndpoint) {
    GameServerConfig config = test_config(1);
    config.challenge_responses_per_window = 4;
    config.challenge_window_seconds = 1.0;
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 6201};
    const std::vector<uint8_t> hello = serialize_client_hello({});

    for (uint32_t i = 0; i < 4; ++i) {
        const std::vector<ServerMessage> replies = game.handle_packet(endpoint, hello, 100.0);
        ASSERT_EQ(replies.size(), 1u);
        ServerChallenge challenge;
        EXPECT_TRUE(deserialize_server_challenge(replies.front().data, challenge));
    }
    EXPECT_TRUE(game.handle_packet(endpoint, hello, 100.0).empty());
    EXPECT_EQ(game.challenge_tracking_count(), 1u);
    EXPECT_EQ(game.client_count(), 0u);
}

TEST(GameServer, BindsChallengeLimitToFixedEndpointTable) {
    GameServerConfig config = test_config(1);
    config.challenge_responses_per_window = 1;
    GameServer game{config, test_rules(), CollisionWorld{}};
    const std::vector<uint8_t> hello = serialize_client_hello({});

    std::size_t challenges = 0;
    for (std::size_t i = 0; i < kChallengeTrackingCapacity + 64; ++i) {
        const Endpoint endpoint{"127.0.0.1", static_cast<uint16_t>(20000u + (i % 65535u))};
        if (!game.handle_packet(endpoint, hello, 100.0).empty()) {
            ++challenges;
        }
    }
    EXPECT_LE(game.challenge_tracking_count(), kChallengeTrackingCapacity);
    EXPECT_EQ(game.challenge_tracking_count(), kChallengeTrackingCapacity);
    EXPECT_EQ(challenges, kChallengeTrackingCapacity);
}

TEST(GameServer, MalformedInitialHellosCreateNoChallengeState) {
    GameServer game{test_config(1), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 6202};
    const std::vector<uint8_t> malformed{1, 2, 3};

    for (int i = 0; i < 100; ++i) {
        EXPECT_TRUE(game.handle_packet(endpoint, malformed, 100.0).empty());
    }
    EXPECT_EQ(game.challenge_tracking_count(), 0u);
    EXPECT_EQ(game.client_count(), 0u);
}

TEST(GameServer, LegitimateHandshakeSucceedsAfterChallengeFlood) {
    GameServerConfig config = test_config(1);
    config.challenge_responses_per_window = 2;
    config.challenge_window_seconds = 1.0;
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 6203};
    const std::vector<uint8_t> hello = serialize_client_hello({});

    ASSERT_EQ(game.handle_packet(endpoint, hello, 100.0).size(), 1u);
    ASSERT_EQ(game.handle_packet(endpoint, hello, 100.0).size(), 1u);
    EXPECT_TRUE(game.handle_packet(endpoint, hello, 100.0).empty());

    const std::vector<ServerMessage> challenge_reply = game.handle_packet(endpoint, hello, 101.0);
    ASSERT_EQ(challenge_reply.size(), 1u);
    ServerChallenge challenge;
    ASSERT_TRUE(deserialize_server_challenge(challenge_reply.front().data, challenge));

    ClientHello authenticated;
    authenticated.cookie = challenge.cookie;
    const std::vector<ServerMessage> welcome =
        game.handle_packet(endpoint, serialize_client_hello(authenticated), 101.0);
    ASSERT_EQ(welcome.size(), 1u);
    ServerWelcome decoded;
    ASSERT_TRUE(deserialize_server_welcome(welcome.front().data, decoded));
    EXPECT_EQ(decoded.player_id, 1u);
    EXPECT_EQ(game.client_count(), 1u);
}

TEST(GameServer, RejectsDuplicateAndOutOfOrderActionSequences) {
    GameServerConfig config = test_config(1);
    config.match_config.starting_money = 5000;
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 6204};
    (void)connect(game, endpoint, 0.0);

    deliver(game, endpoint, serialize_buy_request({3, net::kBuyBodyArmor}), 0.0);
    deliver(game, endpoint, serialize_buy_request({2, net::kBuyBodyArmor}), 0.0);
    deliver(game, endpoint, serialize_buy_request({3, net::kBuyBodyArmor}), 0.0);

    const ClientSession& session = game.sessions().front();
    EXPECT_FLOAT_EQ(session.armor, 100.0f);
    EXPECT_EQ(session.actions_rejected, 2u);

    deliver(game, endpoint, serialize_team_request({4, kTeamSpectate}), 0.0);
    deliver(game, endpoint, serialize_team_request({4, kTeamCounterTerrorist}), 0.0);
    EXPECT_EQ(game.sessions().front().team, game::Team::none);
    EXPECT_EQ(game.sessions().front().actions_rejected, 3u);
}

TEST(GameServer, RejectsPacketFloods) {
    GameServerConfig config = test_config(1);
    config.max_packets_per_second = 5;
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 6200};

    (void)connect(game, endpoint, 0.0); // the accepted hello is the window's first packet
    for (uint32_t i = 1; i <= 6; ++i) {
        deliver(game, endpoint, serialize_input_command(input_command(i, i)), 0.0);
    }

    ASSERT_EQ(game.client_count(), 1u);
    const ClientSession& session = game.sessions().front();
    EXPECT_EQ(session.packets_in_window, 7u);
    EXPECT_EQ(session.packets_rejected, 2u);
    EXPECT_EQ(session.commands_received, 4u);
}
TEST(GameServer, AnswersTimePingWithServerClock) {
    GameServer game{test_config(1), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 6300};

    (void)connect(game, endpoint, 0.0);
    game.tick(10.0);

    TimePing ping;
    ping.sequence = 42;
    ping.client_time = 100.25;
    const auto messages = game.handle_packet(endpoint, serialize_time_ping(ping), 10.0);
    ASSERT_EQ(messages.size(), 1u);

    TimePong pong;
    ASSERT_TRUE(deserialize_time_pong(messages.front().data, pong));
    EXPECT_EQ(pong.sequence, 42u);
    EXPECT_DOUBLE_EQ(pong.client_time, 100.25);
    EXPECT_DOUBLE_EQ(pong.server_time, game.server_time());
    EXPECT_EQ(pong.server_tick, game.tick_count());
}
TEST(GameServer, ServerInitiatedTimeSyncMeasuresRtt) {
    GameServer game{test_config(1), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 6400};
    (void)connect(game, endpoint, 0.0);

    const auto pings = game.build_time_sync_packets(10.0);
    ASSERT_EQ(pings.size(), 1u);
    TimePing ping;
    ASSERT_TRUE(deserialize_time_ping(pings.front().data, ping));
    EXPECT_TRUE(game.build_time_sync_packets(10.5).empty());

    TimePong pong;
    pong.sequence = ping.sequence;
    pong.client_time = ping.client_time;
    pong.server_time = 0.0;
    pong.server_tick = 0;
    (void)game.handle_packet(endpoint, serialize_time_pong(pong), 10.05);

    ASSERT_EQ(game.client_count(), 1u);
    const ClientSession& session = game.sessions().front();
    EXPECT_TRUE(session.has_rtt);
    EXPECT_NEAR(session.rtt_seconds, 0.05, 1e-9);
}

TEST(GameServer, SpoofedPacketsCannotClaimSlots) {
    GameServer game{test_config(), test_rules(), CollisionWorld{}};
    const Endpoint spoofed{"203.0.113.9", 4000};

    // A bare hello only earns a challenge, never a slot.
    const auto reply = game.handle_packet(spoofed, serialize_client_hello({}), 0.0);
    ASSERT_EQ(reply.size(), 1u);
    ServerChallenge challenge;
    ASSERT_TRUE(deserialize_server_challenge(reply.front().data, challenge));
    EXPECT_NE(challenge.cookie, 0u);
    EXPECT_LT(reply.front().data.size(), serialize_client_hello({}).size()); // no amplification
    EXPECT_EQ(game.client_count(), 0u);

    // Input from an unknown address is ignored.
    deliver(game, spoofed, serialize_input_command(InputCommand{}), 0.0);
    EXPECT_EQ(game.client_count(), 0u);

    // A guessed cookie, or one issued to a different address, is rejected.
    ClientHello forged;
    forged.cookie = challenge.cookie ^ 1u;
    (void)game.handle_packet(spoofed, serialize_client_hello(forged), 0.0);
    EXPECT_EQ(game.client_count(), 0u);
    forged.cookie = challenge.cookie;
    (void)game.handle_packet({"203.0.113.10", 4000}, serialize_client_hello(forged), 0.0);
    EXPECT_EQ(game.client_count(), 0u);

    // Cookies expire after their window and the next (20 s at most).
    (void)game.handle_packet(spoofed, serialize_client_hello(forged), 25.0);
    EXPECT_EQ(game.client_count(), 0u);

    // The real owner of the address answers the challenge and gets a slot.
    (void)game.handle_packet(spoofed, serialize_client_hello(forged), 5.0);
    EXPECT_EQ(game.client_count(), 1u);
}

TEST(Protocol, SnapshotCarriesDroppedWeapons) {
    ose::net::WorldSnapshot snapshot;
    snapshot.dropped.push_back({7, 3, {1.0f, 2.0f, 3.0f}, 90.0f});
    ose::net::WorldSnapshot parsed;
    ASSERT_TRUE(ose::net::deserialize_snapshot(ose::net::serialize_snapshot(snapshot), parsed));
    ASSERT_EQ(parsed.dropped.size(), 1u);
    EXPECT_EQ(parsed.dropped[0].serial, 7);
    EXPECT_EQ(parsed.dropped[0].weapon, 3);
    EXPECT_FLOAT_EQ(parsed.dropped[0].position.y, 2.0f);
    ose::net::DropRequest drop;
    EXPECT_FALSE(ose::net::deserialize_drop_request(ose::net::serialize_reload_request({5}), drop))
        << "a reload packet is not a drop";
    EXPECT_TRUE(ose::net::deserialize_drop_request(ose::net::serialize_drop_request({5}), drop));
}

TEST(GameServer, DropRequestThrowsHeldGunButNotKnife) {
    GameServer game{test_config(1), test_rules(), CollisionWorld{}};
    const Endpoint player{"127.0.0.1", 9840};
    (void)connect(game, player, 0.0);
    game.tick(0.0);
    const ClientSession& s = game.sessions().front();
    ASSERT_TRUE(s.alive);
    const WeaponId pistol = s.active_weapon_id();
    deliver(game, player, serialize_drop_request({1}), 0.0);
    game.tick(0.0);
    EXPECT_EQ(s.weapon_in(WeaponSlot::secondary), kNoWeapon);
    EXPECT_EQ(s.active_slot, WeaponSlot::melee);
    ASSERT_EQ(game.dropped_weapons().items().size(), 1u);
    EXPECT_EQ(game.dropped_weapons().items()[0].weapon, pistol);
    EXPECT_EQ(game.build_snapshot().dropped.size(), 1u);
    deliver(game, player, serialize_drop_request({2}), 0.0);
    game.tick(0.0);
    EXPECT_EQ(s.weapon_in(WeaponSlot::melee), default_melee(static_cast<uint8_t>(s.team)))
        << "knife stays";
    EXPECT_EQ(game.dropped_weapons().items().size(), 1u);
    EXPECT_TRUE(game.match().bomb().dropped)
        << "the second drop, with the knife out, drops the bomb";
    EXPECT_FALSE(game.match().find_player(1)->has_bomb);
}

TEST(GameServer, AnotherTerroristPicksUpADroppedBomb) {
    GameServerConfig config = test_config(3);
    config.terrorist_spawns = {{{0.0f, 0.0f, 0.0f}, 0.0f}, {{20.0f, 0.0f, 0.0f}, 0.0f}};
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint carrier{"127.0.0.1", 9910};
    const Endpoint ct{"127.0.0.1", 9911};
    const Endpoint other{"127.0.0.1", 9912};
    (void)connect(game, carrier, 0.0);
    (void)connect(game, ct, 0.0);
    (void)connect(game, other, 0.0);
    game.tick(0.0);

    ASSERT_EQ(game.match().find_player(1)->team, game::Team::terrorists);
    ASSERT_EQ(game.match().find_player(3)->team, game::Team::terrorists);
    ASSERT_TRUE(game.match().find_player(1)->has_bomb);
    EXPECT_TRUE(game.build_snapshot().players[0].has_bomb);

    deliver(game, carrier, serialize_drop_request({1}), 0.0);
    game.tick(0.0);
    EXPECT_TRUE(game.match().find_player(1)->has_bomb);

    deliver(game, carrier, serialize_drop_request({2}), 0.0);
    game.tick(0.0);
    EXPECT_FALSE(game.match().find_player(1)->has_bomb);
    EXPECT_TRUE(game.match().find_player(3)->has_bomb);
    EXPECT_FALSE(game.match().bomb().dropped);

    bool other_has_bomb = false;
    for (const PlayerSnapshot& player : game.build_snapshot().players) {
        if (player.player_id == 3) {
            other_has_bomb = player.has_bomb;
        }
    }
    EXPECT_TRUE(other_has_bomb);
}

TEST(GameServer, CarrierDeathDropsTheBombAtTheBody) {
    WeaponDef killer = weapon_def(*find_weapon("rifle"));
    killer.id = "test_bomb_kill";
    killer.name = "Test Bomb Kill";
    killer.team = WeaponTeam::defenders;
    killer.damage = 400;
    killer.pellets = 1;
    killer.first_shot_spread = 0.0f;
    killer.spread_per_shot = 0.0f;
    killer.moving_inaccuracy = 0.0f;
    killer.jumping_inaccuracy = 0.0f;
    (void)add_weapon(killer);

    GameServerConfig config = test_config(2);
    config.match_config.starting_money = 16000;
    config.counter_terrorist_spawn = {40.0f, 0.0f, 0.0f};
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint terrorist{"127.0.0.1", 9920};
    const Endpoint defender{"127.0.0.1", 9921};
    (void)connect(game, terrorist, 0.0);
    (void)connect(game, defender, 0.0);
    game.tick(0.0);
    ASSERT_TRUE(game.match().find_player(1)->has_bomb);

    const WeaponId weapon = *find_weapon("test_bomb_kill");
    deliver(game, defender, serialize_buy_request({1, weapon}), 0.0);
    ASSERT_EQ(session_by_id(game, 2)->active_weapon_id(), weapon);
    wait_for_draw(game);
    send_still_input(game, defender, 1);

    const ClientSession* shooter = session_by_id(game, 2);
    const ClientSession* victim = session_by_id(game, 1);
    ShotRequest shot;
    shot.sequence = 1;
    shot.client_tick = 1;
    shot.origin = shooter->state.position + Vec3{0.0f, 0.0f, 64.0f};
    shot.direction = normalized(victim->state.position + Vec3{0.0f, 0.0f, 36.0f} - shot.origin);
    shot.weapon_id = weapon;
    deliver(game, defender, serialize_shot_request(shot), 0.0);
    game.tick(0.0);

    EXPECT_EQ(shooter->shots_rejected, 0u);
    EXPECT_FALSE(victim->alive);
    EXPECT_TRUE(game.match().bomb().dropped);
    EXPECT_FALSE(game.match().find_player(1)->has_bomb);
    EXPECT_NEAR(game.match().bomb().position.x, victim->state.position.x, 0.01f);
    EXPECT_NEAR(game.match().bomb().position.y, victim->state.position.y, 0.01f);
    EXPECT_TRUE(game.build_snapshot().bomb.dropped);
}

TEST(GameServer, DefuseHoldTakesTenSecondsAndAKitHalvesIt) {
    GameServerConfig bare = test_config(2);
    bare.match_config.defuse_time = 0.25; // 32 ticks at 128 Hz
    bare.match_config.defuse_time_kit = 0.125;
    GameServer game{bare, test_rules(), CollisionWorld{}};
    const Endpoint terrorist{"127.0.0.1", 9950};
    const Endpoint defender{"127.0.0.1", 9951};
    (void)connect(game, terrorist, 0.0);
    (void)connect(game, defender, 0.0);
    game.tick(0.0);
    hold_use(game, terrorist, 1);
    ASSERT_TRUE(game.match().bomb().planted);

    DefuseRequest packet;
    packet.sequence = 1;
    deliver(game, defender, serialize_defuse_request(packet), 0.0);
    EXPECT_FALSE(game.match().bomb().defused);
    EXPECT_EQ(session_by_id(game, 2)->actions_rejected, 1u);

    for (uint32_t tick = 1; tick <= 16; ++tick) {
        hold_use(game, defender, tick);
    }
    EXPECT_FALSE(game.match().bomb().defused);
    EXPECT_NEAR(game.build_snapshot().bomb.defuse_progress, 0.5f, 0.02f);

    InputCommand release = input_command(17, 17, {});
    deliver(game, defender, serialize_input_command(release), 0.0);
    game.tick(0.0);
    EXPECT_FLOAT_EQ(game.build_snapshot().bomb.defuse_progress, 0.0f);

    for (uint32_t tick = 18; tick <= 28; ++tick) {
        hold_use(game, defender, tick);
    }
    hold_use(game, defender, 29, {1.0f, 0.0f, 0.0f});
    EXPECT_FALSE(game.match().bomb().defused);
    EXPECT_FLOAT_EQ(game.build_snapshot().bomb.defuse_progress, 0.0f);

    for (uint32_t tick = 30; tick <= 61; ++tick) {
        hold_use(game, defender, tick);
    }
    EXPECT_TRUE(game.match().bomb().defused);
    EXPECT_EQ(game.match().score(game::Team::counter_terrorists), 1);

    GameServerConfig with_kit = bare;
    with_kit.match_config.starting_money = 800;
    GameServer kitted{with_kit, test_rules(), CollisionWorld{}};
    const Endpoint terrorist_b{"127.0.0.1", 9952};
    const Endpoint defender_b{"127.0.0.1", 9953};
    (void)connect(kitted, terrorist_b, 0.0);
    (void)connect(kitted, defender_b, 0.0);
    kitted.tick(0.0);
    deliver(kitted, defender_b, serialize_buy_request({1, kBuyDefuseKit}), 0.0);
    ASSERT_TRUE(session_by_id(kitted, 2)->has_defuse_kit);
    hold_use(kitted, terrorist_b, 1);
    ASSERT_TRUE(kitted.match().bomb().planted);
    for (uint32_t tick = 1; tick <= 8; ++tick) {
        hold_use(kitted, defender_b, tick);
    }
    EXPECT_FALSE(kitted.match().bomb().defused);
    EXPECT_NEAR(kitted.build_snapshot().bomb.defuse_progress, 0.5f, 0.02f);
    for (uint32_t tick = 9; tick <= 16; ++tick) {
        hold_use(kitted, defender_b, tick);
    }
    EXPECT_TRUE(kitted.match().bomb().defused);
}

TEST(GameServer, DefuseKitCosts400AndIsLostOnDeath) {
    WeaponDef killer = weapon_def(*find_weapon("rifle"));
    killer.id = "test_kit_kill";
    killer.name = "Test Kit Kill";
    killer.team = WeaponTeam::both;
    killer.price = 0;
    killer.damage = 400;
    killer.pellets = 1;
    killer.first_shot_spread = 0.0f;
    killer.spread_per_shot = 0.0f;
    killer.moving_inaccuracy = 0.0f;
    killer.jumping_inaccuracy = 0.0f;
    (void)add_weapon(killer);

    GameServerConfig config = test_config(2);
    config.match_config.starting_money = 800;
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint terrorist{"127.0.0.1", 9960};
    const Endpoint defender{"127.0.0.1", 9961};
    (void)connect(game, terrorist, 0.0);
    (void)connect(game, defender, 0.0);
    game.tick(0.0);

    deliver(game, terrorist, serialize_buy_request({1, kBuyDefuseKit}), 0.0);
    EXPECT_FALSE(session_by_id(game, 1)->has_defuse_kit);
    EXPECT_EQ(game.match().find_player(1)->money, 800);
    EXPECT_EQ(session_by_id(game, 1)->actions_rejected, 1u);

    deliver(game, defender, serialize_buy_request({1, kBuyDefuseKit}), 0.0);
    EXPECT_TRUE(session_by_id(game, 2)->has_defuse_kit);
    EXPECT_EQ(game.match().find_player(2)->money, 400);
    bool shown = false;
    for (const PlayerSnapshot& player : game.build_snapshot().players) {
        if (player.player_id == 2) {
            shown = player.has_defuse_kit;
        }
    }
    EXPECT_TRUE(shown);

    deliver(game, defender, serialize_buy_request({2, kBuyDefuseKit}), 0.0);
    EXPECT_EQ(game.match().find_player(2)->money, 400);
    EXPECT_EQ(session_by_id(game, 2)->actions_rejected, 1u);

    const WeaponId weapon = *find_weapon("test_kit_kill");
    deliver(game, terrorist, serialize_buy_request({2, weapon}), 0.0);
    ASSERT_EQ(session_by_id(game, 1)->active_weapon_id(), weapon);
    wait_for_draw(game);
    send_still_input(game, terrorist, 1);
    const ClientSession* shooter = session_by_id(game, 1);
    const ClientSession* victim = session_by_id(game, 2);
    ShotRequest shot;
    shot.sequence = 1;
    shot.client_tick = 1;
    shot.origin = shooter->state.position + Vec3{0.0f, 0.0f, 64.0f};
    shot.direction = normalized(victim->state.position + Vec3{0.0f, 0.0f, 36.0f} - shot.origin);
    shot.weapon_id = weapon;
    deliver(game, terrorist, serialize_shot_request(shot), 0.0);
    game.tick(0.0);
    EXPECT_FALSE(session_by_id(game, 2)->alive);
    EXPECT_FALSE(session_by_id(game, 2)->has_defuse_kit);

    GameServerConfig survive = test_config(2);
    survive.match_config.starting_money = 800;
    survive.match_config.bomb_timer = 0.05;
    survive.match_config.round_end_delay = 0.05;
    GameServer lived{survive, test_rules(), CollisionWorld{}};
    const Endpoint terrorist_b{"127.0.0.1", 9962};
    const Endpoint defender_b{"127.0.0.1", 9963};
    (void)connect(lived, terrorist_b, 0.0);
    (void)connect(lived, defender_b, 0.0);
    lived.tick(0.0);
    deliver(lived, defender_b, serialize_buy_request({1, kBuyDefuseKit}), 0.0);
    ASSERT_TRUE(session_by_id(lived, 2)->has_defuse_kit);
    hold_use(lived, terrorist_b, 1);
    ASSERT_TRUE(lived.match().bomb().planted);
    for (int i = 0; i < 40; ++i) {
        lived.tick(0.0);
    }
    EXPECT_EQ(lived.match().round_number(), 2u);
    EXPECT_TRUE(session_by_id(lived, 2)->alive);
    EXPECT_TRUE(session_by_id(lived, 2)->has_defuse_kit);
}

TEST(GameServer, KevlarDoesNotCoverTheHead) {
    WeaponDef gun = weapon_def(*find_weapon("rifle"));
    gun.id = "test_helmet_gun";
    gun.name = "Test Helmet Gun";
    gun.team = WeaponTeam::both;
    gun.price = 0;
    gun.damage = 30;
    gun.armor_penetration = 0.5f;
    gun.pellets = 1;
    gun.hit_multipliers = {4.0f, 1.0f, 1.25f, 0.75f};
    gun.first_shot_spread = 0.0f;
    gun.spread_per_shot = 0.0f;
    gun.moving_inaccuracy = 0.0f;
    gun.jumping_inaccuracy = 0.0f;
    gun.recoil_pattern.clear();
    (void)add_weapon(gun);
    const WeaponId weapon = *find_weapon("test_helmet_gun");

    GameServerConfig prices_config = test_config(1);
    prices_config.match_config.starting_money = 2000;
    GameServer prices{prices_config, test_rules(), CollisionWorld{}};
    const Endpoint buyer{"127.0.0.1", 9970};
    (void)connect(prices, buyer, 0.0);
    deliver(prices, buyer, serialize_buy_request({1, kBuyBodyArmor}), 0.0);
    EXPECT_FLOAT_EQ(prices.sessions().front().armor, 100.0f);
    EXPECT_FALSE(prices.sessions().front().helmet);
    EXPECT_EQ(prices.match().find_player(1)->money, 2000 - 650);
    deliver(prices, buyer, serialize_buy_request({2, kBuyBodyArmor}), 0.0);
    EXPECT_EQ(prices.sessions().front().actions_rejected, 1u);
    EXPECT_EQ(prices.match().find_player(1)->money, 1350);
    deliver(prices, buyer, serialize_buy_request({3, kBuyKevlarHelmet}), 0.0);
    EXPECT_TRUE(prices.sessions().front().helmet);
    EXPECT_FLOAT_EQ(prices.sessions().front().armor, 100.0f);
    EXPECT_EQ(prices.match().find_player(1)->money, 1350 - 350);
    EXPECT_TRUE(prices.build_snapshot().players[0].helmet);
    deliver(prices, buyer, serialize_buy_request({4, kBuyKevlarHelmet}), 0.0);
    EXPECT_EQ(prices.sessions().front().actions_rejected, 2u);
    EXPECT_EQ(prices.match().find_player(1)->money, 1000);

    GameServerConfig fresh_config = prices_config;
    GameServer fresh{fresh_config, test_rules(), CollisionWorld{}};
    const Endpoint fresh_buyer{"127.0.0.1", 9971};
    (void)connect(fresh, fresh_buyer, 0.0);
    deliver(fresh, fresh_buyer, serialize_buy_request({1, kBuyKevlarHelmet}), 0.0);
    EXPECT_TRUE(fresh.sessions().front().helmet);
    EXPECT_EQ(fresh.match().find_player(1)->money, 2000 - 1000);

    const auto shoot_head = [weapon](GameServer& game, const Endpoint& from, uint32_t tick) {
        wait_for_draw(game);
        send_still_input(game, from, tick);
        const ClientSession* shooter = session_by_id(game, 1);
        ShotRequest shot;
        shot.sequence = 1;
        shot.client_tick = tick;
        shot.origin = shooter->state.position + Vec3{0.0f, 0.0f, 64.0f};
        shot.direction = {1.0f, 0.0f, 0.0f};
        shot.weapon_id = weapon;
        deliver(game, from, serialize_shot_request(shot), 0.0);
        game.tick(0.0);
    };

    GameServerConfig fight_config = test_config(2);
    fight_config.match_config.starting_money = 2000;
    GameServer bare{fight_config, test_rules(), CollisionWorld{}};
    const Endpoint bare_t{"127.0.0.1", 9972};
    const Endpoint bare_ct{"127.0.0.1", 9973};
    (void)connect(bare, bare_t, 0.0);
    (void)connect(bare, bare_ct, 0.0);
    bare.tick(0.0);
    deliver(bare, bare_ct, serialize_buy_request({1, kBuyBodyArmor}), 0.0);
    deliver(bare, bare_t, serialize_buy_request({1, weapon}), 0.0);
    ASSERT_EQ(session_by_id(bare, 1)->active_weapon_id(), weapon);
    shoot_head(bare, bare_t, 1);
    EXPECT_EQ(session_by_id(bare, 1)->shots_rejected, 0u);
    EXPECT_FALSE(session_by_id(bare, 2)->alive);
    EXPECT_FLOAT_EQ(session_by_id(bare, 2)->armor, 100.0f);

    GameServer covered{fight_config, test_rules(), CollisionWorld{}};
    const Endpoint helm_t{"127.0.0.1", 9974};
    const Endpoint helm_ct{"127.0.0.1", 9975};
    (void)connect(covered, helm_t, 0.0);
    (void)connect(covered, helm_ct, 0.0);
    covered.tick(0.0);
    deliver(covered, helm_ct, serialize_buy_request({1, kBuyKevlarHelmet}), 0.0);
    ASSERT_TRUE(session_by_id(covered, 2)->helmet);
    deliver(covered, helm_t, serialize_buy_request({1, weapon}), 0.0);
    shoot_head(covered, helm_t, 1);
    EXPECT_EQ(session_by_id(covered, 1)->shots_rejected, 0u);
    EXPECT_TRUE(session_by_id(covered, 2)->alive);
    EXPECT_NEAR(session_by_id(covered, 2)->health, 10.0f, 0.1f);
    EXPECT_NEAR(session_by_id(covered, 2)->armor, 85.0f, 0.1f);
    EXPECT_TRUE(session_by_id(covered, 2)->helmet);
}

TEST(GameServer, SpectateDropsTheBombAndFollowsTheLiving) {
    WeaponDef gun = weapon_def(*find_weapon("rifle"));
    gun.id = "test_spec_kill";
    gun.name = "Test Spec Kill";
    gun.team = WeaponTeam::both;
    gun.price = 0;
    gun.damage = 400;
    gun.pellets = 1;
    gun.first_shot_spread = 0.0f;
    gun.spread_per_shot = 0.0f;
    gun.moving_inaccuracy = 0.0f;
    gun.jumping_inaccuracy = 0.0f;
    gun.recoil_pattern.clear();
    (void)add_weapon(gun);
    const WeaponId weapon = *find_weapon("test_spec_kill");

    GameServerConfig live = test_config(2);
    GameServer game{live, test_rules(), CollisionWorld{}};
    const Endpoint terrorist{"127.0.0.1", 9980};
    const Endpoint defender{"127.0.0.1", 9981};
    (void)connect(game, terrorist, 0.0);
    (void)connect(game, defender, 0.0);
    game.tick(0.0);
    ASSERT_TRUE(game.match().find_player(1)->has_bomb);

    deliver(game, terrorist, serialize_team_request({1, kTeamSpectateNext}), 0.0);
    EXPECT_EQ(session_by_id(game, 1)->actions_rejected, 1u);
    EXPECT_EQ(session_by_id(game, 1)->spectate_target, 0u);

    deliver(game, terrorist, serialize_team_request({2, kTeamSpectate}), 0.0);
    EXPECT_EQ(session_by_id(game, 1)->team, game::Team::none);
    EXPECT_FALSE(session_by_id(game, 1)->alive);
    EXPECT_TRUE(game.match().bomb().dropped);
    EXPECT_EQ(game.match().score(game::Team::counter_terrorists), 1);
    EXPECT_EQ(session_by_id(game, 1)->spectate_target, 2u);
    EXPECT_EQ(game.build_snapshot().players[0].spectate_target, 2u);

    deliver(game, terrorist, serialize_team_request({3, 9}), 0.0);
    EXPECT_EQ(session_by_id(game, 1)->actions_rejected, 1u);

    GameServerConfig freeze = test_config(1);
    freeze.match_config.freeze_time = 1000.0;
    GameServer switching{freeze, test_rules(), CollisionWorld{}};
    const Endpoint solo{"127.0.0.1", 9982};
    (void)connect(switching, solo, 0.0);
    EXPECT_EQ(switching.sessions().front().team, game::Team::terrorists);
    deliver(switching, solo, serialize_team_request({1, kTeamCounterTerrorist}), 0.0);
    EXPECT_EQ(switching.sessions().front().team, game::Team::counter_terrorists);
    EXPECT_TRUE(switching.sessions().front().alive);
    EXPECT_NEAR(switching.sessions().front().state.position.x, 50.0f, 0.01f);

    GameServerConfig trio_config = test_config(3);
    trio_config.terrorist_spawns = {{{0.0f, 0.0f, 0.0f}, 0.0f}, {{0.0f, 200.0f, 0.0f}, 0.0f}};
    trio_config.match_config.starting_money = 0;
    GameServer trio{trio_config, test_rules(), CollisionWorld{}};
    const Endpoint first{"127.0.0.1", 9983};
    const Endpoint ct{"127.0.0.1", 9984};
    const Endpoint second{"127.0.0.1", 9985};
    (void)connect(trio, first, 0.0);
    (void)connect(trio, ct, 0.0);
    (void)connect(trio, second, 0.0);
    trio.tick(0.0);
    ASSERT_EQ(session_by_id(trio, 3)->team, game::Team::terrorists);
    deliver(trio, ct, serialize_buy_request({1, weapon}), 0.0);
    wait_for_draw(trio);
    send_still_input(trio, ct, 1);
    const ClientSession* shooter = session_by_id(trio, 2);
    ShotRequest shot;
    shot.sequence = 1;
    shot.client_tick = 1;
    shot.origin = shooter->state.position + Vec3{0.0f, 0.0f, 64.0f};
    shot.direction = {-1.0f, 0.0f, 0.0f};
    shot.weapon_id = weapon;
    deliver(trio, ct, serialize_shot_request(shot), 0.0);
    trio.tick(0.0);
    EXPECT_FALSE(session_by_id(trio, 1)->alive);
    EXPECT_EQ(session_by_id(trio, 1)->spectate_target, 3u);
}

TEST(GameServer, PlantHoldCancelsOnReleaseAndMovement) {
    GameServerConfig config = test_config(1);
    config.match_config.plant_time = 0.25; // 32 ticks at 128 Hz
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint terrorist{"127.0.0.1", 9940};
    (void)connect(game, terrorist, 0.0);
    game.tick(0.0);

    PlantRequest packet;
    packet.sequence = 1;
    packet.position = {0.0f, 0.0f, 0.0f};
    deliver(game, terrorist, serialize_plant_request(packet), 0.0);
    EXPECT_FALSE(game.match().bomb().planted);
    EXPECT_EQ(game.sessions().front().actions_rejected, 1u);

    for (uint32_t tick = 1; tick <= 16; ++tick) {
        hold_use(game, terrorist, tick);
    }
    EXPECT_FALSE(game.match().bomb().planted);
    EXPECT_NEAR(game.build_snapshot().bomb.plant_progress, 0.5f, 0.02f);

    InputCommand release = input_command(17, 17, {});
    deliver(game, terrorist, serialize_input_command(release), 0.0);
    game.tick(0.0);
    EXPECT_FLOAT_EQ(game.build_snapshot().bomb.plant_progress, 0.0f);

    for (uint32_t tick = 18; tick <= 28; ++tick) {
        hold_use(game, terrorist, tick);
    }
    hold_use(game, terrorist, 29, {1.0f, 0.0f, 0.0f});
    EXPECT_FALSE(game.match().bomb().planted);
    EXPECT_FLOAT_EQ(game.build_snapshot().bomb.plant_progress, 0.0f);

    for (uint32_t tick = 30; tick <= 61; ++tick) {
        hold_use(game, terrorist, tick);
    }
    EXPECT_TRUE(game.match().bomb().planted);
    EXPECT_FLOAT_EQ(game.match().bomb().position.x, game.sessions().front().state.position.x);
}

TEST(GameServer, CarrierTimeoutLeavesTheBombOnTheGround) {
    GameServerConfig config = test_config(2);
    config.client_timeout_seconds = 0.5;
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint terrorist{"127.0.0.1", 9930};
    const Endpoint defender{"127.0.0.1", 9931};
    (void)connect(game, terrorist, 0.0);
    (void)connect(game, defender, 0.0);
    game.tick(0.0);
    ASSERT_TRUE(game.match().find_player(1)->has_bomb);
    deliver(game, defender, serialize_input_command(input_command(1, 1)), 1.0);

    game.tick(1.0);
    EXPECT_EQ(game.client_count(), 1u);
    EXPECT_EQ(game.match().find_player(1), nullptr);
    EXPECT_TRUE(game.match().bomb().dropped);
    EXPECT_NEAR(game.match().bomb().position.x, 0.0f, 0.01f);
}

// A stall (no inputs arriving) followed by a burst must not leave a standing input delay: the
// server runs an extra queued input per tick until the backlog is back to its target.
TEST(GameServer, InputBacklogAfterAStallDrains) {
    GameServer game{test_config(1), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 9000};
    (void)connect(game, endpoint, 0.0);
    for (int i = 0; i < 20; ++i) { // 20 ticks with nothing received
        game.tick(0.0);
    }
    for (uint32_t i = 1; i <= 20; ++i) { // then all 20 arrive at once
        deliver(game, endpoint, serialize_input_command(input_command(i, i)), 0.0);
    }
    for (int i = 0; i < 12; ++i) {
        game.tick(0.0);
    }
    // One input per tick would have run 12; draining runs up to two per tick.
    EXPECT_GT(game.sessions().front().last_processed_command, 12u);
    EXPECT_LE(game.sessions().front().commands.size(), 2u);
}

// Speed-hack guard: a client sending two inputs per tick moves no farther than an honest client
// (one per tick) beyond the fixed catch-up credit of 16 inputs.
TEST(GameServer, FastInputStreamCannotOutrunTheTickRate) {
    const auto distance = [](int inputs_per_tick) {
        GameServer game{test_config(1), test_rules(), CollisionWorld{}};
        const Endpoint endpoint{"127.0.0.1", 9000};
        (void)connect(game, endpoint, 0.0);
        uint32_t sequence = 0;
        for (int tick = 0; tick < 256; ++tick) {
            for (int k = 0; k < inputs_per_tick; ++k) {
                ++sequence;
                deliver(game, endpoint, serialize_input_command(input_command(sequence, sequence)),
                        0.0);
            }
            game.tick(0.0);
        }
        return game.sessions().front().state.position.x;
    };
    const float honest = distance(1);
    ASSERT_GT(honest, 400.0f);
    EXPECT_LE(distance(2), honest + 16.0f * 250.0f / 128.0f + 0.5f);
}

TEST(GameServer, ObjectiveBotLooksOnlyAlongAClearSightline) {
    GameServerConfig open = test_config(1);
    open.bombsite = {{-40.0f, 300.0f, 0.0f}, {40.0f, 380.0f, 72.0f}};
    open.terrorist_spawn = {0.0f, 0.0f, 0.0f};
    GameServer clear{open, test_rules(), CollisionWorld{}};
    ASSERT_NE(clear.add_bot(game::Team::terrorists, "Looker", true), 0u);
    clear.tick(0.0);
    clear.tick(0.0);
    EXPECT_NEAR(clear.sessions().front().last_yaw_degrees, 90.0f, 1.0f);

    GameServerConfig blocked = open;
    StaticMaterialBox wall;
    wall.box = {{-80.0f, 40.0f, 0.0f}, {80.0f, 80.0f, 200.0f}};
    blocked.combat_walls.push_back(wall);
    GameServer blind{blocked, test_rules(), CollisionWorld{}};
    ASSERT_NE(blind.add_bot(game::Team::terrorists, "Looker", true), 0u);
    blind.tick(0.0);
    blind.tick(0.0);
    EXPECT_NEAR(blind.sessions().front().last_yaw_degrees, 0.0f, 1.0f);
    EXPECT_GT(blind.sessions().front().state.position.y, 0.0f); // still walks
}

TEST(GameServer, DisconnectDropsTheBombAndCanEndTheRound) {
    GameServerConfig live = test_config(2);
    GameServer game{live, test_rules(), CollisionWorld{}};
    const Endpoint terrorist{"127.0.0.1", 9960};
    const Endpoint defender{"127.0.0.1", 9961};
    (void)connect(game, terrorist, 0.0);
    (void)connect(game, defender, 0.0);
    game.tick(0.0);
    ASSERT_TRUE(game.match().find_player(1)->has_bomb);

    deliver(game, terrorist, serialize_disconnect({7}), 0.0);
    EXPECT_EQ(game.client_count(), 1u);
    EXPECT_EQ(game.match().find_player(1), nullptr);
    EXPECT_TRUE(game.match().bomb().dropped);
    EXPECT_EQ(game.match().score(game::Team::counter_terrorists), 1);
    EXPECT_EQ(game.match().end_reason(), game::RoundEndReason::elimination_counter_terrorists);
    EXPECT_FALSE(game.dropped_weapons().items().empty());

    deliver(game, terrorist, serialize_disconnect({8}), 0.0);
    EXPECT_EQ(game.client_count(), 1u);
    EXPECT_EQ(game.match().score(game::Team::counter_terrorists), 1);

    const Endpoint stranger{"127.0.0.1", 9962};
    deliver(game, stranger, serialize_disconnect({1}), 0.0);
    EXPECT_EQ(game.client_count(), 1u);

    GameServerConfig freeze = test_config(2);
    freeze.match_config.freeze_time = 1000.0;
    GameServer waiting{freeze, test_rules(), CollisionWorld{}};
    const Endpoint waiting_t{"127.0.0.1", 9963};
    const Endpoint waiting_ct{"127.0.0.1", 9964};
    (void)connect(waiting, waiting_t, 0.0);
    (void)connect(waiting, waiting_ct, 0.0);
    deliver(waiting, waiting_t, serialize_disconnect({1}), 0.0);
    EXPECT_EQ(waiting.client_count(), 1u);
    EXPECT_TRUE(waiting.match().bomb().dropped);
    EXPECT_EQ(waiting.match().score(game::Team::counter_terrorists), 0);
    EXPECT_EQ(waiting.match().phase(), game::RoundPhase::freeze_time);
}

TEST(GameServer, OfflineBotsWinByPlantDefuseEliminationAndTime) {
    GameServerConfig planted = test_config(2);
    planted.match_config.bomb_timer = planted.tick_seconds * 2.0;
    GameServer explosion{planted, test_rules(), CollisionWorld{}};
    ASSERT_NE(explosion.add_bot(game::Team::terrorists, "Planter", true), 0u);
    for (int i = 0; i < 4; ++i) {
        explosion.tick(0.0);
    }
    EXPECT_TRUE(explosion.match().bomb().exploded);
    EXPECT_EQ(explosion.match().score(game::Team::terrorists), 1);
    EXPECT_EQ(explosion.match().end_reason(), game::RoundEndReason::bomb_exploded);

    GameServerConfig defuse_config = test_config(2);
    defuse_config.counter_terrorist_spawn = {0.0f, 20.0f, 0.0f};
    GameServer defusal{defuse_config, test_rules(), CollisionWorld{}};
    ASSERT_NE(defusal.add_bot(game::Team::terrorists, "Planter", true), 0u);
    ASSERT_NE(defusal.add_bot(game::Team::counter_terrorists, "Defuser", true), 0u);
    bool defused = false;
    for (int i = 0; i < 8 && !defused; ++i) {
        defusal.tick(0.0);
        defused = defusal.match().bomb().defused;
    }
    EXPECT_TRUE(defused);
    EXPECT_EQ(defusal.match().score(game::Team::counter_terrorists), 1);
    EXPECT_EQ(defusal.match().end_reason(), game::RoundEndReason::bomb_defused);

    GameServerConfig clock = test_config(2);
    clock.match_config.round_time = clock.tick_seconds;
    GameServer expired{clock, test_rules(), CollisionWorld{}};
    ASSERT_NE(expired.add_bot(game::Team::terrorists, "IdleT", false), 0u);
    ASSERT_NE(expired.add_bot(game::Team::counter_terrorists, "IdleCT", false), 0u);
    expired.tick(0.0);
    expired.tick(0.0);
    EXPECT_FALSE(expired.match().bomb().planted);
    EXPECT_EQ(expired.match().score(game::Team::counter_terrorists), 1);
    EXPECT_EQ(expired.match().end_reason(), game::RoundEndReason::time_expired);

    WeaponDef gun = weapon_def(*find_weapon("rifle"));
    gun.id = "test_bot_kill";
    gun.name = "Test Bot Kill";
    gun.team = WeaponTeam::both;
    gun.price = 0;
    gun.damage = 400;
    gun.pellets = 1;
    gun.first_shot_spread = 0.0f;
    gun.spread_per_shot = 0.0f;
    gun.moving_inaccuracy = 0.0f;
    gun.jumping_inaccuracy = 0.0f;
    gun.recoil_pattern.clear();
    (void)add_weapon(gun);
    const WeaponId weapon = *find_weapon("test_bot_kill");

    GameServerConfig fight = test_config(2);
    fight.match_config.starting_money = 0;
    GameServer duel{fight, test_rules(), CollisionWorld{}};
    ASSERT_EQ(duel.add_bot(game::Team::terrorists, "Target", false), 1u);
    const Endpoint human{"127.0.0.1", 9965};
    (void)connect(duel, human, 0.0);
    ASSERT_EQ(session_by_id(duel, 2)->team, game::Team::counter_terrorists);
    duel.tick(0.0);
    deliver(duel, human, serialize_buy_request({1, weapon}), 0.0);
    ASSERT_EQ(session_by_id(duel, 2)->active_weapon_id(), weapon);
    wait_for_draw(duel);
    send_still_input(duel, human, 1);
    ShotRequest shot;
    shot.sequence = 1;
    shot.client_tick = 1;
    shot.origin = session_by_id(duel, 2)->state.position + Vec3{0.0f, 0.0f, 64.0f};
    shot.direction = {-1.0f, 0.0f, 0.0f};
    shot.weapon_id = weapon;
    deliver(duel, human, serialize_shot_request(shot), 0.0);
    duel.tick(0.0);
    EXPECT_EQ(session_by_id(duel, 2)->shots_rejected, 0u);
    EXPECT_FALSE(session_by_id(duel, 1)->alive);
    EXPECT_EQ(duel.match().score(game::Team::counter_terrorists), 1);
    EXPECT_EQ(duel.match().end_reason(), game::RoundEndReason::elimination_counter_terrorists);
}

TEST(ListenServer, RepliesToAHello) {
    ListenServer server{test_config(4), test_rules(), CollisionWorld{}};
    ASSERT_NE(server.add_bot(game::Team::terrorists, "Planter", true), 0u);
    std::string error;
    ASSERT_TRUE(server.start(error)) << error;
    ASSERT_NE(server.port(), 0);

    UdpSocket socket;
    ASSERT_TRUE(socket.open(error)) << error;
    ASSERT_TRUE(socket.set_non_blocking(error)) << error;
    const Endpoint dest{"127.0.0.1", server.port()};
    ASSERT_TRUE(socket.send_to(dest, serialize_client_hello({}), error)) << error;

    bool saw = false;
    for (int i = 0; i < 40 && !saw; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        for (const ReceivedDatagram& packet : socket.receive_all(&error)) {
            const auto type = peek_packet_type(packet.data);
            if (type == PacketType::server_challenge || type == PacketType::server_welcome) {
                saw = true;
            }
        }
    }
    EXPECT_TRUE(saw);
    server.stop();
}

TEST(GameServer, CannotFireOrThrowWhilePlanting) {
    GameServerConfig config = test_config(2);
    config.match_config.plant_time = 1.0;
    config.bombsite = {{-40.0f, -40.0f, 0.0f}, {40.0f, 40.0f, 72.0f}};
    config.terrorist_spawn = {0.0f, 0.0f, 0.0f};
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint planter{"127.0.0.1", 9970};
    const Endpoint defender{"127.0.0.1", 9971};
    (void)connect(game, planter, 0.0);
    (void)connect(game, defender, 0.0);
    game.tick(0.0);
    deliver(game, planter, serialize_buy_request({1, grenade_buy_code(GrenadeType::he)}), 0.0);
    wait_for_draw(game);

    // Hold use while standing still on bombsite so plant_seconds > 0.
    InputCommand hold = input_command(1, 1, {});
    hold.use = true;
    deliver(game, planter, serialize_input_command(hold), 0.0);
    game.tick(0.0);
    ASSERT_GT(session_by_id(game, 1)->plant_seconds, 0.0);

    ShotRequest shot;
    shot.sequence = 1;
    shot.client_tick = 1;
    shot.origin = session_by_id(game, 1)->state.position + Vec3{0.0f, 0.0f, 64.0f};
    shot.direction = {1.0f, 0.0f, 0.0f};
    shot.weapon_id = session_by_id(game, 1)->active_weapon_id();
    deliver(game, planter, serialize_shot_request(shot), 0.0);

    ThrowRequest grenade;
    grenade.sequence = 1;
    grenade.client_tick = 1;
    grenade.grenade = static_cast<uint8_t>(GrenadeType::he);
    grenade.direction = {1.0f, 0.0f, 0.0f};
    deliver(game, planter, serialize_throw_request(grenade), 0.0);
    game.tick(0.0);

    EXPECT_EQ(session_by_id(game, 1)->shots_accepted, 0u);
    EXPECT_EQ(session_by_id(game, 1)->shots_rejected, 1u);
    EXPECT_EQ(session_by_id(game, 1)->throws_accepted, 0u);
    EXPECT_EQ(session_by_id(game, 1)->throws_rejected, 1u);
}

TEST(GameServer, CombatBotBuysRifleAndEngagesVisibleEnemy) {
    GameServerConfig config = test_config(2);
    config.match_config.freeze_time = config.tick_seconds * 4.0;
    config.match_config.starting_money = 5000;
    config.terrorist_spawn = {0.0f, 0.0f, 0.0f};
    config.counter_terrorist_spawn = {300.0f, 0.0f, 0.0f};
    config.bombsite = {{800.0f, 800.0f, 0.0f}, {900.0f, 900.0f, 72.0f}};
    GameServer game{config, test_rules(), CollisionWorld{}};

    const uint32_t bot_id = game.add_bot(game::Team::terrorists, "Fighter", true, true);
    ASSERT_NE(bot_id, 0u);
    ASSERT_NE(game.add_bot(game::Team::counter_terrorists, "Dummy", false, false), 0u);

    // Step through freeze time and weapon deploy (1.0 s) into live combat.
    for (int i = 0; i < 256; ++i) {
        game.tick(0.0);
    }
    const ClientSession* bot = session_by_id(game, bot_id);
    ASSERT_NE(bot, nullptr);
    const std::optional<WeaponId> ak = find_weapon("galil");
    ASSERT_TRUE(ak.has_value());
    EXPECT_EQ(bot->weapon_in(WeaponSlot::primary), *ak);
    EXPECT_GT(bot->shots_accepted, 0u);
    const ClientSession* dummy = session_by_id(game, 2);
    ASSERT_NE(dummy, nullptr);
    EXPECT_TRUE(!dummy->alive || dummy->health < 100.0f);
}

TEST(GameServer, BuyingWeaponInOccupiedSlotDropsPreviousWeapon) {
    GameServerConfig config = test_config(1);
    config.match_config.starting_money = 6000;
    config.match_config.freeze_time = 10.0;
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint buyer{"127.0.0.1", 9960};
    (void)connect(game, buyer, 0.0);
    game.tick(0.0);

    const std::optional<WeaponId> galil = find_weapon("galil");
    const std::optional<WeaponId> ak = find_weapon("sg553");
    ASSERT_TRUE(ak.has_value());
    ASSERT_TRUE(galil.has_value());

    deliver(game, buyer, serialize_buy_request({1, *galil}), 0.0);
    game.tick(0.0);
    EXPECT_EQ(game.sessions()[0].weapon_in(WeaponSlot::primary), *galil);
    EXPECT_TRUE(game.dropped_weapons().items().empty());

    deliver(game, buyer, serialize_buy_request({2, *ak}), 0.0);
    game.tick(0.0);
    EXPECT_EQ(game.sessions()[0].weapon_in(WeaponSlot::primary), *ak);
    ASSERT_EQ(game.dropped_weapons().items().size(), 1u);
    EXPECT_EQ(game.dropped_weapons().items()[0].weapon, *galil);
}

TEST(GameServer, CombatBotAvoidsShootingThroughWallsAndSmoke) {
    GameServerConfig config = test_config(2);
    config.match_config.freeze_time = config.tick_seconds * 2.0;
    config.match_config.starting_money = 5000;
    config.terrorist_spawn = {0.0f, 0.0f, 0.0f};
    config.counter_terrorist_spawn = {300.0f, 0.0f, 0.0f};
    config.bombsite = {{800.0f, 800.0f, 0.0f}, {900.0f, 900.0f, 72.0f}};
    config.combat_walls.push_back({{{140.0f, -120.0f, 0.0f}, {160.0f, 120.0f, 128.0f}}, {}, 0.25f});
    CollisionWorld world;
    world.add_box({{140.0f, -120.0f, 0.0f}, {160.0f, 120.0f, 128.0f}});

    GameServer game{config, test_rules(), world};
    const uint32_t bot_id = game.add_bot(game::Team::terrorists, "BlockedBot", false, true);
    ASSERT_NE(bot_id, 0u);
    ASSERT_NE(game.add_bot(game::Team::counter_terrorists, "TargetBot", false, false), 0u);

    for (int i = 0; i < 160; ++i) {
        game.tick(0.0);
    }
    const ClientSession* blocked_bot = session_by_id(game, bot_id);
    ASSERT_NE(blocked_bot, nullptr);
    EXPECT_EQ(blocked_bot->shots_accepted, 0u) << "wall must block bot sight and fire";

    // Now test smoke occlusion: wall shields T while throwing smoke into the doorway; T peeks only
    // after the smoke has bloomed.
    GameServerConfig smoke_cfg = test_config(2);
    smoke_cfg.match_config.freeze_time = smoke_cfg.tick_seconds * 2.0;
    smoke_cfg.match_config.starting_money = 5000;
    smoke_cfg.terrorist_spawn = {-40.0f, 0.0f, 0.0f};
    smoke_cfg.counter_terrorist_spawn = {260.0f, 120.0f, 0.0f};
    smoke_cfg.bombsite = {{400.0f, 80.0f, 0.0f}, {520.0f, 180.0f, 72.0f}};
    smoke_cfg.combat_walls.push_back({{{60.0f, -120.0f, 0.0f}, {80.0f, 60.0f, 128.0f}}, {}, 0.25f});
    CollisionWorld smoke_world;
    smoke_world.add_box({{60.0f, -120.0f, 0.0f}, {80.0f, 60.0f, 128.0f}});
    GameServer smoked_game{smoke_cfg, test_rules(), smoke_world};

    const Endpoint human{"127.0.0.1", 9961};
    (void)connect(smoked_game, human, 0.0);
    const uint32_t smoked_bot_id =
        smoked_game.add_bot(game::Team::counter_terrorists, "SmokedCT", false, true);
    ASSERT_NE(smoked_bot_id, 0u);
    for (int i = 0; i < 4; ++i) {
        smoked_game.tick(0.0);
    }
    deliver(smoked_game, human, serialize_input_command(input_command(1, 1)), 0.0);
    deliver(smoked_game, human, serialize_buy_request({1, grenade_buy_code(GrenadeType::smoke)}),
            0.0);
    smoked_game.tick(0.0);
    ThrowRequest smoke_throw;
    smoke_throw.sequence = 1;
    smoke_throw.client_tick = 1;
    smoke_throw.grenade = static_cast<uint8_t>(GrenadeType::smoke);
    smoke_throw.direction = normalized(Vec3{1.0f, 0.72f, 0.05f});
    smoke_throw.lob = true;
    deliver(smoked_game, human, serialize_throw_request(smoke_throw), 0.0);
    // Let smoke land and finish blooming (~2.5s), then walk T out past y=60 into direct lane.
    for (int i = 2; i < 420; ++i) {
        if (i >= 320 && i < 380) {
            InputCommand move = input_command(static_cast<uint32_t>(i), static_cast<uint32_t>(i));
            move.movement.wish_dir = {0.0f, 1.0f, 0.0f};
            deliver(smoked_game, human, serialize_input_command(move), 0.0);
        }
        smoked_game.tick(0.0);
    }
    const ClientSession* ct_bot = session_by_id(smoked_game, smoked_bot_id);
    ASSERT_NE(ct_bot, nullptr);
    EXPECT_FALSE(smoked_game.grenades().empty());
    EXPECT_EQ(ct_bot->shots_accepted, 0u)
        << "bloomed smoke must prevent CT bot from seeing and shooting T across lane";
}

TEST(GameServer, CombatBotSteersAroundWallToReachBombsite) {
    GameServerConfig config = test_config(2);
    config.match_config.freeze_time = config.tick_seconds * 2.0;
    config.terrorist_spawn = {0.0f, 0.0f, 0.0f};
    config.counter_terrorist_spawn = {900.0f, 900.0f, 0.0f};
    config.bombsite = {{360.0f, -60.0f, 0.0f}, {440.0f, 60.0f, 72.0f}};
    CollisionWorld world;
    world.add_box({{150.0f, -96.0f, 0.0f}, {190.0f, 96.0f, 128.0f}});

    GameServer game{config, test_rules(), world};
    const uint32_t runner_id = game.add_bot(game::Team::terrorists, "ObjRunner", true, false);
    ASSERT_NE(runner_id, 0u);
    ASSERT_NE(game.add_bot(game::Team::counter_terrorists, "Watcher", false, false), 0u);

    for (int i = 0; i < 640; ++i) {
        game.tick(0.0);
    }
    const ClientSession* runner = session_by_id(game, runner_id);
    ASSERT_NE(runner, nullptr);
    EXPECT_GT(runner->state.position.x, 220.0f)
        << "objective bot should steer around the wall past x=190 instead of stalling at the face";
}

TEST(GameServer, CombatBotBuysArmorAndSmgOnLowEconomy) {
    // $800 pistol round: combat bot should buy body armor ($650).
    GameServerConfig pistol_cfg = test_config(1);
    pistol_cfg.match_config.freeze_time = pistol_cfg.tick_seconds * 4.0;
    pistol_cfg.match_config.starting_money = 800;
    GameServer pistol_game{pistol_cfg, test_rules(), CollisionWorld{}};
    const uint32_t pistol_bot_id =
        pistol_game.add_bot(game::Team::terrorists, "PistolBot", false, true);
    ASSERT_NE(pistol_bot_id, 0u);
    for (int i = 0; i < 4; ++i) {
        pistol_game.tick(0.0);
    }
    const ClientSession* pistol_bot = session_by_id(pistol_game, pistol_bot_id);
    ASSERT_NE(pistol_bot, nullptr);
    EXPECT_FLOAT_EQ(pistol_bot->armor, 100.0f);
    EXPECT_EQ(pistol_bot->weapon_in(WeaponSlot::primary), kNoWeapon);

    // $1750 force-buy round: below Galil ($1800), T combat bot should fall back to MAC-10 + armor.
    GameServerConfig eco_cfg = test_config(1);
    eco_cfg.match_config.freeze_time = eco_cfg.tick_seconds * 4.0;
    eco_cfg.match_config.starting_money = 1750;
    GameServer eco_game{eco_cfg, test_rules(), CollisionWorld{}};
    const uint32_t eco_bot_id = eco_game.add_bot(game::Team::terrorists, "ForceBot", false, true);
    ASSERT_NE(eco_bot_id, 0u);
    for (int i = 0; i < 4; ++i) {
        eco_game.tick(0.0);
    }
    const ClientSession* eco_bot = session_by_id(eco_game, eco_bot_id);
    ASSERT_NE(eco_bot, nullptr);
    const std::optional<WeaponId> mac10 = find_weapon("mac10");
    ASSERT_TRUE(mac10.has_value());
    EXPECT_EQ(eco_bot->weapon_in(WeaponSlot::primary), *mac10);
    EXPECT_FLOAT_EQ(eco_bot->armor, 100.0f);
}

TEST(GameServer, FlashedCombatBotPausesEngagementUntilRecovered) {
    // Wall separates T (-80, 0) from CT (240, 110) while T throws a pop-flash past the corner.
    GameServerConfig config = test_config(3);
    config.match_config.freeze_time = config.tick_seconds * 2.0;
    config.match_config.starting_money = 5000;
    config.terrorist_spawn = {-80.0f, 0.0f, 0.0f};
    config.counter_terrorist_spawn = {240.0f, 110.0f, 0.0f};
    config.bombsite = {{200.0f, 60.0f, 0.0f}, {320.0f, 160.0f, 72.0f}};
    config.combat_walls.push_back({{{80.0f, -100.0f, 0.0f}, {100.0f, 80.0f, 128.0f}}, {}, 0.25f});
    CollisionWorld world;
    world.add_box({{80.0f, -100.0f, 0.0f}, {100.0f, 80.0f, 128.0f}});
    GameServer game{config, test_rules(), world};

    const Endpoint human{"127.0.0.1", 9962};
    (void)connect(game, human, 0.0);
    const uint32_t bot_id =
        game.add_bot(game::Team::counter_terrorists, "FlashTarget", false, true);
    ASSERT_NE(bot_id, 0u);
    for (int i = 0; i < 4; ++i) {
        game.tick(0.0);
    }
    deliver(game, human, serialize_input_command(input_command(1, 1)), 0.0);
    deliver(game, human, serialize_buy_request({1, grenade_buy_code(GrenadeType::flash)}), 0.0);
    game.tick(0.0);
    ThrowRequest flash_throw;
    flash_throw.sequence = 1;
    flash_throw.client_tick = 1;
    flash_throw.grenade = static_cast<uint8_t>(GrenadeType::flash);
    flash_throw.direction = normalized(Vec3{1.0f, 0.65f, 0.12f});
    deliver(game, human, serialize_throw_request(flash_throw), 0.0);

    bool saw_blind = false;
    uint64_t shots_while_blind_start = 0;
    uint64_t shots_while_blind_end = 0;
    for (int i = 2; i < 320; ++i) {
        // After the flash is close to popping (tick 200+), peek past the wall into CT sightline.
        if (i >= 200 && i < 245) {
            InputCommand move = input_command(static_cast<uint32_t>(i), static_cast<uint32_t>(i));
            move.movement.wish_dir = {0.0f, 1.0f, 0.0f};
            deliver(game, human, serialize_input_command(move), 0.0);
        }
        game.tick(0.0);
        const ClientSession* bot = session_by_id(game, bot_id);
        ASSERT_NE(bot, nullptr);
        if (!saw_blind && bot->flash_serial > 0) {
            saw_blind = true;
            shots_while_blind_start = bot->shots_accepted;
        } else if (saw_blind && bot->bot_blind_until > game.server_time()) {
            shots_while_blind_end = bot->shots_accepted;
        }
    }
    EXPECT_TRUE(saw_blind);
    EXPECT_EQ(shots_while_blind_end, shots_while_blind_start)
        << "flashed bot must not fire while blinded even with a peeking enemy";
}

TEST(GameServer, FiveVsFiveSpawnWithoutOverlapOnThreeSpawnMap) {
    GameServerConfig config = test_config(10);
    config.match_config.freeze_time = config.tick_seconds * 2.0;
    config.terrorist_spawns = {
        {{-200.0f, -620.0f, 0.0f}, 90.0f},
        {{0.0f, -620.0f, 0.0f}, 90.0f},
        {{200.0f, -620.0f, 0.0f}, 90.0f},
    };
    config.counter_terrorist_spawns = {
        {{-200.0f, 620.0f, 0.0f}, -90.0f},
        {{0.0f, 620.0f, 0.0f}, -90.0f},
        {{200.0f, 620.0f, 0.0f}, -90.0f},
    };
    GameServer game{config, test_rules(), CollisionWorld{}};

    std::vector<Endpoint> endpoints;
    for (uint16_t i = 0; i < 10; ++i) {
        endpoints.push_back({"127.0.0.1", static_cast<uint16_t>(9970 + i)});
        (void)connect(game, endpoints.back(), 0.0);
    }
    // Move every connected player forward for 30 ticks and ensure zero displacement rejections.
    for (uint32_t t = 1; t <= 30; ++t) {
        for (const Endpoint& e : endpoints) {
            InputCommand cmd = input_command(t, t);
            cmd.movement.wish_dir = {0.0f, 1.0f, 0.0f};
            deliver(game, e, serialize_input_command(cmd), 0.0);
        }
        game.tick(0.0);
    }
    for (const ClientSession& s : game.sessions()) {
        EXPECT_EQ(s.validation_failures, 0u) << "player " << s.player_id << " overlapped spawn";
    }
}
