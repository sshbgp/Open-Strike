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

[[nodiscard]] ServerWelcome welcome_from(const std::vector<ServerMessage>& messages) {
    ServerWelcome welcome;
    if (!messages.empty()) {
        (void)deserialize_server_welcome(messages.front().data, welcome);
    }
    return welcome;
}

} // namespace

TEST(GameServer, HandshakeAssignsStablePlayerId) {
    GameServer game{test_config(), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 5000};

    const auto first = game.handle_packet(endpoint, serialize_client_hello({}), 0.0);
    ASSERT_EQ(first.size(), 1u);
    const ServerWelcome a = welcome_from(first);
    EXPECT_EQ(a.player_id, 1u);

    const auto second = game.handle_packet(endpoint, serialize_client_hello({}), 0.0);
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

    EXPECT_EQ(welcome_from(game.handle_packet(a, serialize_client_hello({}), 0.0)).player_id, 1u);
    EXPECT_EQ(welcome_from(game.handle_packet(b, serialize_client_hello({}), 0.0)).player_id, 2u);
    EXPECT_TRUE(game.handle_packet(c, serialize_client_hello({}), 0.0).empty());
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

    deliver(game, endpoint, serialize_input_command(input_command(1, 100)), 0.0);
    game.tick(0.0);
    deliver(game, endpoint, serialize_input_command(input_command(2, 10)), 0.0);

    EXPECT_EQ(game.sessions().front().commands_rejected, 1u);
}

TEST(GameServer, ServerShotAppliesDamageWithRewind) {
    GameServer game{test_config(2), test_rules(), CollisionWorld{}};
    const Endpoint a{"127.0.0.1", 9100};
    const Endpoint b{"127.0.0.1", 9101};

    ASSERT_EQ(welcome_from(game.handle_packet(a, serialize_client_hello({}), 0.0)).player_id, 1u);
    ASSERT_EQ(welcome_from(game.handle_packet(b, serialize_client_hello({}), 0.0)).player_id, 2u);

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
    deliver(game, a, serialize_shot_request(shot), 0.0);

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
    (void)game.handle_packet(a, serialize_client_hello({}), 0.0);
    (void)game.handle_packet(b, serialize_client_hello({}), 0.0);
    game.tick(0.0);

    BuyRequest buy{1, 0};
    deliver(game, a, serialize_buy_request(buy), 0.0);
    ASSERT_EQ(game.sessions().front().weapon_slot, WeaponSlot::rifle);

    ShotRequest shot;
    shot.sequence = 1;
    shot.client_tick = 1;
    shot.origin = {0.0f, 0.0f, 64.0f};
    shot.direction = {1.0f, 0.0f, 0.0f};
    deliver(game, a, serialize_shot_request(shot), 0.0);

    const ClientSession* target = session_by_id(game, 2);
    ASSERT_NE(target, nullptr);
    EXPECT_FLOAT_EQ(target->health, 100.0f);
    EXPECT_EQ(game.sessions().front().rifle_state.ammo_in_mag, 29);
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
    (void)game.handle_packet(endpoint, serialize_client_hello({}), 0.0);

    BuyRequest buy{1, 1}; // armor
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
        (void)game.handle_packet(endpoint, serialize_client_hello({}), 0.0);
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
    (void)game.handle_packet(a, serialize_client_hello({}), 0.0);
    (void)game.handle_packet(b, serialize_client_hello({}), 0.0);

    deliver(game, a, serialize_input_command(input_command(1, 1)), 0.0);
    game.tick(0.0);

    ShotRequest shot;
    shot.sequence = 1;
    shot.client_tick = 1;
    shot.origin = {1000.0f, 1000.0f, 1000.0f};
    shot.direction = {1.0f, 0.0f, 0.0f};
    deliver(game, a, serialize_shot_request(shot), 0.0);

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
    (void)game.handle_packet(a, serialize_client_hello({}), 0.0);
    (void)game.handle_packet(b, serialize_client_hello({}), 0.0);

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
    (void)game.handle_packet(endpoint, serialize_client_hello({}), 0.0);

    BuyRequest buy;
    buy.sequence = 1;
    buy.item = 1; // armor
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
    (void)game.handle_packet(a, serialize_client_hello({}), 0.0);
    (void)game.handle_packet(b, serialize_client_hello({}), 0.0);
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
    (void)game.handle_packet(a, serialize_client_hello({}), 0.0);
    (void)game.handle_packet(b, serialize_client_hello({}), 0.0);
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
    (void)game.handle_packet(a, serialize_client_hello({}), 0.0);
    (void)game.handle_packet(b, serialize_client_hello({}), 0.0);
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
    (void)game.handle_packet(endpoint, serialize_client_hello({}), 0.0);
    game.tick(0.0);

    EXPECT_TRUE(game.match().is_pistol_round());
    EXPECT_EQ(game.sessions().front().weapon_slot, WeaponSlot::pistol);
    const WorldSnapshot snapshot = game.build_snapshot();
    ASSERT_EQ(snapshot.players.size(), 1u);
    EXPECT_EQ(snapshot.players[0].weapon_slot, 0);
    EXPECT_EQ(snapshot.players[0].ammo, 20);
    EXPECT_EQ(snapshot.players[0].reserve, 60);
}

