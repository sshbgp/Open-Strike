// Stage 1 shot-security tests: the server, not the client, decides every part of a shot.
// Several tests reproduce the original vulnerabilities (they fail on protocol v9 servers).
#include "engine/core/random.h"
#include "engine/core/tick_histogram.h"
#include "engine/networking/network_client.h"
#include "engine/networking/simulated_network.h"
#include "engine/networking/udp_socket.h"
#include "engine/weapons/scope.h"
#include "engine/weapons/weapon_catalog.h"
#include "server/simulation/game_server.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <deque>
#include <thread>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace {

using namespace ose;
using namespace ose::server;
using namespace ose::net;

[[nodiscard]] MovementRules rules128() {
    MovementRules rules;
    rules.fixed_dt = 1.0f / 128.0f;
    return rules;
}

[[nodiscard]] GameServerConfig config_for(uint32_t max_clients) {
    GameServerConfig config;
    config.max_clients = max_clients;
    config.terrorist_spawn = {0.0f, 0.0f, 0.0f};
    config.counter_terrorist_spawn = {600.0f, 0.0f, 0.0f};
    config.match_config.freeze_time = 0.0;
    config.match_config.round_time = 1000.0;
    config.match_config.round_end_delay = 1000.0;
    config.match_config.buy_time = 1000.0;
    config.match_config.starting_money = 16000;
    return config;
}

[[nodiscard]] std::vector<ServerMessage> connect(GameServer& game, const Endpoint& from,
                                                 double now = 0.0) {
    auto reply = game.handle_packet(from, serialize_client_hello({}), now);
    ServerChallenge challenge;
    if (reply.size() == 1 && deserialize_server_challenge(reply.front().data, challenge)) {
        ClientHello hello;
        hello.cookie = challenge.cookie;
        reply = game.handle_packet(from, serialize_client_hello(hello), now);
    }
    return reply;
}

void deliver(GameServer& game, const Endpoint& from, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> packet = data;
    uint64_t generation = 0;
    for (const ClientSession& session : game.sessions()) {
        if (session.endpoint == from) {
            generation = session.session_generation;
            break;
        }
    }
    const auto type = peek_packet_type(packet);
    if (type.has_value()) {
        switch (*type) {
        case PacketType::buy_request: {
            BuyRequest v;
            if (deserialize_buy_request(packet, v)) {
                v.session_generation = generation;
                packet = serialize_buy_request(v);
            }
            break;
        }
        case PacketType::plant_request: {
            PlantRequest v;
            if (deserialize_plant_request(packet, v)) {
                v.session_generation = generation;
                packet = serialize_plant_request(v);
            }
            break;
        }
        case PacketType::defuse_request: {
            DefuseRequest v;
            if (deserialize_defuse_request(packet, v)) {
                v.session_generation = generation;
                packet = serialize_defuse_request(v);
            }
            break;
        }
        case PacketType::drop_request: {
            DropRequest v;
            if (deserialize_drop_request(packet, v)) {
                v.session_generation = generation;
                packet = serialize_drop_request(v);
            }
            break;
        }
        case PacketType::team_request: {
            TeamRequest v;
            if (deserialize_team_request(packet, v)) {
                v.session_generation = generation;
                packet = serialize_team_request(v);
            }
            break;
        }
        case PacketType::disconnect: {
            DisconnectRequest v;
            if (deserialize_disconnect(packet, v)) {
                v.session_generation = generation;
                packet = serialize_disconnect(v);
            }
            break;
        }
        case PacketType::reload_request: {
            ReloadRequest v;
            if (deserialize_reload_request(packet, v)) {
                v.session_generation = generation;
                packet = serialize_reload_request(v);
            }
            break;
        }
        case PacketType::select_weapon: {
            SelectWeaponRequest v;
            if (deserialize_select_weapon(packet, v)) {
                v.session_generation = generation;
                packet = serialize_select_weapon(v);
            }
            break;
        }
        case PacketType::shot_request: {
            ShotRequest v;
            if (deserialize_shot_request(packet, v)) {
                v.session_generation = generation;
                packet = serialize_shot_request(v);
            }
            break;
        }
        case PacketType::throw_grenade: {
            ThrowRequest v;
            if (deserialize_throw_request(packet, v)) {
                v.session_generation = generation;
                packet = serialize_throw_request(v);
            }
            break;
        }
        default:
            break;
        }
    }
    (void)game.handle_packet(from, packet, 0.0);
}

[[nodiscard]] InputCommand still(uint32_t tick) {
    InputCommand cmd;
    cmd.sequence = tick;
    cmd.client_tick = tick;
    return cmd;
}

// Ticks to wait after spawning or equipping a weapon before it can fire (slowest draw + margin).
constexpr int kDrawTicks = 168;

// Two players: A (attacker, spawns at the origin facing +X) and B (defender) at `b_spawn`.
// step() simulates one input tick for both; shots resolve in the following step().
struct Duel {
    GameServer game;
    Endpoint a{"127.0.0.1", 9700};
    Endpoint b{"127.0.0.1", 9701};
    uint32_t tick_a = 0;
    uint32_t tick_b = 0;
    uint32_t shot_sequence = 0;
    uint32_t action_sequence_a = 0;

    explicit Duel(GameServerConfig config) : game{config, rules128(), CollisionWorld{}} {
        (void)connect(game, a);
        (void)connect(game, b);
        game.tick(0.0); // warmup -> live
        step();
        step(false, kDrawTicks); // the spawn pistol is drawn
    }
    static GameServerConfig make(Vec3 b_spawn, uint64_t secret = 0x5EED) {
        GameServerConfig config = config_for(2);
        config.counter_terrorist_spawn = b_spawn;
        config.shot_seed_secret = secret;
        return config;
    }
    [[nodiscard]] const ClientSession& A() const {
        return game.sessions()[0];
    }
    [[nodiscard]] const ClientSession& B() const {
        return game.sessions()[1];
    }
    [[nodiscard]] const WeaponState& a_weapon() const {
        return A().weapon_states[static_cast<std::size_t>(A().active_slot)];
    }
    [[nodiscard]] Vec3 a_eye() const {
        return A().state.position + Vec3{0.0f, 0.0f, Movement{rules128()}.eye_height(A().state)};
    }
    void step(bool a_zoom = false, int count = 1) {
        for (int i = 0; i < count; ++i) {
            InputCommand ca = still(++tick_a);
            ca.zoom = a_zoom;
            deliver(game, a, serialize_input_command(ca));
            deliver(game, b, serialize_input_command(still(++tick_b)));
            game.tick(0.0);
        }
    }
    void buy_a(const char* id) {
        deliver(game, a, serialize_buy_request({++action_sequence_a, *find_weapon(id)}));
        step(false, kDrawTicks); // bought weapons are equipped and drawn
    }
    // A shot on A's latest input tick, aimed at `target` from A's eye unless overridden.
    ShotRequest shot_at(Vec3 target) {
        ShotRequest shot;
        shot.sequence = ++shot_sequence;
        shot.client_tick = tick_a;
        shot.origin = a_eye();
        shot.direction = normalized(target - shot.origin);
        shot.weapon_id = A().active_weapon_id();
        return shot;
    }
    void send(const ShotRequest& shot) {
        deliver(game, a, serialize_shot_request(shot));
    }
    // Sends a shot and resolves it; returns true if the server accepted (fired) it.
    bool fire(const ShotRequest& shot) {
        const uint64_t before = A().shots_accepted;
        send(shot);
        step();
        return A().shots_accepted == before + 1;
    }
};

[[nodiscard]] Vec3 chest(const ClientSession& s) {
    return s.state.position + Vec3{0.0f, 0.0f, 46.0f};
}

} // namespace

// Baseline for the per-tick collision-world copy (audit F-9): 10 players on a 2,000-box map.
TEST(GameServerPerf, TenPlayerTickCost) {
    CollisionWorld world;
    for (int i = 0; i < 2000; ++i) {
        const float x = 2000.0f + static_cast<float>(i % 50) * 40.0f;
        const float y = static_cast<float>(i / 50) * 40.0f;
        world.add_box({{x, y, 0.0f}, {x + 32.0f, y + 32.0f, 64.0f}});
    }
    GameServerConfig config = config_for(10);
    for (int i = 0; i < 5; ++i) {
        config.terrorist_spawns.push_back({{0.0f, static_cast<float>(i) * 100.0f, 0.0f}, 0.0f});
        config.counter_terrorist_spawns.push_back(
            {{600.0f, static_cast<float>(i) * 100.0f, 0.0f}, 180.0f});
    }
    GameServer game{config, rules128(), world};
    std::vector<Endpoint> endpoints;
    for (uint16_t i = 0; i < 10; ++i) {
        endpoints.push_back({"127.0.0.1", static_cast<uint16_t>(9600 + i)});
        (void)connect(game, endpoints.back());
    }
    constexpr int kWarmupTicks = 64;
    constexpr int kTicks = 512;
    double simulation_sum_us = 0.0;
    double snapshot_sum_us = 0.0;
    TickHistogram simulation_cost;
    TickHistogram total_cost;
    for (int t = 1; t <= kWarmupTicks + kTicks; ++t) {
        const auto tick_start = std::chrono::steady_clock::now();
        for (const Endpoint& e : endpoints) {
            InputCommand cmd = still(static_cast<uint32_t>(t));
            cmd.movement.wish_dir = {0.0f, 1.0f, 0.0f};
            deliver(game, e, serialize_input_command(cmd));
        }
        game.tick(0.0);
        const auto simulated = std::chrono::steady_clock::now();
        const auto snapshot_views = game.build_snapshot_packet_views();
        const auto finished = std::chrono::steady_clock::now();
        (void)snapshot_views;
        if (t <= kWarmupTicks) {
            continue;
        }
        const double simulation_us =
            std::chrono::duration<double, std::micro>(simulated - tick_start).count();
        const double snapshot_us =
            std::chrono::duration<double, std::micro>(finished - simulated).count();
        simulation_sum_us += simulation_us;
        snapshot_sum_us += snapshot_us;
        simulation_cost.record(simulation_us / 1.0e6);
        total_cost.record((simulation_us + snapshot_us) / 1.0e6);
    }
    const double simulation_us = simulation_sum_us / kTicks;
    const double snapshot_us = snapshot_sum_us / kTicks;
    const double total_p99_us = total_cost.percentile(0.99) * 1.0e6;
    std::printf("[perf] 10 players, 2000 boxes, %d measured ticks: "
                "simulation %.1f us, snapshots %.1f us, total p99 %.1f us, max %.1f us "
                "(128 Hz budget 7812.5 us)\n",
                kTicks, simulation_us, snapshot_us, total_p99_us, total_cost.max_seconds() * 1.0e6);
    EXPECT_LT(simulation_cost.percentile(0.99) * 1.0e6, 7812.5);
    EXPECT_LT(total_p99_us, 7812.5); // must fit in one 128 Hz tick even in debug builds
}

