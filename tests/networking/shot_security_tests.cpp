// Stage 1 shot-security tests: the server, not the client, decides every part of a shot.
// Several tests reproduce the original vulnerabilities (they fail on protocol v9 servers).
#include "engine/networking/network_client.h"
#include "engine/networking/udp_socket.h"
#include "engine/weapons/scope.h"
#include "engine/weapons/weapon_catalog.h"
#include "server/simulation/game_server.h"

#include <gtest/gtest.h>

#include <chrono>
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

[[nodiscard]] std::vector<ServerMessage> connect(GameServer& game, const Endpoint& from) {
    auto reply = game.handle_packet(from, serialize_client_hello({}), 0.0);
    ServerChallenge challenge;
    if (reply.size() == 1 && deserialize_server_challenge(reply.front().data, challenge)) {
        ClientHello hello;
        hello.cookie = challenge.cookie;
        reply = game.handle_packet(from, serialize_client_hello(hello), 0.0);
    }
    return reply;
}

void deliver(GameServer& game, const Endpoint& from, const std::vector<uint8_t>& data) {
    (void)game.handle_packet(from, data, 0.0);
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
        deliver(game, a, serialize_buy_request({1, *find_weapon(id)}));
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
    constexpr int kTicks = 512;
    const auto start = std::chrono::steady_clock::now();
    for (int t = 1; t <= kTicks; ++t) {
        for (const Endpoint& e : endpoints) {
            InputCommand cmd = still(static_cast<uint32_t>(t));
            cmd.movement.wish_dir = {0.0f, 1.0f, 0.0f};
            deliver(game, e, serialize_input_command(cmd));
        }
        game.tick(0.0);
    }
    const double us =
        std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start)
            .count() /
        kTicks;
    std::printf("[perf] 10 players, 2000 boxes: %.1f us per tick\n", us);
    EXPECT_LT(us, 7812.5); // must fit in one 128 Hz tick even in debug builds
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
    deliver(duel.game, duel.a, serialize_select_weapon({1, 1})); // pistol
    duel.step(true);
    EXPECT_FALSE(duel.A().scoped);
    deliver(duel.game, duel.a, serialize_select_weapon({2, 0})); // back to the AWP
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
    deliver(duel.game, duel.a, serialize_reload_request({1}));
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
    EXPECT_EQ(duel.A().shots_rejected, 4u);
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

    deliver(duel.game, duel.a, serialize_reload_request({1}));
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
    deliver(duel.game, duel.a, serialize_select_weapon({1, 1})); // pistol
    duel.step();
    deliver(duel.game, duel.a, serialize_select_weapon({2, 0})); // AWP
    duel.step();
    EXPECT_GE(duel.a_weapon().next_fire_time, next_fire);
    EXPECT_FALSE(duel.fire(duel.shot_at(away)));
}