TEST(GameServer, BuyRifleFireAndReload) {
    GameServerConfig config = test_config(1);
    config.match_config.starting_money = 5000;
    GameServer game{config, test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 9810};
    (void)game.handle_packet(endpoint, serialize_client_hello({}), 0.0);
    game.tick(0.0); // live

    BuyRequest buy{1, 0}; // rifle
    deliver(game, endpoint, serialize_buy_request(buy), 0.0);
    EXPECT_EQ(game.sessions().front().weapon_slot, WeaponSlot::rifle);
    EXPECT_EQ(game.match().find_player(1)->money, 5000 - 2700);
    EXPECT_EQ(game.sessions().front().rifle_state.ammo_in_mag, 30);

    ShotRequest shot;
    shot.sequence = 1;
    shot.client_tick = 1;
    shot.origin = {0.0f, 0.0f, 64.0f};
    shot.direction = {1.0f, 0.0f, 0.0f};
    deliver(game, endpoint, serialize_shot_request(shot), 0.0);
    EXPECT_EQ(game.sessions().front().rifle_state.ammo_in_mag, 29);

    ReloadRequest reload{1};
    deliver(game, endpoint, serialize_reload_request(reload), 0.0);
    EXPECT_TRUE(game.sessions().front().rifle_state.reloading);

    for (int i = 0; i < 400; ++i) {
        game.tick(0.0);
    }
    EXPECT_FALSE(game.sessions().front().rifle_state.reloading);
    EXPECT_EQ(game.sessions().front().rifle_state.ammo_in_mag, 30);
}

TEST(GameServer, PlayerCollisionBlocksMovement) {
    GameServer game{test_config(2), test_rules(), CollisionWorld{}};
    const Endpoint a{"127.0.0.1", 9820};
    const Endpoint b{"127.0.0.1", 9821};
    (void)game.handle_packet(a, serialize_client_hello({}), 0.0);
    (void)game.handle_packet(b, serialize_client_hello({}), 0.0);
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

    for (uint32_t i = 1; i <= 6; ++i) {
        deliver(game, endpoint, serialize_input_command(input_command(i, i)), 0.0);
    }

    ASSERT_EQ(game.client_count(), 1u);
    const ClientSession& session = game.sessions().front();
    EXPECT_EQ(session.packets_in_window, 6u);
    EXPECT_EQ(session.packets_rejected, 1u);
    EXPECT_EQ(session.commands_received, 5u);
}
TEST(GameServer, AnswersTimePingWithServerClock) {
    GameServer game{test_config(1), test_rules(), CollisionWorld{}};
    const Endpoint endpoint{"127.0.0.1", 6300};

    (void)game.handle_packet(endpoint, serialize_client_hello({}), 0.0);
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
    (void)game.handle_packet(endpoint, serialize_client_hello({}), 0.0);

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