TEST(GameServerPerf, TenPlayerOccludedMapTickCost) {
    CollisionWorld world;
    GameServerConfig config = config_for(10);
    // Central dividing wall so all 5v5 opponent pairs fail all 11 visibility samples.
    const Aabb divider{{290.0f, -1200.0f, 0.0f}, {310.0f, 1600.0f, 512.0f}};
    world.add_box(divider);
    config.combat_walls.push_back({divider, {}, 1.0f});
    for (int i = 0; i < 1999; ++i) {
        const float x = 1000.0f + static_cast<float>(i % 50) * 48.0f;
        const float y = -800.0f + static_cast<float>(i / 50) * 48.0f;
        const Aabb box{{x, y, 0.0f}, {x + 32.0f, y + 32.0f, 64.0f}};
        world.add_box(box);
        config.combat_walls.push_back({box, {}, 1.0f});
    }
    for (int i = 0; i < 5; ++i) {
        config.terrorist_spawns.push_back({{0.0f, static_cast<float>(i) * 100.0f, 0.0f}, 0.0f});
        config.counter_terrorist_spawns.push_back(
            {{600.0f, static_cast<float>(i) * 100.0f, 0.0f}, 180.0f});
    }
    GameServer game{config, rules128(), world};
    std::vector<Endpoint> endpoints;
    for (uint16_t i = 0; i < 10; ++i) {
        endpoints.push_back({"127.0.0.1", static_cast<uint16_t>(9700 + i)});
        (void)connect(game, endpoints.back());
    }
    constexpr int kWarmupTicks = 64;
    constexpr int kTicks = 512;
    double simulation_sum_us = 0.0;
    double snapshot_sum_us = 0.0;
    TickHistogram simulation_cost;
    TickHistogram total_cost;
    for (int t = 1; t <= kWarmupTicks + kTicks; ++t) {
        const auto tick_start = std::chrono::steady_clock::now();
        for (const Endpoint& e : endpoints) {
            InputCommand cmd = still(static_cast<uint32_t>(t));
            cmd.movement.wish_dir = {0.0f, 1.0f, 0.0f};
            deliver(game, e, serialize_input_command(cmd));
        }
        game.tick(0.0);
        const auto simulated = std::chrono::steady_clock::now();
        const auto snapshot_views = game.build_snapshot_packet_views();
        const auto finished = std::chrono::steady_clock::now();
        (void)snapshot_views;
        (void)snapshot_views;
        if (t <= kWarmupTicks) {
            continue;
        }
        const double simulation_us =
            std::chrono::duration<double, std::micro>(simulated - tick_start).count();
        const double snapshot_us =
            std::chrono::duration<double, std::micro>(finished - simulated).count();
        simulation_sum_us += simulation_us;
        snapshot_sum_us += snapshot_us;
        simulation_cost.record(simulation_us / 1.0e6);
        total_cost.record((simulation_us + snapshot_us) / 1.0e6);
    }
    const double simulation_us = simulation_sum_us / kTicks;
    const double snapshot_us = snapshot_sum_us / kTicks;
    const double total_p99_us = total_cost.percentile(0.99) * 1.0e6;
    std::printf("[perf] 10 players, 2000 occluded walls, %d measured ticks: "
                "simulation %.1f us, snapshots %.1f us, total p99 %.1f us, max %.1f us "
                "(128 Hz budget 7812.5 us)\n",
                kTicks, simulation_us, snapshot_us, total_p99_us, total_cost.max_seconds() * 1.0e6);
    EXPECT_LT(simulation_cost.percentile(0.99) * 1.0e6, 7812.5);
    EXPECT_LT(total_p99_us, 7812.5);
}

// ---------------------------------------------------------------------------------------------
// Shot authority: spread randomness belongs to the server (audit F-1).

// Reproduces F-1: on protocol v9 the spread seed was the client's shot sequence, so two shots
// that differ only in `sequence` landed in different places and a client could pick the best.
TEST(ShotSecurity, ClientSequenceDoesNotChangeSpread) {
    std::vector<Vec3> directions;
    for (const uint32_t sequence : {1u, 2u, 777u, 123456u, 0xFFFFFFF0u}) {
        Duel duel{Duel::make({600.0f, 0.0f, 0.0f})};
        ShotRequest shot = duel.shot_at(chest(duel.B()));
        shot.sequence = sequence;
        ASSERT_TRUE(duel.fire(shot));
        directions.push_back(duel.A().last_shot_direction);
    }
    for (const Vec3& d : directions) {
        EXPECT_EQ(d.x, directions.front().x);
        EXPECT_EQ(d.y, directions.front().y);
        EXPECT_EQ(d.z, directions.front().z);
    }
}

TEST(ShotSecurity, ServerSecretDecidesSpreadReproducibly) {
    const auto direction_with = [](uint64_t secret) {
        Duel duel{Duel::make({600.0f, 0.0f, 0.0f}, secret)};
        duel.step(false, 4);
        ShotRequest shot = duel.shot_at(chest(duel.B()));
        EXPECT_TRUE(duel.fire(shot));
        return duel.A().last_shot_direction;
    };
    const Vec3 first = direction_with(11);
    const Vec3 again = direction_with(11);
    const Vec3 other = direction_with(12);
    EXPECT_EQ(first.y, again.y); // same secret, same server state -> same shot (debuggable)
    EXPECT_EQ(first.z, again.z);
    EXPECT_TRUE(first.y != other.y || first.z != other.z); // the secret, not the packet, decides
}

TEST(ShotSecurity, ValidShotHitsWithServerResolution) {
    Duel duel{Duel::make({300.0f, 0.0f, 0.0f})};
    const float before = duel.B().health;
    ASSERT_TRUE(duel.fire(duel.shot_at(chest(duel.B()))));
    EXPECT_LT(duel.B().health, before);
    EXPECT_EQ(duel.A().shots_rejected, 0u);
}

// ---------------------------------------------------------------------------------------------
// Scope authority (audit F-2).

// Reproduces F-2: v9 copied ShotRequest::scoped. Now the only scope input is the zoom flag in the
// input stream; without it an AWP shot is a no-scope shot whatever the client claims.
TEST(ShotSecurity, UnscopedAwpShotGetsNoScopePenalty) {
    Duel duel{Duel::make({600.0f, 0.0f, 0.0f})};
    duel.buy_a("awp");
    duel.step(false, 2);
    ASSERT_TRUE(duel.fire(duel.shot_at(chest(duel.B()))));
    EXPECT_FALSE(duel.A().last_shot_scoped);
    EXPECT_GE(duel.A().last_shot_spread_degrees, 4.0f);

    // The v9 trailing "scoped" byte is not accepted at all.
    std::vector<uint8_t> forged = serialize_shot_request(duel.shot_at(chest(duel.B())));
    forged.push_back(1);
    const uint64_t received = duel.A().shots_received;
    deliver(duel.game, duel.a, forged);
    EXPECT_EQ(duel.A().shots_received, received);
}

TEST(ShotSecurity, ScopeNeedsSettleTime) {
    const uint32_t settle = scope_in_ticks(1.0 / 128.0);
    ASSERT_GT(settle, 1u);
    Duel duel{Duel::make({600.0f, 0.0f, 0.0f})};
    duel.buy_a("awp");
    duel.step(true); // zoom pressed this tick
    ASSERT_TRUE(duel.A().scoped);
    ASSERT_TRUE(duel.fire(duel.shot_at(chest(duel.B())))); // quick-scope on the same tick
    EXPECT_FALSE(duel.A().last_shot_scoped);

    Duel settled{Duel::make({600.0f, 0.0f, 0.0f})};
    settled.buy_a("awp");
    settled.step(true, static_cast<int>(settle) + 1);
    ASSERT_TRUE(settled.fire(settled.shot_at(chest(settled.B()))));
    EXPECT_TRUE(settled.A().last_shot_scoped);
    EXPECT_LT(settled.A().last_shot_spread_degrees, 1.0f);
}

