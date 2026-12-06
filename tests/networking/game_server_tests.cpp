#include "server/simulation/game_server.h"

#include <gtest/gtest.h>

#include <array>
#include <vector>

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
    (void)game.handle_packet(from, data, now);
}

// Like a real client: the input for `tick` is simulated before a shot on that tick is resolved.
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
    EXPECT_EQ(game.history().size(), 2u);

    const auto rewound = game.history().rewind(1, 1);
    ASSERT_TRUE(rewound.has_value());
    EXPECT_FLOAT_EQ(rewound->state.position.x, snapshot.players[0].position.x);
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

    BuyRequest buy{1, *find_weapon("rifle")};
    deliver(game, a, serialize_buy_request(buy), 0.0);
    ASSERT_EQ(game.sessions().front().active_slot, WeaponSlot::primary);
    wait_for_draw(game);
    send_still_input(game, a, 1);

    ShotRequest shot;
    shot.sequence = 1;
    shot.client_tick = 1;
    shot.origin = {0.0f, 0.0f, 64.0f};
    shot.direction = {1.0f, 0.0f, 0.0f};
    shot.weapon_id = *find_weapon("rifle");
    deliver(game, a, serialize_shot_request(shot), 0.0);
    game.tick(0.0);
    EXPECT_EQ(game.sessions().front().shots_rejected, 0u);

    const ClientSession* target = session_by_id(game, 2);
    ASSERT_NE(target, nullptr);
    EXPECT_FLOAT_EQ(target->health, 100.0f);
    EXPECT_EQ(primary_state(game).ammo_in_mag, 29);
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

    PlantRequest plant;
    plant.sequence = 1;
    plant.position = {0.0f, 0.0f, 0.0f};
    deliver(game, endpoints[0], serialize_plant_request(plant), 0.0);
    EXPECT_TRUE(game.match().bomb().planted);

    PlantRequest outside;
    outside.sequence = 2;
    outside.position = {500.0f, 500.0f, 0.0f};
    deliver(game, endpoints[0], serialize_plant_request(outside), 0.0);
    EXPECT_EQ(game.sessions().front().actions_rejected, 1u);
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

    PlantRequest plant;
    plant.sequence = 1;
    plant.position = {0.0f, 0.0f, 0.0f};
    deliver(game, a, serialize_plant_request(plant), 0.0);
    EXPECT_TRUE(game.match().bomb().planted);

    DefuseRequest defuse;
    defuse.sequence = 1;
    deliver(game, b, serialize_defuse_request(defuse), 0.0);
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

    PlantRequest plant;
    plant.sequence = 1;
    plant.position = {0.0f, 0.0f, 0.0f};
    deliver(game, a, serialize_plant_request(plant), 0.0);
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

    PlantRequest plant;
    plant.sequence = 1;
    plant.position = {1000.0f, 0.0f, 0.0f};
    deliver(game, a, serialize_plant_request(plant), 0.0); // outside site
    EXPECT_FALSE(game.match().bomb().planted);

    plant.position = {0.0f, 0.0f, 0.0f};
    deliver(game, b, serialize_plant_request(plant), 0.0); // CT cannot plant
    EXPECT_FALSE(game.match().bomb().planted);
    EXPECT_EQ(game.sessions().front().actions_rejected + game.sessions().back().actions_rejected,
              2u);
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

    const WeaponId rifle = *find_weapon("rifle");
    BuyRequest buy{1, rifle};
    deliver(game, endpoint, serialize_buy_request(buy), 0.0);
    EXPECT_EQ(game.sessions().front().active_weapon_id(), rifle);
    EXPECT_EQ(game.match().find_player(1)->money, 5000 - weapon_def(rifle).price);
    EXPECT_EQ(primary_state(game).ammo_in_mag, 30);
    wait_for_draw(game);
    send_still_input(game, endpoint, 1);

    ShotRequest shot;
    shot.sequence = 1;
    shot.client_tick = 1;
    shot.origin = {0.0f, 0.0f, 64.0f};
    shot.direction = {1.0f, 0.0f, 0.0f};
    shot.weapon_id = rifle;
    deliver(game, endpoint, serialize_shot_request(shot), 0.0);
    ReloadRequest reload{1};
    deliver(game, endpoint, serialize_reload_request(reload), 0.0);
    game.tick(0.0); // the shot, then the reload queued behind it
    EXPECT_EQ(primary_state(game).ammo_in_mag, 29);
    EXPECT_TRUE(primary_state(game).reloading);

    for (int i = 0; i < 400; ++i) {
        game.tick(0.0);
    }
    EXPECT_FALSE(primary_state(game).reloading);
    EXPECT_EQ(primary_state(game).ammo_in_mag, 30);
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
    deliver(game, attacker, serialize_select_weapon({1, 2}), 0.0);
    game.tick(0.0);
    EXPECT_EQ(a.active_slot, WeaponSlot::melee);
    deliver(game, attacker, serialize_select_weapon({2, 0}), 0.0);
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
