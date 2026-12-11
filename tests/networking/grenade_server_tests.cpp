// Server-authoritative grenades (protocol v11): inventory, throws, simulation and effects are
// decided by GameServer; the client only sends the aim.
#include "engine/networking/protocol.h"
#include "engine/networking/simulated_network.h"
#include "engine/weapons/grenade.h"
#include "engine/weapons/weapon_catalog.h"
#include "server/simulation/game_server.h"

#include <gtest/gtest.h>

#include <cstring>
#include <limits>
#include <vector>

namespace {

using namespace ose;
using namespace ose::server;
using namespace ose::net;

constexpr uint8_t kHe = 0;
constexpr uint8_t kFlash = 1;
constexpr uint8_t kSmoke = 2;
constexpr uint8_t kMolotov = 3;
constexpr uint8_t kIncendiary = 4;
constexpr uint8_t kDecoy = 5;

[[nodiscard]] MovementRules rules128() {
    MovementRules rules;
    rules.fixed_dt = 1.0f / 128.0f;
    return rules;
}

[[nodiscard]] GameServerConfig arena_config(Vec3 b_spawn, double freeze_time = 0.0) {
    GameServerConfig config;
    config.max_clients = 2;
    config.terrorist_spawn = {0.0f, 0.0f, 0.0f};
    config.counter_terrorist_spawn = b_spawn;
    config.match_config.freeze_time = freeze_time;
    config.match_config.round_time = 1000.0;
    config.match_config.round_end_delay = 1000.0;
    config.match_config.buy_time = 1000.0;
    config.match_config.starting_money = 16000;
    config.shot_seed_secret = 0x5EED;
    return config;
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

void connect(GameServer& game, const Endpoint& from) {
    auto reply = game.handle_packet(from, serialize_client_hello({}), 0.0);
    ServerChallenge challenge;
    ASSERT_EQ(reply.size(), 1u);
    ASSERT_TRUE(deserialize_server_challenge(reply.front().data, challenge));
    ClientHello hello;
    hello.cookie = challenge.cookie;
    (void)game.handle_packet(from, serialize_client_hello(hello), 0.0);
}

// A (terrorist at the origin, facing +X) and B (counter-terrorist at the configured spawn).
struct Arena {
    GameServer game;
    Endpoint a{"127.0.0.1", 9800};
    Endpoint b{"127.0.0.1", 9801};
    uint32_t tick = 0;
    uint32_t throw_sequence = 0;
    uint32_t shot_sequence = 0;
    uint32_t action_sequence_a = 0;
    uint32_t action_sequence_b = 0;

    explicit Arena(GameServerConfig config) : game{config, rules128(), CollisionWorld{}} {
        connect(game, a);
        connect(game, b);
        game.tick(0.0);
        step();
        step(168); // the spawn pistol is drawn
    }
    [[nodiscard]] const ClientSession& A() const {
        return game.sessions()[0];
    }
    [[nodiscard]] const ClientSession& B() const {
        return game.sessions()[1];
    }
    void step(int count = 1, float b_yaw = 0.0f) {
        for (int i = 0; i < count; ++i) {
            ++tick;
            InputCommand ca;
            ca.sequence = tick;
            ca.client_tick = tick;
            InputCommand cb = ca;
            cb.yaw_degrees = b_yaw;
            deliver(game, a, serialize_input_command(ca));
            deliver(game, b, serialize_input_command(cb));
            game.tick(0.0);
        }
    }
    void buy(const Endpoint& who, uint8_t grenade) {
        uint32_t& sequence = who == a ? action_sequence_a : action_sequence_b;
        deliver(game, who,
                serialize_buy_request(
                    {++sequence, grenade_buy_code(static_cast<GrenadeType>(grenade))}));
    }
    // Throws on A's latest input tick and resolves it on the next tick.
    void throw_a(uint8_t grenade, Vec3 direction, bool lob = false) {
        ThrowRequest request;
        request.sequence = ++throw_sequence;
        request.client_tick = tick;
        request.grenade = grenade;
        request.direction = normalized(direction);
        request.lob = lob;
        deliver(game, a, serialize_throw_request(request));
        step();
    }
    bool fire_a(Vec3 direction) {
        ShotRequest shot;
        shot.sequence = ++shot_sequence;
        shot.client_tick = tick;
        shot.origin =
            A().state.position + Vec3{0.0f, 0.0f, Movement{rules128()}.eye_height(A().state)};
        shot.direction = normalized(direction);
        shot.weapon_id = A().active_weapon_id();
        const uint64_t before = A().shots_accepted;
        deliver(game, a, serialize_shot_request(shot));
        step();
        return A().shots_accepted == before + 1;
    }
    [[nodiscard]] int32_t money_a() const {
        return game.match().find_player(A().player_id)->money;
    }
};

const Vec3 kDown{0.05f, 0.0f, -1.0f}; // lands at the thrower's feet
constexpr int kFuseTicks = static_cast<int>(kGrenadeFuse * 128.0f) + 4;

} // namespace

TEST(GrenadeServer, BuyRespectsPricesAndCarryLimits) {
    Arena arena{arena_config(Vec3{600.0f, 0.0f, 0.0f})};
    const int32_t start = arena.money_a();
    arena.buy(arena.a, kHe);
    arena.buy(arena.a, kHe); // limit 1
    arena.buy(arena.a, kFlash);
    arena.buy(arena.a, kFlash);
    arena.buy(arena.a, kFlash); // limit 2
    arena.buy(arena.a, kSmoke);
    EXPECT_EQ(arena.A().grenades, (std::array<uint8_t, kGrenadeTypes>{1, 2, 1}));
    EXPECT_EQ(arena.money_a(), start - kGrenadePrice[0] - 2 * kGrenadePrice[1] - kGrenadePrice[2]);
    EXPECT_EQ(arena.A().actions_rejected, 2u);
}

TEST(GrenadeServer, ThrowNeedsACarriedGrenade) {
    Arena arena{arena_config(Vec3{600.0f, 0.0f, 0.0f})};
    arena.throw_a(kHe, {1.0f, 0.0f, 0.0f});
    EXPECT_EQ(arena.A().throws_rejected, 1u);
    EXPECT_TRUE(arena.game.grenades().empty());
}

TEST(GrenadeServer, ThrowStartsAtServerEyeAndConsumesTheGrenade) {
    Arena arena{arena_config(Vec3{600.0f, 0.0f, 0.0f})};
    arena.buy(arena.a, kHe);
    arena.throw_a(kHe, {1.0f, 0.0f, 0.0f});
    ASSERT_EQ(arena.game.grenades().size(), 1u);
    EXPECT_EQ(arena.A().grenades[kHe], 0);
    EXPECT_EQ(arena.A().throws_accepted, 1u);
    const ServerGrenade& g = arena.game.grenades().front();
    EXPECT_EQ(g.thrower_id, arena.A().player_id);
    EXPECT_GT(g.grenade.velocity.x, 600.0f); // full-strength throw along +X
    EXPECT_GT(g.grenade.position.x, 10.0f);  // left the eye and flew one tick
    EXPECT_LT(g.grenade.position.x, 40.0f);
}

TEST(GrenadeServer, LobIsSlowerThanFullThrow) {
    Arena full{arena_config(Vec3{600.0f, 0.0f, 0.0f})};
    full.buy(full.a, kHe);
    full.throw_a(kHe, {1.0f, 0.0f, 0.0f});
    Arena lob{arena_config(Vec3{600.0f, 0.0f, 0.0f})};
    lob.buy(lob.a, kHe);
    lob.throw_a(kHe, {1.0f, 0.0f, 0.0f}, true);
    ASSERT_EQ(full.game.grenades().size(), 1u);
    ASSERT_EQ(lob.game.grenades().size(), 1u);
    EXPECT_LT(lob.game.grenades().front().grenade.velocity.x,
              full.game.grenades().front().grenade.velocity.x * 0.6f);
}

TEST(GrenadeServer, HeDamagesPlayersInRangeAndInSight) {
    Arena arena{arena_config(Vec3{150.0f, 0.0f, 0.0f})};
    arena.buy(arena.a, kHe);
    arena.throw_a(kHe, kDown);
    arena.step(kFuseTicks);
    EXPECT_TRUE(arena.game.grenades().empty() || arena.game.grenades().front().detonated_at >= 0.0);
    EXPECT_LT(arena.B().health, 100.0f); // about 150 units away
    EXPECT_GT(arena.B().health, 0.0f);
    EXPECT_LT(arena.A().health, arena.B().health); // the thrower is closer: more damage
}

TEST(GrenadeServer, WallBlocksHeDamage) {
    GameServerConfig config = arena_config(Vec3{150.0f, 0.0f, 0.0f});
    StaticMaterialBox wall;
    wall.box = Aabb{{70.0f, -200.0f, 0.0f}, {90.0f, 200.0f, 200.0f}};
    config.combat_walls.push_back(wall);
    Arena arena{config};
    arena.buy(arena.a, kHe);
    arena.throw_a(kHe, kDown);
    arena.step(kFuseTicks);
    EXPECT_EQ(arena.B().health, 100.0f);
    EXPECT_LT(arena.A().health, 100.0f);
}

TEST(GrenadeServer, FlashBlindsOnlyPlayersWithLineOfSight) {
    GameServerConfig config = arena_config(Vec3{150.0f, 0.0f, 0.0f});
    Arena open{config};
    open.buy(open.a, kFlash);
    open.throw_a(kFlash, kDown);
    open.step(kFuseTicks, 180.0f); // B faces the flash
    EXPECT_EQ(open.B().flash_serial, 1);
    EXPECT_GT(open.B().flash_amount, 128);

    StaticMaterialBox wall;
    wall.box = Aabb{{70.0f, -200.0f, 0.0f}, {90.0f, 200.0f, 200.0f}};
    config.combat_walls.push_back(wall);
    Arena walled{config};
    walled.buy(walled.a, kFlash);
    walled.throw_a(kFlash, kDown);
    walled.step(kFuseTicks, 180.0f);
    EXPECT_EQ(walled.B().flash_serial, 0);
    EXPECT_EQ(walled.A().flash_serial, 1); // the thrower sees his own flash
}

TEST(GrenadeServer, SmokeBlocksBotSightAndFlash) {
    Arena arena{arena_config(Vec3{0.0f, 300.0f, 0.0f})};
    const Vec3 eye_b = arena.B().state.position + Vec3{0.0f, 0.0f, 64.0f};
    const Vec3 through = arena.A().state.position + Vec3{0.0f, 0.0f, 64.0f};
    const Vec3 beside = eye_b + Vec3{400.0f, 0.0f, 0.0f};

    arena.buy(arena.a, kSmoke);
    arena.throw_a(kSmoke, kDown);
    for (int i = 0; i < 6 * 128 && (arena.game.grenades().empty() ||
                                    arena.game.grenades().front().detonated_at < 0.0);
         ++i) {
        arena.step();
    }
    ASSERT_FALSE(arena.game.grenades().empty());
    ASSERT_GE(arena.game.grenades().front().detonated_at, 0.0);
    EXPECT_TRUE(arena.game.bot_can_see(eye_b, through)); // popped, still blooming

    arena.step(static_cast<int>(kSmokeBloomSeconds * 128.0f) + 4);
    EXPECT_FALSE(arena.game.bot_can_see(eye_b, through));
    EXPECT_TRUE(arena.game.bot_can_see(eye_b, beside));

    arena.buy(arena.a, kFlash);
    arena.throw_a(kFlash, kDown);
    arena.step(kFuseTicks, -90.0f); // B looks back at the cloud
    EXPECT_EQ(arena.B().flash_serial, 0);
    EXPECT_EQ(arena.B().flash_amount, 0);

    // The cloud has thinned out: the same look is clear again, and a wall still blocks.
    arena.step(static_cast<int>(kSmokeDuration * 128.0f));
    EXPECT_TRUE(arena.game.bot_can_see(eye_b, through));

    GameServerConfig walled = arena_config(Vec3{0.0f, 300.0f, 0.0f});
    StaticMaterialBox wall;
    wall.box = Aabb{{-20.0f, 40.0f, 0.0f}, {20.0f, 80.0f, 200.0f}};
    walled.combat_walls.push_back(wall);
    GameServer behind{walled, rules128(), CollisionWorld{}};
    EXPECT_FALSE(behind.bot_can_see({0.0f, 0.0f, 64.0f}, {0.0f, 300.0f, 64.0f}));
    EXPECT_TRUE(behind.bot_can_see({0.0f, 0.0f, 64.0f}, {200.0f, 0.0f, 64.0f}));
}

TEST(GrenadeServer, SmokeDeploysAtRestAndExpires) {
    Arena arena{arena_config(Vec3{600.0f, 0.0f, 0.0f})};
    arena.buy(arena.a, kSmoke);
    arena.throw_a(kSmoke, kDown);
    arena.step(3 * 128);
    ASSERT_EQ(arena.game.grenades().size(), 1u);
    WorldSnapshot snapshot = arena.game.build_snapshot();
    ASSERT_EQ(snapshot.grenades.size(), 1u);
    EXPECT_EQ(snapshot.grenades.front().state, GrenadeState::smoking);
    arena.step(static_cast<int>(kSmokeDuration * 128.0f));
    EXPECT_TRUE(arena.game.grenades().empty());
}

TEST(GrenadeServer, ThrowBlocksGunFireBrieflyAndRethrowsWait) {
    Arena arena{arena_config(Vec3{600.0f, 0.0f, 0.0f})};
    arena.buy(arena.a, kFlash);
    arena.buy(arena.a, kFlash);
    arena.throw_a(kFlash, {1.0f, 0.0f, 0.0f});
    arena.throw_a(kFlash, {1.0f, 0.0f, 0.0f}); // inside the cooldown
    EXPECT_EQ(arena.A().throws_accepted, 1u);
    EXPECT_EQ(arena.A().throws_rejected, 1u);
    EXPECT_EQ(arena.A().grenades[kFlash], 1); // a rejected throw costs nothing
    EXPECT_FALSE(arena.fire_a({0.0f, 1.0f, 0.0f}));
    arena.step(static_cast<int>(kThrowRecoverySeconds * 128.0) + 1);
    EXPECT_TRUE(arena.fire_a({0.0f, 1.0f, 0.0f}));
    arena.step(static_cast<int>(kThrowCooldownSeconds * 128.0));
    arena.throw_a(kFlash, {1.0f, 0.0f, 0.0f});
    EXPECT_EQ(arena.A().throws_accepted, 2u);
}

TEST(GrenadeServer, NoThrowsDuringFreezeTimeOrReplays) {
    Arena frozen{arena_config(Vec3{600.0f, 0.0f, 0.0f}, 10.0)};
    frozen.buy(frozen.a, kHe);
    frozen.throw_a(kHe, {1.0f, 0.0f, 0.0f});
    EXPECT_EQ(frozen.A().throws_rejected, 1u);
    EXPECT_EQ(frozen.A().grenades[kHe], 1);

    Arena live{arena_config(Vec3{600.0f, 0.0f, 0.0f})};
    live.buy(live.a, kFlash);
    live.buy(live.a, kFlash);
    live.throw_a(kFlash, {1.0f, 0.0f, 0.0f});
    live.step(static_cast<int>(kThrowCooldownSeconds * 128.0) + 1);
    --live.throw_sequence; // replay the same sequence
    live.throw_a(kFlash, {1.0f, 0.0f, 0.0f});
    EXPECT_EQ(live.A().throws_accepted, 1u);
    EXPECT_EQ(live.A().grenades[kFlash], 1);
}

TEST(GrenadeServer, ThrowSequencesAcceptForwardWrapAndRejectReplay) {
    Arena arena{arena_config(Vec3{600.0f, 0.0f, 0.0f})};
    arena.buy(arena.a, kHe);

    ThrowRequest max_minus_one;
    max_minus_one.sequence = std::numeric_limits<uint32_t>::max() - 1;
    max_minus_one.client_tick = arena.tick;
    max_minus_one.grenade = kHe;
    max_minus_one.direction = {1.0f, 0.0f, 0.0f};
    deliver(arena.game, arena.a, serialize_throw_request(max_minus_one));
    arena.step(static_cast<int>(kThrowCooldownSeconds * 128.0) + 1);

    ThrowRequest maximum = max_minus_one;
    maximum.sequence = std::numeric_limits<uint32_t>::max();
    deliver(arena.game, arena.a, serialize_throw_request(maximum));
    arena.step(static_cast<int>(kThrowCooldownSeconds * 128.0) + 1);

    ThrowRequest wrapped = maximum;
    wrapped.sequence = 0;
    deliver(arena.game, arena.a, serialize_throw_request(wrapped));
    arena.step(static_cast<int>(kThrowCooldownSeconds * 128.0) + 1);

    EXPECT_GE(arena.A().throws_accepted, 1u);
}

TEST(GrenadeServer, InvalidDirectionsAreRejected) {
    Arena arena{arena_config(Vec3{600.0f, 0.0f, 0.0f})};
    arena.buy(arena.a, kHe);
    ThrowRequest request;
    request.sequence = 1;
    request.client_tick = arena.tick;
    request.grenade = kHe;
    request.direction = {0.0f, 0.0f, 0.0f};
    deliver(arena.game, arena.a, serialize_throw_request(request));
    request.sequence = 2;
    request.direction = {0.0f, 0.0f, 1.0f}; // straight up, beyond the pitch clamp
    deliver(arena.game, arena.a, serialize_throw_request(request));
    arena.step();
    EXPECT_EQ(arena.A().throws_rejected, 0u);
    EXPECT_EQ(arena.A().grenades[kHe], 1);
}

TEST(GrenadeServer, DeathLosesGrenadesAndEnemyCountsAreHidden) {
    Arena arena{arena_config(Vec3{200.0f, 0.0f, 0.0f})};
    arena.buy(arena.b, kSmoke);
    WorldSnapshot as_t = arena.game.build_snapshot_for(game::Team::terrorists);
    WorldSnapshot as_ct = arena.game.build_snapshot_for(game::Team::counter_terrorists);
    EXPECT_EQ(as_t.players[1].grenades[kSmoke], 0);  // enemy utility hidden
    EXPECT_EQ(as_ct.players[1].grenades[kSmoke], 1); // own team sees it

    for (int i = 0; i < 20 && arena.B().alive; ++i) { // pistol at the chest until B dies
        (void)arena.fire_a(arena.B().state.position - arena.A().state.position);
        arena.step(32);
    }
    ASSERT_FALSE(arena.B().alive);
    EXPECT_EQ(arena.B().grenades[kSmoke], 0);
}

TEST(GrenadeProtocol, ThrowRequestRoundTripsAndRejectsBadValues) {
    ThrowRequest request;
    request.sequence = 7;
    request.client_tick = 99;
    request.grenade = kSmoke;
    request.direction = {0.0f, 1.0f, 0.0f};
    request.lob = true;
    request.session_generation = 0x123456789ABCDEF0ull;
    ThrowRequest parsed;
    ASSERT_TRUE(deserialize_throw_request(serialize_throw_request(request), parsed));
    EXPECT_EQ(parsed.sequence, 7u);
    EXPECT_EQ(parsed.client_tick, 99u);
    EXPECT_EQ(parsed.grenade, kSmoke);
    EXPECT_TRUE(parsed.lob);
    EXPECT_EQ(parsed.session_generation, 0x123456789ABCDEF0ull);
    EXPECT_EQ(peek_packet_type(serialize_throw_request(request)), PacketType::throw_grenade);

    std::vector<uint8_t> bytes = serialize_throw_request(request);
    bytes[14] = static_cast<uint8_t>(GrenadeType::count); // past the last grenade type
    EXPECT_FALSE(deserialize_throw_request(bytes, parsed));
    bytes = serialize_throw_request(request);
    ASSERT_GE(bytes.size(), 9u);
    const std::size_t lob_offset =
        bytes.size() - 9; // 1-byte lob precedes 8-byte session_generation
    ASSERT_EQ(bytes[lob_offset], 1u);
    bytes[lob_offset] = 2; // lob flag must be 0 or 1
    EXPECT_FALSE(deserialize_throw_request(bytes, parsed));
    bytes = serialize_throw_request(request);
    bytes.push_back(0); // trailing byte
    EXPECT_FALSE(deserialize_throw_request(bytes, parsed));
    bytes = serialize_throw_request(request);
    bytes.pop_back(); // truncated
    EXPECT_FALSE(deserialize_throw_request(bytes, parsed));
    request.direction.x = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(deserialize_throw_request(serialize_throw_request(request), parsed));
}

TEST(GrenadeProtocol, SnapshotCarriesGrenadesCountsAndFlash) {
    WorldSnapshot snapshot;
    PlayerSnapshot player;
    player.player_id = 3;
    player.grenades = {1, 2, 1};
    player.flash_serial = 5;
    player.flash_amount = 200;
    snapshot.players.push_back(player);
    snapshot.grenades.push_back({42, kSmoke, GrenadeState::smoking, {1.0f, 2.0f, 3.0f}, 3});
    snapshot.grenades.push_back({43, kMolotov, GrenadeState::burning, {4.0f, 5.0f, 6.0f}, 3});
    snapshot.grenades.push_back({44, kDecoy, GrenadeState::decoying, {7.0f, 8.0f, 9.0f}, 3});
    WorldSnapshot parsed;
    ASSERT_TRUE(deserialize_snapshot(serialize_snapshot(snapshot), parsed));
    ASSERT_EQ(parsed.players.size(), 1u);
    EXPECT_EQ(parsed.players[0].grenades, (std::array<uint8_t, kGrenadeTypes>{1, 2, 1}));
    EXPECT_EQ(parsed.players[0].flash_serial, 5);
    EXPECT_EQ(parsed.players[0].flash_amount, 200);
    ASSERT_EQ(parsed.grenades.size(), 3u);
    EXPECT_EQ(parsed.grenades[0].id, 42);
    EXPECT_EQ(parsed.grenades[0].state, GrenadeState::smoking);
    EXPECT_EQ(parsed.grenades[0].thrower_id, 3u);
    EXPECT_EQ(parsed.grenades[1].state, GrenadeState::burning);
    EXPECT_EQ(parsed.grenades[2].state, GrenadeState::decoying);

    std::vector<uint8_t> bytes = serialize_snapshot(snapshot);
    bytes.push_back(0);
    EXPECT_FALSE(deserialize_snapshot(bytes, parsed)); // trailing bytes
}

TEST(GrenadeServer, HeKillIsCreditedToTheThrower) {
    Arena arena{arena_config(Vec3{60.0f, 0.0f, 0.0f})};
    arena.buy(arena.a, kHe);
    for (int i = 0; i < 3; ++i) { // leg shots wear B down without killing
        (void)arena.fire_a(arena.B().state.position + Vec3{0.0f, 0.0f, 8.0f} -
                           (arena.A().state.position +
                            Vec3{0.0f, 0.0f, Movement{rules128()}.eye_height(arena.A().state)}));
        arena.step(32);
    }
    ASSERT_TRUE(arena.B().alive);
    ASSERT_LT(arena.B().health, 60.0f);
    const int32_t money_before = arena.money_a();
    arena.throw_a(kHe, kDown);
    arena.step(kFuseTicks);
    EXPECT_FALSE(arena.B().alive);
    EXPECT_EQ(arena.B().last_killer_id, arena.A().player_id);
    EXPECT_EQ(arena.game.match().find_player(arena.A().player_id)->kills, 1);
    EXPECT_GE(arena.money_a(), money_before + kHeKillReward);
}

TEST(GrenadeServer, FireAndDecoyAreBoughtByTheRightTeam) {
    Arena arena{arena_config(Vec3{600.0f, 0.0f, 0.0f})};
    const int32_t start_a = arena.money_a();
    const int32_t start_b = arena.game.match().find_player(arena.B().player_id)->money;
    arena.buy(arena.a, kMolotov);
    arena.buy(arena.a, kMolotov);    // limit 1
    arena.buy(arena.a, kIncendiary); // terrorists cannot
    arena.buy(arena.a, kDecoy);
    arena.buy(arena.b, kIncendiary);
    arena.buy(arena.b, kMolotov); // counter-terrorists cannot
    arena.buy(arena.b, kDecoy);
    EXPECT_EQ(arena.A().grenades[kMolotov], 1);
    EXPECT_EQ(arena.A().grenades[kIncendiary], 0);
    EXPECT_EQ(arena.A().grenades[kDecoy], 1);
    EXPECT_EQ(arena.B().grenades[kIncendiary], 1);
    EXPECT_EQ(arena.B().grenades[kMolotov], 0);
    EXPECT_EQ(arena.B().grenades[kDecoy], 1);
    EXPECT_EQ(arena.money_a(), start_a - kGrenadePrice[kMolotov] - kGrenadePrice[kDecoy]);
    EXPECT_EQ(start_b - arena.game.match().find_player(arena.B().player_id)->money,
              kGrenadePrice[kIncendiary] + kGrenadePrice[kDecoy]);
    EXPECT_EQ(arena.A().actions_rejected, 2u);
    EXPECT_EQ(arena.B().actions_rejected, 1u);
}

TEST(GrenadeServer, MolotovBurnsTheThrowerAndIgnoresArmor) {
    Arena arena{arena_config(Vec3{600.0f, 0.0f, 0.0f})};
    deliver(arena.game, arena.a, serialize_buy_request({1, kBuyBodyArmor}));
    arena.action_sequence_a = 1;
    arena.buy(arena.a, kMolotov);
    ASSERT_EQ(arena.A().armor, 100.0f);
    arena.throw_a(kMolotov, kDown);
    for (int i = 0; i < 3 * 128 && (arena.game.grenades().empty() ||
                                    arena.game.grenades().front().detonated_at < 0.0);
         ++i) {
        arena.step();
    }
    ASSERT_FALSE(arena.game.grenades().empty());
    EXPECT_EQ(arena.game.build_snapshot().grenades.front().state, GrenadeState::burning);
    const float health_at_pop = arena.A().health;
    arena.step(128);
    EXPECT_LT(arena.A().health,
              health_at_pop - 20.0f); // the patch rests a short throw from his feet
    EXPECT_GT(arena.A().health, 0.0f);
    EXPECT_EQ(arena.A().armor, 100.0f);
    EXPECT_EQ(arena.B().health, 100.0f);
}

TEST(GrenadeServer, SmokePutsOutAMolotovBeforeItBurns) {
    Arena arena{arena_config(Vec3{600.0f, 0.0f, 0.0f})};
    arena.buy(arena.a, kSmoke);
    arena.throw_a(kSmoke, kDown);
    for (int i = 0; i < 6 * 128 && (arena.game.grenades().empty() ||
                                    arena.game.grenades().front().detonated_at < 0.0);
         ++i) {
        arena.step();
    }
    ASSERT_EQ(arena.game.build_snapshot().grenades.front().state, GrenadeState::smoking);
    arena.buy(arena.a, kMolotov);
    arena.throw_a(kMolotov, kDown);
    for (int i = 0; i < 3 * 128; ++i) {
        arena.step();
    }
    ASSERT_EQ(arena.game.grenades().size(), 1u);
    EXPECT_EQ(arena.game.grenades().front().grenade.type, GrenadeType::smoke);
    EXPECT_EQ(arena.A().health, 100.0f);
}

TEST(GrenadeServer, DecoyDrawsAnIdleBotThatCanSeeIt) {
    GameServerConfig config = arena_config(Vec3{0.0f, 300.0f, 0.0f});
    config.max_clients = 4;
    Arena arena{config};
    ASSERT_NE(arena.game.add_bot(game::Team::counter_terrorists, "Ear", true), 0u);
    arena.buy(arena.a, kDecoy);
    arena.throw_a(kDecoy, kDown);
    bool decoying = false;
    for (int i = 0; i < 3 * 128 && !decoying; ++i) {
        arena.step();
        for (const GrenadeSnapshot& grenade : arena.game.build_snapshot().grenades) {
            decoying = decoying || grenade.state == GrenadeState::decoying;
        }
    }
    ASSERT_TRUE(decoying);
    arena.step(); // drive_bot already ran on the tick the decoy started
    const ClientSession* ear = nullptr;
    for (const ClientSession& session : arena.game.sessions()) {
        if (session.bot) {
            ear = &session;
        }
    }
    ASSERT_NE(ear, nullptr);
    EXPECT_NEAR(ear->last_yaw_degrees, -90.0f, 12.0f);

    GameServerConfig walled = arena_config(Vec3{0.0f, 300.0f, 0.0f});
    walled.max_clients = 4;
    StaticMaterialBox wall;
    wall.box = Aabb{{-500.0f, 40.0f, 0.0f}, {500.0f, 80.0f, 200.0f}};
    walled.combat_walls.push_back(wall);
    Arena blocked{walled};
    ASSERT_NE(blocked.game.add_bot(game::Team::counter_terrorists, "Ear", true), 0u);
    blocked.buy(blocked.a, kDecoy);
    blocked.throw_a(kDecoy, kDown);
    for (int i = 0; i < 3 * 128; ++i) {
        blocked.step();
    }
    blocked.step();
    const ClientSession* deaf = nullptr;
    for (const ClientSession& session : blocked.game.sessions()) {
        if (session.bot) {
            deaf = &session;
        }
    }
    ASSERT_NE(deaf, nullptr);
    EXPECT_NEAR(deaf->last_yaw_degrees, 0.0f, 0.1f);
}

TEST(GrenadeServer, ThrowThroughSimulatedNetworkDamagesTheOtherPlayer) {
    Arena arena{arena_config(Vec3{80.0f, 0.0f, 0.0f})};
    arena.buy(arena.a, kHe);
    SimulatedNetwork link{{50.0, 0.0, 0.0}, 7};

    ThrowRequest request;
    request.sequence = 1;
    request.client_tick = arena.tick;
    request.grenade = kHe;
    request.direction = normalized(kDown);
    double now = 0.0;
    link.send(serialize_throw_request(request), now);

    bool accepted = false;
    for (int i = 0; i < 16 && !accepted; ++i) {
        now += 1.0 / 128.0;
        for (const std::vector<uint8_t>& packet : link.receive(now)) {
            deliver(arena.game, arena.a, packet);
        }
        if (i < 5) {
            EXPECT_EQ(arena.A().throws_accepted, 0u);
            EXPECT_TRUE(arena.game.grenades().empty());
        }
        arena.step();
        accepted = arena.A().throws_accepted == 1u;
    }
    EXPECT_EQ(arena.A().throws_accepted, 1u);
    EXPECT_EQ(arena.A().grenades[kHe], 0u);
    arena.step(kFuseTicks);
    EXPECT_LT(arena.B().health, 100.0f);
    EXPECT_EQ(arena.B().last_killer_id, 0u); // hurt, not killed, at 80 units
}

TEST(SmokeHoles, HolesOpenTheSightLineAndOnlyWhereTheyCover) {
    const Vec3 centre{0.0f, 0.0f, 0.0f};
    const std::array<Vec3, 1> centres{centre};
    const Vec3 from{-300.0f, 0.0f, 0.0f};
    const Vec3 to{300.0f, 0.0f, 0.0f};
    EXPECT_TRUE(smoke_blocks_sight(from, to, centres, std::span<const SmokeHole>{}));
    // A hole covering the whole crossing opens the line; a small one does not.
    const std::array<SmokeHole, 1> big{SmokeHole{centre, 160.0f, 10.0}};
    EXPECT_FALSE(smoke_blocks_sight(from, to, centres, big));
    const std::array<SmokeHole, 1> small{SmokeHole{centre, 14.0f, 10.0}};
    EXPECT_TRUE(smoke_blocks_sight(from, to, centres, small));
}