TEST(ShotSecurity, ScopeDropsAfterShotUntilZoomReleased) {
    Duel duel{Duel::make({600.0f, 0.0f, 0.0f})};
    duel.buy_a("awp");
    duel.step(true, 20);
    const Vec3 away = duel.a_eye() + Vec3{0.0f, 1000.0f, 0.0f}; // an AWP hit would end the round
    ASSERT_TRUE(duel.fire(duel.shot_at(away)));
    EXPECT_TRUE(duel.A().last_shot_scoped);
    EXPECT_FALSE(duel.A().scoped);

    // Holding zoom (a client that never leaves the scope) does not re-scope after the bolt.
    duel.step(true, 200);
    EXPECT_FALSE(duel.A().scoped);
    ASSERT_TRUE(duel.fire(duel.shot_at(away)));
    EXPECT_FALSE(duel.A().last_shot_scoped);

    // Release, press, settle: scoped again.
    duel.step(false);
    duel.step(true, 200);
    EXPECT_TRUE(duel.A().scoped);
    ASSERT_TRUE(duel.fire(duel.shot_at(away)));
    EXPECT_TRUE(duel.A().last_shot_scoped);
}

TEST(ShotSecurity, ZoomIgnoredWithoutScopeAndDuringReloadAndAfterSwitch) {
    Duel duel{Duel::make({600.0f, 0.0f, 0.0f})};
    duel.step(true, 20); // pistol: no zoom FOV
    EXPECT_FALSE(duel.A().scoped);

    duel.buy_a("awp");
    duel.step(true, 20);
    ASSERT_TRUE(duel.A().scoped);
    deliver(duel.game, duel.a, serialize_select_weapon({++duel.action_sequence_a, 1})); // pistol
    duel.step(true);
    EXPECT_FALSE(duel.A().scoped);
    deliver(duel.game, duel.a,
            serialize_select_weapon({++duel.action_sequence_a, 0})); // back to the AWP
    duel.step(true); // this tick's zoom input runs before the queued switch...
    EXPECT_FALSE(duel.A().scoped);
    duel.step(true); // ...so the scope starts on the next one
    EXPECT_TRUE(duel.A().scoped);
    // Switching back starts the AWP's draw: it cannot fire at all yet (deploy time, which is
    // longer than the scope-in time).
    EXPECT_FALSE(duel.fire(duel.shot_at(chest(duel.B()))));

    duel.step(false, 200); // drawn: one shot away from B, so there is something to reload
    ASSERT_TRUE(duel.fire(duel.shot_at(duel.a_eye() + Vec3{0.0f, 1000.0f, 0.0f})));
    duel.step(false, 200);
    deliver(duel.game, duel.a, serialize_reload_request({++duel.action_sequence_a}));
    duel.step(false);
    ASSERT_TRUE(duel.a_weapon().reloading);
    duel.step(true, 20);
    EXPECT_FALSE(duel.A().scoped);
}

TEST(ShotSecurity, ScopeRuleIsSharedByClientAndServer) {
    const double dt = 1.0 / 128.0;
    const uint32_t n = scope_in_ticks(dt);
    EXPECT_EQ(n, 13u); // 0.1 s at 128 Hz
    EXPECT_FALSE(scope_settled(true, 100, 100 + n - 1, dt));
    EXPECT_TRUE(scope_settled(true, 100, 100 + n, dt));
    EXPECT_FALSE(scope_settled(false, 100, 500, dt));
    EXPECT_FALSE(scope_settled(true, 100, 99, dt));
    EXPECT_FALSE(scope_settled(true, UINT32_MAX, 5, dt)); // client "not scoped" sentinel
    EXPECT_EQ(scope_in_ticks(1.0 / 64.0), 7u);
}

// ---------------------------------------------------------------------------------------------
// Origin and direction (audit F-3).

TEST(ShotSecurity, NonFiniteShotPacketsAreDropped) {
    Duel duel{Duel::make({300.0f, 0.0f, 0.0f})};
    const int ammo = duel.a_weapon().ammo_in_mag;
    for (const float bad :
         {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
        ShotRequest shot = duel.shot_at(chest(duel.B()));
        shot.origin.x = bad;
        duel.send(shot);
        shot = duel.shot_at(chest(duel.B()));
        shot.direction.z = bad;
        duel.send(shot);
    }
    duel.step();
    EXPECT_EQ(duel.A().shots_received, 0u); // never parsed
    EXPECT_EQ(duel.a_weapon().ammo_in_mag, ammo);
    EXPECT_FLOAT_EQ(duel.B().health, 100.0f);
}

TEST(ShotSecurity, InvalidDirectionsAreRejected) {
    Duel duel{Duel::make({300.0f, 0.0f, 0.0f})};
    const int ammo = duel.a_weapon().ammo_in_mag;
    for (const Vec3 bad : {Vec3{0.0f, 0.0f, 0.0f}, Vec3{5.0f, 0.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f},
                           Vec3{0.0f, 0.0f, -1.0f}}) {
        ShotRequest shot = duel.shot_at(chest(duel.B()));
        shot.direction = bad;
        EXPECT_FALSE(duel.fire(shot));
    }
    EXPECT_EQ(duel.A().shots_rejected, 0u);
    EXPECT_EQ(duel.a_weapon().ammo_in_mag, ammo);
}

TEST(ShotSecurity, ImpossibleOriginIsRejected) {
    Duel duel{Duel::make({300.0f, 0.0f, 0.0f})};
    ShotRequest shot = duel.shot_at(chest(duel.B()));
    shot.origin = duel.a_eye() + Vec3{0.0f, 0.0f, 100.0f}; // 100 units above the head
    EXPECT_FALSE(duel.fire(shot));
    EXPECT_FLOAT_EQ(duel.B().health, 100.0f);
}

// Reproduces F-3: v9 started the bullet at the client's origin (up to 128 units away), so a
// client could put the origin past a wall. The server now fires from its own eye position.
TEST(ShotSecurity, ForgedOriginBehindWallStillHitsTheWall) {
    GameServerConfig config = Duel::make({200.0f, 0.0f, 0.0f});
    StaticMaterialBox wall;
    wall.box = {{20.0f, -50.0f, 0.0f}, {40.0f, 50.0f, 128.0f}};
    wall.resistance = 100.0f; // impenetrable
    config.combat_walls.push_back(wall);
    Duel duel{config};
    ShotRequest shot = duel.shot_at(chest(duel.B()));
    shot.origin = duel.a_eye() + Vec3{60.0f, 0.0f, 0.0f}; // past the wall, within tolerance
    shot.direction = normalized(chest(duel.B()) - shot.origin);
    EXPECT_TRUE(duel.fire(shot));             // a legal-looking packet: it fires...
    EXPECT_FLOAT_EQ(duel.B().health, 100.0f); // ...from the real eye, into the wall
}

TEST(ShotSecurity, ForgedOriginCannotShootAroundCorner) {
    GameServerConfig config = Duel::make({150.0f, -40.0f, 0.0f});
    StaticMaterialBox corner;
    corner.box = {{20.0f, -100.0f, 0.0f}, {40.0f, 10.0f, 128.0f}};
    corner.resistance = 100.0f;
    config.combat_walls.push_back(corner);
    Duel duel{config};
    ShotRequest shot = duel.shot_at(chest(duel.B()));
    shot.origin = duel.a_eye() + Vec3{0.0f, 50.0f, 0.0f}; // "peeking" from 50 units to the side
    shot.direction = normalized(chest(duel.B()) - shot.origin);
    EXPECT_TRUE(duel.fire(shot));
    EXPECT_FLOAT_EQ(duel.B().health, 100.0f);
}

TEST(ShotSecurity, LegitimateShotPastWallEdgeHits) {
    GameServerConfig config = Duel::make({150.0f, -40.0f, 0.0f});
    StaticMaterialBox wall;
    wall.box = {{20.0f, -100.0f, 0.0f}, {40.0f, -30.0f, 128.0f}}; // the line of sight clears it
    wall.resistance = 100.0f;
    config.combat_walls.push_back(wall);
    Duel duel{config};
    EXPECT_TRUE(duel.fire(duel.shot_at(chest(duel.B()))));
    EXPECT_LT(duel.B().health, 100.0f);
}

// ---------------------------------------------------------------------------------------------
// Weapon state, timing and replay.

TEST(ShotSecurity, FireRateIsEnforcedPerTick) {
    Duel duel{Duel::make({600.0f, 0.0f, 0.0f})};
    EXPECT_TRUE(duel.fire(duel.shot_at(chest(duel.B()))));
    EXPECT_FALSE(duel.fire(duel.shot_at(chest(duel.B())))); // 1 tick later: too fast
    // Two shots for the same tick (a client firing twice in one frame).
    duel.step(false, 100);
    duel.send(duel.shot_at(chest(duel.B())));
    duel.send(duel.shot_at(chest(duel.B())));
    const uint64_t accepted = duel.A().shots_accepted;
    duel.step();
    EXPECT_EQ(duel.A().shots_accepted, accepted + 1);
}

TEST(ShotSecurity, EmptyMagazineAndReloadBlockShots) {
    Duel duel{Duel::make({2000.0f, 0.0f, 0.0f})};
    const int magazine = duel.a_weapon().ammo_in_mag;
    int fired = 0;
    const Vec3 away = duel.a_eye() + Vec3{0.0f, 1000.0f, 0.0f}; // keep the target alive
    for (int i = 0; i < magazine + 3; ++i) {
        fired += duel.fire(duel.shot_at(away)) ? 1 : 0;
        duel.step(false, 40);
    }
    EXPECT_EQ(fired, magazine);
    EXPECT_EQ(duel.a_weapon().ammo_in_mag, 0);

    deliver(duel.game, duel.a, serialize_reload_request({++duel.action_sequence_a}));
    duel.step();
    ASSERT_TRUE(duel.a_weapon().reloading);
    EXPECT_FALSE(duel.fire(duel.shot_at(away)));
}

TEST(ShotSecurity, DeadPlayerCannotShoot) {
    Duel duel{Duel::make({300.0f, 0.0f, 0.0f})};
    // B (defender) kills A with an AWP to the chest.
    deliver(duel.game, duel.b, serialize_buy_request({1, *find_weapon("awp")}));
    duel.step(false, kDrawTicks);
    ShotRequest kill;
    kill.sequence = 1;
    kill.client_tick = duel.tick_b;
    kill.origin = duel.B().state.position + Vec3{0.0f, 0.0f, 64.0f};
    kill.direction = normalized(chest(duel.A()) - kill.origin);
    kill.weapon_id = duel.B().active_weapon_id();
    deliver(duel.game, duel.b, serialize_shot_request(kill));
    duel.step();
    ASSERT_FALSE(duel.A().alive);
    EXPECT_FALSE(duel.fire(duel.shot_at(chest(duel.B()))));
    EXPECT_FLOAT_EQ(duel.B().health, 100.0f);
}

TEST(ShotSecurity, DeadPlayerCannotReloadOrSwitchWeapon) {
    Duel duel{Duel::make({300.0f, 0.0f, 0.0f})};
    deliver(duel.game, duel.b, serialize_buy_request({1, *find_weapon("awp")}));
    duel.step(false, kDrawTicks);
    ShotRequest kill;
    kill.sequence = 1;
    kill.client_tick = duel.tick_b;
    kill.origin = duel.B().state.position + Vec3{0.0f, 0.0f, 64.0f};
    kill.direction = normalized(chest(duel.A()) - kill.origin);
    kill.weapon_id = duel.B().active_weapon_id();
    deliver(duel.game, duel.b, serialize_shot_request(kill));
    duel.step();
    ASSERT_FALSE(duel.A().alive);

    const WeaponSlot original_slot = duel.A().active_slot;
    const uint64_t rejected = duel.A().actions_rejected;
    deliver(duel.game, duel.a, serialize_reload_request({1}));
    deliver(duel.game, duel.a, serialize_select_weapon({2, 2}));
    duel.step();

    EXPECT_EQ(duel.A().actions_rejected, rejected + 2u);
    EXPECT_EQ(duel.A().active_slot, original_slot);
    EXPECT_FALSE(duel.a_weapon().reloading);
}

TEST(ShotSecurity, WrongWeaponAndInvalidSwitchAreRejected) {
    Duel duel{Duel::make({300.0f, 0.0f, 0.0f})};
    const int ammo = duel.a_weapon().ammo_in_mag;
    ShotRequest shot = duel.shot_at(chest(duel.B()));
    shot.weapon_id = *find_weapon("awp"); // claims a weapon it does not hold
    EXPECT_FALSE(duel.fire(shot));
    EXPECT_EQ(duel.a_weapon().ammo_in_mag, ammo);

    const uint64_t rejected = duel.A().actions_rejected;
    deliver(duel.game, duel.a, serialize_select_weapon({1, 0})); // empty primary slot
    duel.step();
    EXPECT_EQ(duel.A().actions_rejected, rejected + 1);
    SelectWeaponRequest parsed;
    EXPECT_FALSE(deserialize_select_weapon(serialize_select_weapon({2, 7}), parsed)); // no slot 7
    EXPECT_EQ(duel.A().active_slot, WeaponSlot::secondary);
}

TEST(ShotSecurity, ShotThenSwitchKeepsClientOrder) {
    Duel duel{Duel::make({300.0f, 0.0f, 0.0f})};
    const WeaponId pistol = duel.A().active_weapon_id();
    duel.send(duel.shot_at(chest(duel.B())));
    deliver(duel.game, duel.a, serialize_select_weapon({1, 2})); // knife right after the shot
    duel.step();
    EXPECT_EQ(duel.A().shots_accepted, 1u); // fired with the pistol it was sent with
    EXPECT_EQ(duel.A().active_slot, WeaponSlot::melee);
    EXPECT_NE(duel.A().active_weapon_id(), pistol);
    EXPECT_LT(duel.B().health, 100.0f);
}

TEST(ShotSecurity, ShotSequencesAcceptForwardWrapAndRejectReplay) {
    Duel duel{Duel::make({600.0f, 0.0f, 0.0f})};

    ShotRequest max_minus_one = duel.shot_at(chest(duel.B()));
    max_minus_one.sequence = std::numeric_limits<uint32_t>::max() - 1;
    EXPECT_TRUE(duel.fire(max_minus_one));

    duel.step(false, 20);
    ShotRequest maximum = duel.shot_at(chest(duel.B()));
    maximum.sequence = std::numeric_limits<uint32_t>::max();
    EXPECT_TRUE(duel.fire(maximum));

    duel.step(false, 20);
    ShotRequest wrapped = duel.shot_at(chest(duel.B()));
    wrapped.sequence = 0;
    EXPECT_TRUE(duel.fire(wrapped));

    duel.step(false, 20);
    EXPECT_FALSE(duel.fire(wrapped));
}

TEST(ShotSecurity, ReplayedAndFutureShotsAreRejected) {
    Duel duel{Duel::make({600.0f, 0.0f, 0.0f})};
    const ShotRequest shot = duel.shot_at(chest(duel.B()));
    EXPECT_TRUE(duel.fire(shot));
    duel.step(false, 100);
    EXPECT_FALSE(duel.fire(shot)); // identical packet replayed later
    ShotRequest older = duel.shot_at(chest(duel.B()));
    older.sequence = 1;
    EXPECT_FALSE(duel.fire(older));
    ShotRequest future = duel.shot_at(chest(duel.B()));
    future.client_tick = duel.tick_a + 1000;
    EXPECT_FALSE(duel.fire(future));
    EXPECT_EQ(duel.A().shots_accepted, 1u);
}

TEST(ShotSecurity, MalformedAndOldVersionShotsAreIgnored) {
    Duel duel{Duel::make({300.0f, 0.0f, 0.0f})};
    std::vector<uint8_t> bytes = serialize_shot_request(duel.shot_at(chest(duel.B())));
    std::vector<uint8_t> truncated(bytes.begin(), bytes.end() - 3);
    std::vector<uint8_t> old_version = bytes;
    old_version[4] = kProtocolVersion - 1;
    deliver(duel.game, duel.a, truncated);
    deliver(duel.game, duel.a, old_version);
    duel.step();
    EXPECT_EQ(duel.A().shots_received, 0u);
    EXPECT_FLOAT_EQ(duel.B().health, 100.0f);
}

TEST(ShotSecurity, StaleShotWithoutInputTimesOut) {
    Duel duel{Duel::make({300.0f, 0.0f, 0.0f})};
    ShotRequest shot = duel.shot_at(chest(duel.B()));
    shot.client_tick = duel.tick_a + 5; // input for that tick never arrives
    duel.send(shot);
    for (int i = 0; i < 300; ++i) {
        duel.game.tick(0.0); // A sends nothing more
    }
    EXPECT_EQ(duel.A().shots_rejected, 1u);
    EXPECT_TRUE(duel.A().actions.empty());
}

// ---------------------------------------------------------------------------------------------
// Information sent to clients.

TEST(ShotSecurity, EnemyMoneyIsHiddenPerTeam) {
    Duel duel{Duel::make({300.0f, 0.0f, 0.0f})};
    for (const auto& [endpoint, bytes] : duel.game.build_snapshot_packets()) {
        WorldSnapshot snapshot;
        ASSERT_TRUE(deserialize_snapshot(bytes, snapshot));
        const ClientSession& viewer = endpoint == duel.a ? duel.A() : duel.B();
        for (const PlayerSnapshot& player : snapshot.players) {
            if (player.team == static_cast<uint8_t>(viewer.team)) {
                EXPECT_EQ(player.money, 16000);
            } else {
                EXPECT_EQ(player.money, kMoneyHidden);
            }
        }
    }
}

TEST(ShotSecurity, WelcomeReportsTickRateAndCatalogHash) {
    GameServerConfig config = config_for(1);
    config.tick_seconds = 1.0 / 64.0;
    GameServer game{config, rules128(), CollisionWorld{}};
    const auto reply = connect(game, {"127.0.0.1", 9790});
    ASSERT_EQ(reply.size(), 1u);
    ServerWelcome welcome;
    ASSERT_TRUE(deserialize_server_welcome(reply.front().data, welcome));
    EXPECT_EQ(welcome.tick_rate, 64);
    EXPECT_EQ(welcome.catalog_hash, weapon_catalog_hash());
    EXPECT_NE(weapon_catalog_hash(), 0u);
    EXPECT_EQ(welcome.map_hash, collision_fingerprint(CollisionWorld{}));
    EXPECT_NE(welcome.map_hash, 0u);
}

// ---------------------------------------------------------------------------------------------
// Real client <-> real server over localhost UDP.

namespace {

struct LoopbackServer {
    GameServer game;
    UdpSocket socket;
    explicit LoopbackServer(GameServerConfig config, MovementRules rules)
        : game{config, rules, CollisionWorld{}} {}
    bool open(uint16_t& port) {
        std::string error;
        if (!socket.open(error) || !socket.bind_address("127.0.0.1", 0, error) ||
            !socket.set_non_blocking(error)) {
            return false;
        }
        port = socket.local_port();
        return true;
    }
    void pump(double now, bool tick) {
        for (const ReceivedDatagram& packet : socket.receive_all(nullptr)) {
            for (const ServerMessage& reply : game.handle_packet(packet.from, packet.data, now)) {
                std::string error;
                (void)socket.send_to(reply.endpoint, reply.data, error);
            }
        }
        if (tick) {
            game.tick(now);
            for (const auto& [endpoint, data] : game.build_snapshot_packets()) {
                std::string error;
                (void)socket.send_to(endpoint, data, error);
            }
        }
    }
};

} // namespace

// Reproduces the tick-rate mismatch: a 64 Hz server and a client that assumed 128 Hz disagreed
// on how far one command moves. The client now predicts at the rate in the welcome.
TEST(ShotSecurityLoopback, ClientPredictsAtServerTickRate) {
    GameServerConfig config = config_for(1);
    config.tick_seconds = 1.0 / 64.0;
    MovementRules server_rules = rules128();
    server_rules.fixed_dt = 1.0f / 64.0f;
    LoopbackServer server{config, server_rules};
    uint16_t port = 0;
    ASSERT_TRUE(server.open(port));

    NetworkClient client{rules128(), CollisionWorld{}, {"127.0.0.1", port}, 1.0 / 128.0};
    client.set_expected_catalog_hash(weapon_catalog_hash());
    std::string error;
    ASSERT_TRUE(client.open(error)) << error;

    double now = 0.0;
    MovementInput forward;
    forward.wish_dir = {1.0f, 0.0f, 0.0f};
    for (int i = 0; i < 400; ++i) {
        now += 1.0 / 64.0;
        (void)client.send_input(client.welcome_received() ? forward : MovementInput{}, 0.0f, 0.0f,
                                now);
        // Loopback delivery is not instant everywhere (Linux defers it): give packets a moment.
        for (int spin = 0; spin < 50; ++spin) {
            server.pump(now, false);
            client.receive(now);
            std::this_thread::sleep_for(std::chrono::microseconds(20));
        }
        server.pump(now, true);
        for (int spin = 0; spin < 50; ++spin) {
            client.receive(now);
            std::this_thread::sleep_for(std::chrono::microseconds(20));
        }
    }
    ASSERT_TRUE(client.welcome_received());
    EXPECT_DOUBLE_EQ(client.server_tick_seconds(), 1.0 / 64.0);
    ASSERT_EQ(server.game.sessions().size(), 1u);
    const Vec3 server_position = server.game.sessions().front().state.position;
    EXPECT_GT(server_position.x, 100.0f);                         // it really moved
    EXPECT_TRUE(server.game.sessions().front().commands.empty()); // no standing input delay
    EXPECT_LT(client.last_prediction_error(), 0.5f);
    EXPECT_LT(length(client.predicted_state().position - server_position), 32.0f);
}

TEST(ShotSecurityLoopback, ClientRefusesServerWithDifferentWeapons) {
    LoopbackServer server{config_for(1), rules128()};
    uint16_t port = 0;
    ASSERT_TRUE(server.open(port));
    NetworkClient client{rules128(), CollisionWorld{}, {"127.0.0.1", port}, 1.0 / 128.0};
    client.set_expected_catalog_hash(weapon_catalog_hash() ^ 1u); // pretend local files differ
    std::string error;
    ASSERT_TRUE(client.open(error)) << error;
    double now = 0.0;
    for (int i = 0; i < 100 && !client.incompatible(); ++i) {
        now += 0.3;
        (void)client.send_input({}, 0.0f, 0.0f, now);
        for (int spin = 0; spin < 50; ++spin) {
            server.pump(now, false);
            client.receive(now);
        }
    }
    EXPECT_TRUE(client.incompatible());
    EXPECT_FALSE(client.welcome_received());
    EXPECT_NE(client.last_error().find("weapon"), std::string::npos);
}

TEST(ShotSecurityLoopback, ClientRefusesServerWithADifferentMap) {
    CollisionWorld other_map;
    other_map.add_box({{0.0f, 0.0f, 0.0f}, {64.0f, 64.0f, 128.0f}});
    LoopbackServer server{config_for(1), rules128()};
    uint16_t port = 0;
    ASSERT_TRUE(server.open(port));
    NetworkClient client{rules128(), CollisionWorld{}, {"127.0.0.1", port}, 1.0 / 128.0};
    client.set_expected_catalog_hash(weapon_catalog_hash());
    client.set_expected_map_hash(collision_fingerprint(other_map));
    std::string error;
    ASSERT_TRUE(client.open(error)) << error;
    double now = 0.0;
    for (int i = 0; i < 100 && !client.incompatible(); ++i) {
        now += 0.3;
        (void)client.send_input({}, 0.0f, 0.0f, now);
        for (int spin = 0; spin < 50; ++spin) {
            server.pump(now, false);
            client.receive(now);
        }
    }
    EXPECT_TRUE(client.incompatible());
    EXPECT_FALSE(client.welcome_received());
    EXPECT_NE(client.last_error().find("map"), std::string::npos);
}

// Weapon deploy time: the server refuses shots until a newly equipped weapon is drawn.
TEST(ShotSecurity, SwitchedWeaponCannotFireUntilDrawn) {
    Duel duel{Duel::make({600.0f, 0.0f, 0.0f})};
    const Vec3 away = duel.a_eye() + Vec3{0.0f, 1000.0f, 0.0f};
    deliver(duel.game, duel.a, serialize_select_weapon({1, 2})); // knife
    duel.step();
    deliver(duel.game, duel.a, serialize_select_weapon({2, 1})); // pistol again
    duel.step();
    const uint64_t rejected = duel.A().shots_rejected;
    EXPECT_FALSE(duel.fire(duel.shot_at(away)));
    EXPECT_EQ(duel.A().shots_rejected, rejected + 1);
    const int draw_ticks =
        static_cast<int>(std::ceil(weapon_def(duel.A().active_weapon_id()).deploy_seconds * 128.0));
    duel.step(false, draw_ticks);
    EXPECT_TRUE(duel.fire(duel.shot_at(away)));
}

TEST(ShotSecurity, QuickSwitchDoesNotSkipTheBoltCycle) {
    Duel duel{Duel::make({600.0f, 0.0f, 0.0f})};
    duel.buy_a("awp");
    const Vec3 away = duel.a_eye() + Vec3{0.0f, 1000.0f, 0.0f};
    ASSERT_TRUE(duel.fire(duel.shot_at(away)));
    const double next_fire = duel.a_weapon().next_fire_time;
    deliver(duel.game, duel.a, serialize_select_weapon({++duel.action_sequence_a, 1})); // pistol
    duel.step();
    deliver(duel.game, duel.a, serialize_select_weapon({++duel.action_sequence_a, 0})); // AWP
    duel.step();
    EXPECT_GE(duel.a_weapon().next_fire_time, next_fire);
    EXPECT_FALSE(duel.fire(duel.shot_at(away)));
}

TEST(TickHistogram, PercentileIgnoresASingleSpike) {
    TickHistogram histogram;
    EXPECT_DOUBLE_EQ(histogram.percentile(0.99), 0.0);
    for (int i = 0; i < 100; ++i) {
        histogram.record(0.0002);
    }
    EXPECT_LT(histogram.percentile(0.99), 0.001);
    histogram.record(0.05);
    EXPECT_LT(histogram.percentile(0.99), 0.001);
    EXPECT_GT(histogram.max_seconds(), 0.04);
}

TEST(ShotSecurity, MapHashFollowsTheCollisionWorld) {
    CollisionWorld blocked;
    blocked.add_box({{0.0f, -32.0f, 0.0f}, {32.0f, 32.0f, 128.0f}});
    EXPECT_EQ(collision_fingerprint(CollisionWorld{}), collision_fingerprint(CollisionWorld{}));
    EXPECT_NE(collision_fingerprint(blocked), collision_fingerprint(CollisionWorld{}));

    GameServer game{config_for(1), rules128(), blocked};
    const auto reply = connect(game, {"127.0.0.1", 9810});
    ASSERT_EQ(reply.size(), 1u);
    ServerWelcome welcome;
    ASSERT_TRUE(deserialize_server_welcome(reply.front().data, welcome));
    EXPECT_EQ(welcome.map_hash, collision_fingerprint(blocked));
}

TEST(ShotSecurity, ExtraInputsCannotOutrunTheServerClock) {
    GameServer game{config_for(1), rules128(), CollisionWorld{}};
    const Endpoint from{"127.0.0.1", 9811};
    ASSERT_EQ(connect(game, from).size(), 1u);
    uint32_t sequence = 0;
    for (int tick = 0; tick < 64; ++tick) {
        for (int extra = 0; extra < 4; ++extra) {
            InputCommand command = still(++sequence);
            command.movement.wish_dir = {1.0f, 0.0f, 0.0f};
            deliver(game, from, serialize_input_command(command));
        }
        game.tick(0.0);
        EXPECT_LE(game.sessions().front().inputs_applied, game.sessions().front().ticks_simulated);
    }
    EXPECT_EQ(game.sessions().front().inputs_applied, game.sessions().front().ticks_simulated);
    EXPECT_GT(game.sessions().front().commands.size(), 8u);
}

TEST(ShotSecurity, JitterBurstDrainsWithinASecond) {
    GameServer game{config_for(1), rules128(), CollisionWorld{}};
    const Endpoint from{"127.0.0.1", 9812};
    ASSERT_EQ(connect(game, from).size(), 1u);
    uint32_t sequence = 0;
    std::vector<InputCommand> held;
    for (int tick = 0; tick < 40; ++tick) {
        InputCommand command = still(++sequence);
        command.movement.wish_dir = {1.0f, 0.0f, 0.0f};
        held.push_back(command);
        game.tick(0.0);
        EXPECT_LE(game.sessions().front().inputs_applied, game.sessions().front().ticks_simulated);
    }
    for (const InputCommand& command : held) {
        deliver(game, from, serialize_input_command(command));
    }
    for (int tick = 0; tick < 128; ++tick) {
        deliver(game, from, serialize_input_command(still(++sequence)));
        game.tick(0.0);
        EXPECT_LE(game.sessions().front().inputs_applied, game.sessions().front().ticks_simulated);
    }
    EXPECT_LE(game.sessions().front().commands.size(), 1u);
}

namespace {

struct WalkLink {
    double latency_ms = 0.0;
    double jitter_ms = 0.0;
    double loss = 0.0;
};

// Walk into a stationary player. The position stored when each command was predicted must match
// the server position once that command is acknowledged (in-flight commands are not an error).
void expect_walk_into_player_stays_predicted(const WalkLink& link, uint64_t seed) {
    GameServerConfig config = config_for(2);
    config.terrorist_spawn = {0.0f, 0.0f, 0.0f};
    config.counter_terrorist_spawn = {72.0f, 0.0f, 0.0f};
    GameServer game{config, rules128(), CollisionWorld{}};
    const Endpoint mover{"127.0.0.1", 9820};
    const Endpoint blocker{"127.0.0.1", 9821};
    ASSERT_EQ(connect(game, mover).size(), 1u);
    ASSERT_EQ(connect(game, blocker).size(), 1u);
    game.tick(0.0);
    const float speed = weapon_def(game.sessions().front().active_weapon_id()).move_speed;

    PredictingClient predictor{game.sessions().front().player_id, rules128(), CollisionWorld{}};
    SimulatedNetwork to_server{{link.latency_ms, link.jitter_ms, link.loss}, seed};
    SimulatedNetwork to_client{{link.latency_ms, link.jitter_ms, link.loss}, seed + 17};

    std::vector<InputCommand> recent;
    std::vector<std::pair<uint32_t, Vec3>> predicted;
    int checked = 0;
    float worst = 0.0f;
    uint32_t worst_sequence = 0;
    double now = 0.0;
    constexpr int kPrime = 40;
    constexpr int kWalk = 180;
    for (int tick = 0; tick < kPrime + kWalk; ++tick) {
        now += 1.0 / 128.0;
        MovementInput input;
        if (tick >= kPrime) {
            input.wish_dir = {1.0f, 0.0f, 0.0f};
        }
        input.max_speed = speed;
        InputCommand command = predictor.make_command(input);
        predictor.predict(command);
        predicted.push_back({command.sequence, predictor.predicted_state().position});
        recent.push_back(command);
        if (recent.size() > 4) {
            recent.erase(recent.begin());
        }
        to_server.send(serialize_input_batch(recent), now);

        for (const std::vector<uint8_t>& packet : to_server.receive(now)) {
            (void)game.handle_packet(mover, packet, now);
        }
        game.tick(now);
        for (const auto& [endpoint, bytes] : game.build_snapshot_packets()) {
            if (endpoint == mover) {
                to_client.send(bytes, now);
            }
        }
        for (const std::vector<uint8_t>& packet : to_client.receive(now)) {
            WorldSnapshot snapshot;
            if (!deserialize_snapshot(packet, snapshot)) {
                continue;
            }
            predictor.apply_snapshot(snapshot);
            const PlayerSnapshot* acknowledged = nullptr;
            for (const PlayerSnapshot& player : snapshot.players) {
                if (player.player_id == predictor.player_id()) {
                    acknowledged = &player;
                    break;
                }
            }
            if (acknowledged == nullptr ||
                acknowledged->last_processed_command <= static_cast<uint32_t>(kPrime)) {
                continue;
            }
            for (const auto& [sequence, position] : predicted) {
                if (sequence != acknowledged->last_processed_command) {
                    continue;
                }
                // Compare against the snapshot, not the live server: the snapshot is what that
                // command produced, and later commands may still be in flight.
                const float error = length(position - acknowledged->position);
                if (error > worst) {
                    worst = error;
                    worst_sequence = sequence;
                }
                ++checked;
                break;
            }
        }
    }
    EXPECT_GT(checked, 30) << "latency " << link.latency_ms << " loss " << link.loss;
    EXPECT_LT(worst, 0.1f) << "seq " << worst_sequence << " latency " << link.latency_ms
                           << " jitter " << link.jitter_ms << " loss " << link.loss;
    const float x = game.sessions().front().state.position.x;
    EXPECT_GT(x, 20.0f);
    EXPECT_LT(x, 56.0f);
}

struct SessionView {
    std::size_t sessions = 0;
    std::size_t commands = 0;
    float x = 0.0f;
    float health = 0.0f;
    uint64_t shots = 0;
    uint32_t inputs = 0;
};

[[nodiscard]] SessionView view_of(const GameServer& game) {
    SessionView view;
    view.sessions = game.sessions().size();
    if (view.sessions == 0) {
        return view;
    }
    const ClientSession& session = game.sessions().front();
    view.commands = session.commands.size();
    view.x = session.state.position.x;
    view.health = session.health;
    view.shots = session.shots_accepted;
    view.inputs = session.inputs_applied;
    return view;
}

[[nodiscard]] bool same_view(const SessionView& a, const SessionView& b) {
    return a.sessions == b.sessions && a.commands == b.commands && a.x == b.x &&
           a.health == b.health && a.shots == b.shots && a.inputs == b.inputs;
}

[[nodiscard]] bool packet_parses(std::span<const uint8_t> data) {
    const auto type = peek_packet_type(data);
    if (!type.has_value()) {
        return false;
    }
    switch (*type) {
    case PacketType::input_command: {
        InputCommand value;
        return deserialize_input_command(data, value);
    }
    case PacketType::input_batch: {
        std::vector<InputCommand> value;
        return deserialize_input_batch(data, value);
    }
    case PacketType::world_snapshot: {
        WorldSnapshot value;
        return deserialize_snapshot(data, value);
    }
    case PacketType::client_hello: {
        ClientHello value;
        return deserialize_client_hello(data, value);
    }
    case PacketType::server_welcome: {
        ServerWelcome value;
        return deserialize_server_welcome(data, value);
    }
    case PacketType::shot_request: {
        ShotRequest value;
        return deserialize_shot_request(data, value);
    }
    case PacketType::buy_request: {
        BuyRequest value;
        return deserialize_buy_request(data, value);
    }
    case PacketType::chat_request: {
        ChatRequest value;
        return deserialize_chat_request(data, value);
    }
    case PacketType::plant_request: {
        PlantRequest value;
        return deserialize_plant_request(data, value);
    }
    case PacketType::defuse_request: {
        DefuseRequest value;
        return deserialize_defuse_request(data, value);
    }
    case PacketType::reload_request: {
        ReloadRequest value;
        return deserialize_reload_request(data, value);
    }
    case PacketType::time_ping: {
        TimePing value;
        return deserialize_time_ping(data, value);
    }
    case PacketType::time_pong: {
        TimePong value;
        return deserialize_time_pong(data, value);
    }
    case PacketType::select_weapon: {
        SelectWeaponRequest value;
        return deserialize_select_weapon(data, value);
    }
    case PacketType::server_challenge: {
        ServerChallenge value;
        return deserialize_server_challenge(data, value);
    }
    case PacketType::drop_request: {
        DropRequest value;
        return deserialize_drop_request(data, value);
    }
    case PacketType::throw_grenade: {
        ThrowRequest value;
        return deserialize_throw_request(data, value);
    }
    case PacketType::team_request: {
        TeamRequest value;
        return deserialize_team_request(data, value);
    }
    case PacketType::disconnect: {
        DisconnectRequest value;
        return deserialize_disconnect(data, value);
    }
    }
    return false;
}

} // namespace

TEST(ShotSecurity, PredictionMatchesWhileWalkingIntoAnotherPlayer) {
    const WalkLink links[] = {
        {}, {50.0, 0.0, 0.0}, {100.0, 0.0, 0.0}, {50.0, 0.0, 0.02}, {100.0, 0.0, 0.02},
    };
    for (std::size_t i = 0; i < std::size(links); ++i) {
        SCOPED_TRACE(i);
        expect_walk_into_player_stays_predicted(links[i], 1000 + i);
    }
}

TEST(ShotSecurity, LandingWidensTheNextShot) {
    Duel duel{Duel::make(Vec3{600.0f, 0.0f, 0.0f})};
    ASSERT_TRUE(duel.fire(duel.shot_at(chest(duel.B()))));
    const float standing = duel.A().last_shot_spread_degrees;

    duel.step(false, 40); // the pistol can fire again, and the first-shot spread has recovered
    InputCommand jump = still(++duel.tick_a);
    jump.movement.jump = true;
    deliver(duel.game, duel.a, serialize_input_command(jump));
    deliver(duel.game, duel.b, serialize_input_command(still(++duel.tick_b)));
    duel.game.tick(0.0);

    for (int i = 0; i < 200 && duel.A().state.grounded; ++i) {
        duel.step();
    }
    ASSERT_FALSE(duel.A().state.grounded);
    for (int i = 0; i < 200 && !duel.A().state.grounded; ++i) {
        duel.step();
    }
    ASSERT_TRUE(duel.A().state.grounded);

    ASSERT_TRUE(duel.fire(duel.shot_at(chest(duel.B()))));
    const float jump_inaccuracy = weapon_def(duel.A().active_weapon_id()).jumping_inaccuracy;
    EXPECT_GT(duel.A().last_shot_spread_degrees, standing + jump_inaccuracy * 0.5f);
}

TEST(ShotSecurity, LegitimateShotsAreAcceptedAndForgedFieldsAreRejected) {
    GameServerConfig config = Duel::make(Vec3{200.0f, 0.0f, 0.0f});
    config.max_clients = 3;
    config.max_packets_per_second = 1000000; // the batch is not one real second of traffic
    // B stands at the first spawn, the spare counter-terrorist at the second, out of the line of
    // fire.
    config.counter_terrorist_spawns.push_back({{200.0f, 0.0f, 0.0f}, 180.0f});
    config.counter_terrorist_spawns.push_back({{0.0f, 800.0f, 0.0f}, 0.0f});
    Duel duel{config};
    // A second counter-terrorist keeps the round live after B dies.
    ASSERT_NE(duel.game.add_bot(game::Team::counter_terrorists, "Spare", false), 0u);
    int accepted = 0;
    for (int i = 0; i < 100; ++i) {
        if (duel.a_weapon().ammo_in_mag <= 0) {
            deliver(duel.game, duel.a, serialize_reload_request({++duel.action_sequence_a}));
            duel.step(false, static_cast<int>(2.2f * 128.0f) + 8);
        }
        duel.step(false, 20); // glock fire interval is 0.15 s
        if (duel.fire(duel.shot_at(chest(duel.B())))) {
            ++accepted;
        }
    }
    EXPECT_EQ(accepted, 100);
    EXPECT_EQ(duel.A().shots_rejected, 0u);

    const uint64_t fired = duel.A().shots_accepted;
    const auto reject_batch = [&](const auto& mutate, uint32_t server_rejections = 100u) {
        const uint64_t before = duel.A().shots_rejected;
        for (int i = 0; i < 100; ++i) {
            duel.step(false, 20);
            ShotRequest shot = duel.shot_at(chest(duel.B()));
            mutate(shot);
            duel.send(shot);
            duel.step();
        }
        EXPECT_EQ(duel.A().shots_rejected, before + server_rejections);
        EXPECT_EQ(duel.A().shots_accepted, fired);
    };
    reject_batch([](ShotRequest& shot) { shot.origin += Vec3{500.0f, 0.0f, 0.0f}; });
    reject_batch([](ShotRequest& shot) { shot.direction = {4.0f, 0.0f, 0.0f}; }, 0u);
    reject_batch([](ShotRequest& shot) { shot.direction = {0.0f, 0.0f, 1.0f}; }, 0u);
    reject_batch([](ShotRequest& shot) { shot.weapon_id = shot.weapon_id == 0 ? 1 : 0; });
}

TEST(ShotSecurity, FuzzedPacketsDoNotCrashOrChangeState) {
    GameServer game{config_for(1), rules128(), CollisionWorld{}};
    const Endpoint from{"127.0.0.1", 9830};
    ASSERT_EQ(connect(game, from).size(), 1u);
    game.tick(0.0);

    const std::vector<std::vector<uint8_t>> valid = {
        serialize_input_command(still(1)),
        serialize_input_batch(std::vector<InputCommand>{still(1)}),
        serialize_client_hello({}),
        serialize_server_welcome({}),
        serialize_server_challenge({}),
        serialize_shot_request({}),
        serialize_buy_request({}),
        serialize_plant_request({}),
        serialize_defuse_request({}),
        serialize_reload_request({}),
        serialize_drop_request({}),
        serialize_select_weapon({}),
        serialize_throw_request({}),
        serialize_team_request({}),
        serialize_disconnect({}),
        serialize_time_ping({}),
        serialize_time_pong({}),
        serialize_snapshot({}),
    };

    Rng rng{0xF022};
    int fed = 0;
    const auto feed = [&](std::vector<uint8_t> bytes) {
        const bool parses = packet_parses(bytes);
        const SessionView before = view_of(game);
        (void)game.handle_packet(from, bytes, 0.0);
        if (!parses) {
            EXPECT_TRUE(same_view(before, view_of(game))) << "packet " << fed;
        }
        ++fed;
    };
    for (int i = 0; i < 100000; ++i) {
        const std::size_t size = static_cast<std::size_t>(rng.next_u64() % 80);
        std::vector<uint8_t> bytes(size);
        for (uint8_t& byte : bytes) {
            byte = static_cast<uint8_t>(rng.next_u64());
        }
        feed(std::move(bytes));
    }
    for (const std::vector<uint8_t>& packet : valid) {
        for (std::size_t i = 0; i < packet.size(); ++i) {
            std::vector<uint8_t> mutated = packet;
            mutated[i] = static_cast<uint8_t>(mutated[i] + 1);
            feed(std::move(mutated));
        }
    }
    EXPECT_GE(fed, 100000);
    game.tick(0.0);
    for (const ClientSession& session : game.sessions()) {
        EXPECT_TRUE(std::isfinite(session.state.position.x));
        EXPECT_TRUE(std::isfinite(session.state.position.y));
        EXPECT_TRUE(std::isfinite(session.state.position.z));
        EXPECT_TRUE(std::isfinite(session.state.velocity.x));
        EXPECT_TRUE(std::isfinite(session.health));
    }
}

TEST(ShotSecurity, InputTickJumpFarAheadIsRejected) {
    GameServer game{config_for(1), rules128(), CollisionWorld{}};
    const Endpoint from{"127.0.0.1", 9840};
    ASSERT_EQ(connect(game, from).size(), 1u);
    deliver(game, from, serialize_input_command(still(1)));
    game.tick(0.0);

    InputCommand jumped = still(2);
    jumped.client_tick = 10000;
    deliver(game, from, serialize_input_command(jumped));
    EXPECT_EQ(game.sessions().front().commands_rejected, 1u);
    EXPECT_EQ(game.sessions().front().last_client_tick, 1u);

    // Subsequent legitimate command at tick 2 still works because last_client_tick was not
    // poisoned.
    InputCommand normal = still(3);
    normal.client_tick = 2;
    deliver(game, from, serialize_input_command(normal));
    EXPECT_EQ(game.sessions().front().commands_rejected, 1u);
    EXPECT_EQ(game.sessions().front().last_client_tick, 2u);
}

TEST(GameServerPerf, FiveVsFiveActiveCombatTickCost) {
    CollisionWorld world;
    GameServerConfig config = config_for(10);
    config.match_config.freeze_time = config.tick_seconds * 2.0;
    config.match_config.round_time = 60.0;
    config.match_config.round_end_delay = config.tick_seconds * 4.0;
    config.match_config.starting_money = 5000;
    config.bombsite = {{240.0f, -60.0f, 0.0f}, {360.0f, 380.0f, 72.0f}};

    // 2,000 static world boxes + staggered combat pillars separating spawn lanes and bombsite.
    for (int i = 0; i < 6; ++i) {
        const float y = static_cast<float>(i) * 90.0f - 40.0f;
        const Aabb pillar{{280.0f, y, 0.0f}, {316.0f, y + 48.0f, 128.0f}};
        world.add_box(pillar);
        config.combat_walls.push_back({pillar, {}, 0.6f});
    }
    for (int i = 0; i < 1994; ++i) {
        const float x = 1200.0f + static_cast<float>(i % 50) * 48.0f;
        const float y = -800.0f + static_cast<float>(i / 50) * 48.0f;
        const Aabb box{{x, y, 0.0f}, {x + 32.0f, y + 32.0f, 64.0f}};
        world.add_box(box);
        if (i < 122) {
            config.combat_walls.push_back({box, {}, 1.0f});
        }
    }
    for (int i = 0; i < 5; ++i) {
        config.terrorist_spawns.push_back({{0.0f, static_cast<float>(i) * 96.0f, 0.0f}, 0.0f});
        config.counter_terrorist_spawns.push_back(
            {{620.0f, static_cast<float>(i) * 96.0f, 0.0f}, 180.0f});
    }
    GameServer game{config, rules128(), world};
    // 2 human endpoints (trigger full per-recipient snapshot visibility & serialization) + 8 combat
    // bots.
    std::vector<Endpoint> humans{{"127.0.0.1", 9650}, {"127.0.0.1", 9651}};
    for (const Endpoint& e : humans) {
        ASSERT_EQ(connect(game, e).size(), 1u);
    }
    for (int i = 0; i < 4; ++i) {
        ASSERT_NE(game.add_bot(game::Team::terrorists, "TBot", i == 0, true), 0u);
        ASSERT_NE(game.add_bot(game::Team::counter_terrorists, "CTBot", i == 0, true), 0u);
    }

    constexpr int kWarmupTicks = 16;
    constexpr int kTicks = 512;
    double simulation_sum_us = 0.0;
    double snapshot_sum_us = 0.0;
    std::size_t snapshot_bytes_sum = 0;
    TickHistogram simulation_cost;
    TickHistogram total_cost;
    for (int t = 1; t <= kWarmupTicks + kTicks; ++t) {
        const auto tick_start = std::chrono::steady_clock::now();
        for (const Endpoint& e : humans) {
            InputCommand cmd = still(static_cast<uint32_t>(t));
            cmd.movement.wish_dir = {0.0f, 1.0f, 0.0f};
            deliver(game, e, serialize_input_command(cmd));
        }
        game.tick(0.0);
        const auto simulated = std::chrono::steady_clock::now();
        const auto snapshot_views = game.build_snapshot_packet_views();
        const auto finished = std::chrono::steady_clock::now();
        (void)snapshot_views;
        if (t <= kWarmupTicks) {
            continue;
        }
        for (const auto& view : snapshot_views) {
            snapshot_bytes_sum += view.data.size();
        }
        const double simulation_us =
            std::chrono::duration<double, std::micro>(simulated - tick_start).count();
        const double snapshot_us =
            std::chrono::duration<double, std::micro>(finished - simulated).count();
        simulation_sum_us += simulation_us;
        snapshot_sum_us += snapshot_us;
        simulation_cost.record(simulation_us / 1.0e6);
        total_cost.record((simulation_us + snapshot_us) / 1.0e6);
    }
    const double simulation_us = simulation_sum_us / kTicks;
    const double snapshot_us = snapshot_sum_us / kTicks;
    const double total_p99_us = total_cost.percentile(0.99) * 1.0e6;
    std::printf("[perf] 5v5 active combat (2 humans + 8 bots), 2000 boxes, %d measured ticks: "
                "simulation %.1f us, snapshots %.1f us (avg %zu B/tick), total p99 %.1f us, "
                "max %.1f us (128 Hz budget 7812.5 us)\n",
                kTicks, simulation_us, snapshot_us, snapshot_bytes_sum / kTicks, total_p99_us,
                total_cost.max_seconds() * 1.0e6);
    EXPECT_GT(snapshot_bytes_sum, 0u);
    EXPECT_LT(simulation_cost.percentile(0.99) * 1.0e6, 7812.5);
    EXPECT_LT(total_p99_us, 7812.5);
}

TEST(ShotSecurity, HighJitterAndPacketLossPredictionConvergesWithShotRegistration) {
    GameServerConfig config = config_for(2);
    config.match_config.freeze_time = config.tick_seconds * 2.0;
    config.match_config.round_time = 60.0;
    config.terrorist_spawn = {0.0f, 0.0f, 0.0f};
    config.counter_terrorist_spawn = {260.0f, 0.0f, 0.0f};
    config.bombsite = {{800.0f, 800.0f, 0.0f}, {900.0f, 900.0f, 72.0f}};
    GameServer game{config, rules128(), CollisionWorld{}};

    const Endpoint shooter{"127.0.0.1", 9850};
    const Endpoint target{"127.0.0.1", 9851};
    ASSERT_EQ(connect(game, shooter).size(), 1u);
    ASSERT_EQ(connect(game, target).size(), 1u);
    game.tick(0.0);
    const ClientSession& shooter_session = game.sessions()[0];
    const uint64_t generation = shooter_session.session_generation;
    const float speed = weapon_def(shooter_session.active_weapon_id()).move_speed;

    PredictingClient predictor{shooter_session.player_id, rules128(), CollisionWorld{}};
    // 8% packet loss, 75ms latency, +/- 20ms jitter both directions.
    SimulatedNetwork upstream{{75.0, 20.0, 0.08}, 701};
    SimulatedNetwork downstream{{75.0, 20.0, 0.08}, 702};

    std::vector<InputCommand> recent;
    double now = 0.0;
    // Wait out 1.0s weapon deploy while strafing slightly, then settle and fire an aimed shot.
    for (int tick = 0; tick < 220; ++tick) {
        now += config.tick_seconds;
        MovementInput input;
        if (tick >= 20 && tick < 90) {
            input.wish_dir = {0.0f, 1.0f, 0.0f};
        }
        input.max_speed = speed;
        InputCommand cmd = predictor.make_command(input, 0.0f, 0.0f);
        predictor.predict(cmd);
        recent.push_back(cmd);
        if (recent.size() > 6) {
            recent.erase(recent.begin());
        }
        upstream.send(serialize_input_batch(recent), now);

        if (tick == 160) {
            ShotRequest shot;
            shot.sequence = 1;
            shot.client_tick = cmd.client_tick;
            shot.origin = predictor.predicted_state().position +
                          Vec3{0.0f, 0.0f, rules128().standing_eye_height};
            shot.direction = normalized(game.sessions()[1].state.position +
                                        Vec3{0.0f, 0.0f, 44.0f} - shot.origin);
            shot.weapon_id = shooter_session.active_weapon_id();
            shot.session_generation = generation;
            upstream.send(serialize_shot_request(shot), now);
        }

        for (const auto& bytes : upstream.receive(now)) {
            (void)game.handle_packet(shooter, bytes, now);
        }
        deliver(game, target, serialize_input_command(still(static_cast<uint32_t>(tick + 1))));
        game.tick(now);

        for (const auto& [endpoint, bytes] : game.build_snapshot_packets()) {
            if (endpoint == shooter) {
                downstream.send(bytes, now);
            }
        }
        for (const auto& bytes : downstream.receive(now)) {
            WorldSnapshot snapshot;
            if (deserialize_snapshot(bytes, snapshot)) {
                predictor.apply_snapshot(snapshot);
            }
        }
    }

    // Drain in-flight packets and stand still so prediction and server state converge cleanly.
    for (int tick = 220; tick < 300; ++tick) {
        now += config.tick_seconds;
        MovementInput input;
        input.max_speed = speed;
        InputCommand cmd = predictor.make_command(input);
        predictor.predict(cmd);
        recent.push_back(cmd);
        if (recent.size() > 6) {
            recent.erase(recent.begin());
        }
        upstream.send(serialize_input_batch(recent), now);
        for (const auto& bytes : upstream.receive(now)) {
            (void)game.handle_packet(shooter, bytes, now);
        }
        deliver(game, target, serialize_input_command(still(static_cast<uint32_t>(tick + 1))));
        game.tick(now);
        for (const auto& [endpoint, bytes] : game.build_snapshot_packets()) {
            if (endpoint == shooter) {
                downstream.send(bytes, now);
            }
        }
        for (const auto& bytes : downstream.receive(now)) {
            WorldSnapshot snapshot;
            if (deserialize_snapshot(bytes, snapshot)) {
                predictor.apply_snapshot(snapshot);
            }
        }
    }

    EXPECT_GT(upstream.stats().dropped, 0u);
    EXPECT_GT(downstream.stats().dropped, 0u);
    EXPECT_EQ(game.sessions()[0].shots_accepted, 1u);
    EXPECT_EQ(game.sessions()[0].shots_rejected, 0u);
    EXPECT_LT(game.sessions()[1].health, 100.0f);
    EXPECT_NEAR(length(predictor.predicted_state().position - game.sessions()[0].state.position),
                0.0f, 1.0f);
}

TEST(ShotSecurity, TimeoutDisconnectAndReconnectRejectsStaleGeneration) {
    GameServerConfig config = config_for(2);
    config.client_timeout_seconds = 1.0;
    config.match_config.starting_money = 6000;
    GameServer game{config, rules128(), CollisionWorld{}};

    const Endpoint endpoint{"127.0.0.1", 9860};
    ASSERT_EQ(connect(game, endpoint, 0.0).size(), 1u);
    game.tick(0.0);
    ASSERT_EQ(game.client_count(), 1u);
    const uint64_t stale_generation = game.sessions()[0].session_generation;

    // Advance past client_timeout_seconds without sending packets from `endpoint`.
    const double t_timeout = 2.0;
    game.tick(t_timeout);
    EXPECT_EQ(game.client_count(), 0u);

    // Reconnect from the exact same endpoint.
    ASSERT_EQ(connect(game, endpoint, t_timeout).size(), 1u);
    game.tick(t_timeout);
    ASSERT_EQ(game.client_count(), 1u);
    const ClientSession& fresh = game.sessions()[0];
    EXPECT_NE(fresh.session_generation, stale_generation);

    // Stale generation actions from before timeout eviction must be rejected.
    ShotRequest stale_shot;
    stale_shot.sequence = 1;
    stale_shot.client_tick = 1;
    stale_shot.origin = fresh.state.position + Vec3{0.0f, 0.0f, 64.0f};
    stale_shot.direction = {1.0f, 0.0f, 0.0f};
    stale_shot.weapon_id = fresh.active_weapon_id();
    stale_shot.session_generation = stale_generation;
    (void)game.handle_packet(endpoint, serialize_shot_request(stale_shot), t_timeout);

    BuyRequest stale_buy;
    stale_buy.sequence = 1;
    stale_buy.item = net::kBuyBodyArmor;
    stale_buy.session_generation = stale_generation;
    (void)game.handle_packet(endpoint, serialize_buy_request(stale_buy), t_timeout);

    ThrowRequest stale_throw;
    stale_throw.sequence = 1;
    stale_throw.client_tick = 1;
    stale_throw.grenade = static_cast<uint8_t>(GrenadeType::he);
    stale_throw.direction = {1.0f, 0.0f, 0.0f};
    stale_throw.session_generation = stale_generation;
    (void)game.handle_packet(endpoint, serialize_throw_request(stale_throw), t_timeout);

    game.tick(t_timeout);
    EXPECT_EQ(fresh.actions_rejected, 1u);
    EXPECT_EQ(fresh.shots_rejected, 1u);
    EXPECT_EQ(fresh.throws_rejected, 1u);
    EXPECT_FLOAT_EQ(fresh.armor, 0.0f);
    EXPECT_EQ(fresh.shots_accepted, 0u);
    EXPECT_EQ(fresh.throws_accepted, 0u);
}
