#include "engine/networking/protocol.h"
#include "engine/weapons/weapon_def.h"

#include <gtest/gtest.h>

#include <limits>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>

namespace {

using namespace ose;
using namespace ose::net;

TEST(Protocol, InputCommandRoundTrip) {
    InputCommand command;
    command.sequence = 42;
    command.client_tick = 1337;
    command.movement.wish_dir = {0.0f, -1.0f, 0.0f};
    command.movement.jump = true;
    command.movement.crouch = false;
    command.movement.walk = true;
    command.yaw_degrees = -37.5f;

    const std::vector<uint8_t> bytes = serialize_input_command(command);
    InputCommand decoded;
    ASSERT_TRUE(deserialize_input_command(bytes, decoded));

    EXPECT_EQ(decoded.sequence, command.sequence);
    EXPECT_EQ(decoded.client_tick, command.client_tick);
    EXPECT_FLOAT_EQ(decoded.movement.wish_dir.x, command.movement.wish_dir.x);
    EXPECT_FLOAT_EQ(decoded.movement.wish_dir.y, command.movement.wish_dir.y);
    EXPECT_FLOAT_EQ(decoded.movement.wish_dir.z, command.movement.wish_dir.z);
    EXPECT_TRUE(decoded.movement.jump);
    EXPECT_FALSE(decoded.movement.crouch);
    EXPECT_TRUE(decoded.movement.walk);
    EXPECT_FLOAT_EQ(decoded.yaw_degrees, command.yaw_degrees);
}

TEST(Protocol, SnapshotRoundTrip) {
    WorldSnapshot snapshot;
    snapshot.server_time = 12.5;
    snapshot.server_tick = 1600;
    snapshot.players.resize(2);

    snapshot.players[0].player_id = 1;
    snapshot.players[0].name = "Alpha";
    snapshot.players[0].position = {10.0f, 20.0f, 30.0f};
    snapshot.players[0].velocity = {1.0f, 2.0f, 3.0f};
    snapshot.players[0].health = 87.0f;
    snapshot.players[0].armor = 42.0f;
    snapshot.players[0].ducking = 0.25f;
    snapshot.players[0].grounded = true;
    snapshot.players[0].jump_held = false;
    snapshot.players[0].last_processed_command = 77;
    snapshot.players[0].yaw_degrees = 45.0f;
    snapshot.players[0].kills = 7;
    snapshot.players[0].deaths = 3;
    snapshot.players[0].ping_ms = 23;
    snapshot.players[0].last_killer_id = 2;

    snapshot.players[1].player_id = 2;
    snapshot.players[1].position = {-10.0f, -20.0f, -30.0f};
    snapshot.players[1].velocity = {-1.0f, -2.0f, -3.0f};
    snapshot.players[1].ducking = 1.0f;
    snapshot.players[1].grounded = false;
    snapshot.players[1].jump_held = true;
    snapshot.players[1].last_processed_command = 78;

    const std::vector<uint8_t> bytes = serialize_snapshot(snapshot);
    WorldSnapshot decoded;
    ASSERT_TRUE(deserialize_snapshot(bytes, decoded));

    EXPECT_DOUBLE_EQ(decoded.server_time, snapshot.server_time);
    EXPECT_EQ(decoded.server_tick, snapshot.server_tick);
    ASSERT_EQ(decoded.players.size(), 2u);
    EXPECT_EQ(decoded.players[0].player_id, 1u);
    EXPECT_FLOAT_EQ(decoded.players[0].position.y, 20.0f);
    EXPECT_FLOAT_EQ(decoded.players[0].health, 87.0f);
    EXPECT_FLOAT_EQ(decoded.players[0].armor, 42.0f);
    EXPECT_FLOAT_EQ(decoded.players[0].ducking, 0.25f);
    EXPECT_TRUE(decoded.players[0].grounded);
    EXPECT_FALSE(decoded.players[0].jump_held);
    EXPECT_EQ(decoded.players[0].last_processed_command, 77u);
    EXPECT_FLOAT_EQ(decoded.players[0].yaw_degrees, 45.0f);
    EXPECT_EQ(decoded.players[0].name, "Alpha");
    EXPECT_EQ(decoded.players[0].kills, 7);
    EXPECT_EQ(decoded.players[0].deaths, 3);
    EXPECT_EQ(decoded.players[0].ping_ms, 23);
    EXPECT_EQ(decoded.players[0].last_killer_id, 2u);
    EXPECT_FALSE(decoded.players[1].grounded);
    EXPECT_TRUE(decoded.players[1].jump_held);
}

TEST(Protocol, RejectsTruncatedCommand) {
    InputCommand command;
    command.sequence = 1;
    std::vector<uint8_t> bytes = serialize_input_command(command);
    bytes.resize(bytes.size() - 3);
    InputCommand decoded;
    EXPECT_FALSE(deserialize_input_command(bytes, decoded));
}

TEST(Protocol, RejectsWrongVersion) {
    InputCommand command;
    std::vector<uint8_t> bytes = serialize_input_command(command);
    ASSERT_GT(bytes.size(), 4u);
    bytes[4] = 0xFF; // version byte
    InputCommand decoded;
    EXPECT_FALSE(deserialize_input_command(bytes, decoded));
}

TEST(Protocol, RejectsWrongPacketType) {
    WorldSnapshot snapshot;
    std::vector<uint8_t> bytes = serialize_snapshot(snapshot);
    ASSERT_GT(bytes.size(), 5u);
    bytes[5] = static_cast<uint8_t>(PacketType::input_command);
    WorldSnapshot decoded;
    EXPECT_FALSE(deserialize_snapshot(bytes, decoded));
}

} // namespace

TEST(Protocol, HelloWelcomeAndShotRoundTrip) {
    const ClientHello hello{0xDEADBEEF, "Tester", 0x1234'5678'9abc'def0ULL};
    ClientHello decoded_hello;
    ASSERT_TRUE(deserialize_client_hello(serialize_client_hello(hello), decoded_hello));
    EXPECT_EQ(decoded_hello.cookie, hello.cookie);
    ServerChallenge challenge{42};
    ServerChallenge decoded_challenge;
    ASSERT_TRUE(
        deserialize_server_challenge(serialize_server_challenge(challenge), decoded_challenge));
    EXPECT_EQ(decoded_challenge.cookie, 42u);
    EXPECT_EQ(decoded_hello.client_nonce, hello.client_nonce);
    EXPECT_EQ(decoded_hello.name, hello.name);

    ServerWelcome welcome;
    welcome.player_id = 7;
    welcome.server_tick = 1234;
    welcome.server_time = 9.625;
    ServerWelcome decoded_welcome;
    ASSERT_TRUE(deserialize_server_welcome(serialize_server_welcome(welcome), decoded_welcome));
    EXPECT_EQ(decoded_welcome.player_id, welcome.player_id);
    EXPECT_EQ(decoded_welcome.server_tick, welcome.server_tick);
    EXPECT_DOUBLE_EQ(decoded_welcome.server_time, welcome.server_time);

    ShotRequest shot;
    shot.sequence = 3;
    shot.client_tick = 99;
    shot.origin = {1.0f, 2.0f, 64.0f};
    shot.direction = {0.0f, 1.0f, 0.0f};
    shot.weapon_id = 2;
    ShotRequest decoded_shot;
    ASSERT_TRUE(deserialize_shot_request(serialize_shot_request(shot), decoded_shot));
    EXPECT_EQ(decoded_shot.sequence, shot.sequence);
    EXPECT_EQ(decoded_shot.client_tick, shot.client_tick);
    EXPECT_FLOAT_EQ(decoded_shot.origin.z, 64.0f);
    EXPECT_FLOAT_EQ(decoded_shot.direction.y, 1.0f);
    EXPECT_EQ(decoded_shot.weapon_id, 2);

    // v10 has no client scope byte: a packet with the old trailing byte is malformed.
    auto bytes = serialize_shot_request(shot);
    bytes.push_back(1);
    EXPECT_FALSE(deserialize_shot_request(bytes, decoded_shot));
}

TEST(Protocol, WelcomeCarriesTickRateCatalogAndMap) {
    ServerWelcome welcome;
    welcome.player_id = 3;
    welcome.tick_rate = 64;
    welcome.catalog_hash = 0xCAFEF00Du;
    welcome.map_hash = 0x0A9B0001u;
    ServerWelcome decoded;
    ASSERT_TRUE(deserialize_server_welcome(serialize_server_welcome(welcome), decoded));
    EXPECT_EQ(decoded.tick_rate, 64);
    EXPECT_EQ(decoded.catalog_hash, 0xCAFEF00Du);
    EXPECT_EQ(decoded.map_hash, 0x0A9B0001u);

    auto extra = serialize_server_welcome(welcome);
    extra.push_back(0);
    EXPECT_FALSE(deserialize_server_welcome(extra, decoded));

    welcome.tick_rate = 0; // impossible rate
    EXPECT_FALSE(deserialize_server_welcome(serialize_server_welcome(welcome), decoded));
}

TEST(Protocol, ShotRejectsNonFiniteVectors) {
    ShotRequest decoded;
    for (const float bad :
         {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
          -std::numeric_limits<float>::infinity()}) {
        ShotRequest shot;
        shot.origin = {0.0f, bad, 64.0f};
        EXPECT_FALSE(deserialize_shot_request(serialize_shot_request(shot), decoded));
        shot.origin = {0.0f, 0.0f, 64.0f};
        shot.direction = {bad, 0.0f, 0.0f};
        EXPECT_FALSE(deserialize_shot_request(serialize_shot_request(shot), decoded));
    }
}

TEST(Protocol, InputCommandCarriesZoomAndRejectsUnknownFlags) {
    InputCommand command;
    command.sequence = 1;
    command.zoom = true;
    command.use = true;
    InputCommand decoded;
    auto bytes = serialize_input_command(command);
    ASSERT_TRUE(deserialize_input_command(bytes, decoded));
    EXPECT_TRUE(decoded.zoom);
    EXPECT_TRUE(decoded.use);

    // flags byte follows magic(4) version(1) type(1) sequence(4) tick(4) wish_dir(12)
    bytes[26] |= 0x80;
    EXPECT_FALSE(deserialize_input_command(bytes, decoded));
}

TEST(Protocol, OldProtocolVersionIsRejected) {
    auto bytes = serialize_shot_request({});
    bytes[4] = kProtocolVersion - 1;
    ShotRequest decoded;
    EXPECT_FALSE(deserialize_shot_request(bytes, decoded));
}

TEST(Protocol, PeekPacketTypeRejectsGarbage) {
    EXPECT_FALSE(peek_packet_type(std::vector<uint8_t>{1, 2, 3}).has_value());
    const auto type = peek_packet_type(serialize_client_hello({}));
    ASSERT_TRUE(type.has_value());
    EXPECT_EQ(*type, PacketType::client_hello);
}

TEST(Protocol, MatchSnapshotAndActionsRoundTrip) {
    WorldSnapshot snapshot;
    snapshot.round_phase = 2;
    snapshot.round_end_reason = 4;
    snapshot.round_number = 7;
    snapshot.score_terrorists = 3;
    snapshot.score_counter_terrorists = 4;
    snapshot.phase_time_left = 42.5f;
    snapshot.bomb.planted = true;
    snapshot.bomb.dropped = true;
    snapshot.bomb.position = {12.0f, -3.0f, 0.0f};
    snapshot.bomb.timer = 33.0f;
    snapshot.bomb.plant_progress = 0.4f;
    snapshot.bomb.defuse_progress = 0.25f;
    snapshot.bomb.planter_id = 5;

    PlayerSnapshot player;
    player.player_id = 5;
    player.team = 1;
    player.alive = false;
    player.position_known = false;
    player.audible = true;
    player.money = 2500;
    player.active_weapon = 17;
    player.primary_weapon = 17;
    player.secondary_weapon = 2;
    player.equipment_weapon = 9;
    player.ammo = 29;
    player.reserve = 61;
    player.reloading = true;
    player.yaw_degrees = 180.0f;
    player.name = "Bravo";
    player.kills = 11;
    player.deaths = 4;
    player.ping_ms = 41;
    player.last_killer_id = 3;
    player.has_bomb = true;
    player.has_defuse_kit = true;
    player.helmet = true;
    player.spectate_target = 9;
    snapshot.players.push_back(player);

    WorldSnapshot decoded;
    ASSERT_TRUE(deserialize_snapshot(serialize_snapshot(snapshot), decoded));
    EXPECT_EQ(decoded.round_phase, snapshot.round_phase);
    EXPECT_EQ(decoded.round_end_reason, snapshot.round_end_reason);
    EXPECT_EQ(decoded.round_number, snapshot.round_number);
    EXPECT_EQ(decoded.score_terrorists, snapshot.score_terrorists);
    EXPECT_EQ(decoded.score_counter_terrorists, snapshot.score_counter_terrorists);
    EXPECT_FLOAT_EQ(decoded.phase_time_left, snapshot.phase_time_left);
    EXPECT_TRUE(decoded.bomb.planted);
    EXPECT_TRUE(decoded.bomb.dropped);
    EXPECT_FLOAT_EQ(decoded.bomb.timer, snapshot.bomb.timer);
    EXPECT_FLOAT_EQ(decoded.bomb.plant_progress, 0.4f);
    EXPECT_FLOAT_EQ(decoded.bomb.defuse_progress, 0.25f);
    EXPECT_EQ(decoded.bomb.planter_id, 5u);
    ASSERT_EQ(decoded.players.size(), 1u);
    EXPECT_EQ(decoded.players[0].team, 1);
    EXPECT_FALSE(decoded.players[0].alive);
    EXPECT_FALSE(decoded.players[0].position_known);
    EXPECT_TRUE(decoded.players[0].audible);
    EXPECT_EQ(decoded.players[0].money, 2500);
    EXPECT_EQ(decoded.players[0].active_weapon, 17);
    EXPECT_EQ(decoded.players[0].primary_weapon, 17);
    EXPECT_EQ(decoded.players[0].secondary_weapon, 2);
    EXPECT_EQ(decoded.players[0].equipment_weapon, 9);
    EXPECT_EQ(decoded.players[0].ammo, 29);
    EXPECT_EQ(decoded.players[0].reserve, 61);
    EXPECT_TRUE(decoded.players[0].reloading);
    EXPECT_FLOAT_EQ(decoded.players[0].yaw_degrees, 180.0f);
    EXPECT_EQ(decoded.players[0].name, "Bravo");
    EXPECT_EQ(decoded.players[0].kills, 11);
    EXPECT_EQ(decoded.players[0].deaths, 4);
    EXPECT_EQ(decoded.players[0].ping_ms, 41);
    EXPECT_EQ(decoded.players[0].last_killer_id, 3u);
    EXPECT_TRUE(decoded.players[0].has_bomb);
    EXPECT_TRUE(decoded.players[0].has_defuse_kit);
    EXPECT_TRUE(decoded.players[0].helmet);
    EXPECT_EQ(decoded.players[0].spectate_target, 9u);

    TeamRequest team{3, kTeamSpectate};
    TeamRequest decoded_team;
    ASSERT_TRUE(deserialize_team_request(serialize_team_request(team), decoded_team));
    EXPECT_EQ(decoded_team.sequence, 3u);
    EXPECT_EQ(decoded_team.team, kTeamSpectate);

    DisconnectRequest leave{11};
    DisconnectRequest decoded_leave;
    ASSERT_TRUE(deserialize_disconnect(serialize_disconnect(leave), decoded_leave));
    EXPECT_EQ(decoded_leave.sequence, 11u);

    BuyRequest buy{9, 1};
    BuyRequest decoded_buy;
    ASSERT_TRUE(deserialize_buy_request(serialize_buy_request(buy), decoded_buy));
    EXPECT_EQ(decoded_buy.sequence, 9u);
    EXPECT_EQ(decoded_buy.item, 1);

    SelectWeaponRequest select{4, 2};
    SelectWeaponRequest decoded_select;
    ASSERT_TRUE(deserialize_select_weapon(serialize_select_weapon(select), decoded_select));
    EXPECT_EQ(decoded_select.sequence, 4u);
    EXPECT_EQ(decoded_select.slot, 2);
    SelectWeaponRequest equipment{6, 3};
    ASSERT_TRUE(deserialize_select_weapon(serialize_select_weapon(equipment), decoded_select));
    EXPECT_EQ(decoded_select.slot, 3);
    SelectWeaponRequest bad_slot{5, 4};
    EXPECT_FALSE(deserialize_select_weapon(serialize_select_weapon(bad_slot), decoded_select));

    PlantRequest plant{3, {1.0f, 2.0f, 0.0f}};
    PlantRequest decoded_plant;
    ASSERT_TRUE(deserialize_plant_request(serialize_plant_request(plant), decoded_plant));
    EXPECT_EQ(decoded_plant.sequence, 3u);
    EXPECT_FLOAT_EQ(decoded_plant.position.y, 2.0f);

    DefuseRequest defuse{4};
    DefuseRequest decoded_defuse;
    ASSERT_TRUE(deserialize_defuse_request(serialize_defuse_request(defuse), decoded_defuse));
    EXPECT_EQ(decoded_defuse.sequence, 4u);
}

TEST(Protocol, ReloadRequestRoundTrip) {
    ReloadRequest request{77};
    ReloadRequest decoded;
    ASSERT_TRUE(deserialize_reload_request(serialize_reload_request(request), decoded));
    EXPECT_EQ(decoded.sequence, 77u);
    const auto type = peek_packet_type(serialize_reload_request(request));
    ASSERT_TRUE(type.has_value());
    EXPECT_EQ(*type, PacketType::reload_request);
}
TEST(Protocol, InputBatchRoundTrip) {
    std::vector<InputCommand> commands(3);
    for (std::size_t i = 0; i < commands.size(); ++i) {
        commands[i].sequence = static_cast<uint32_t>(10 + i);
        commands[i].client_tick = static_cast<uint32_t>(20 + i);
        commands[i].movement.wish_dir = {1.0f, 0.0f, 0.0f};
        commands[i].movement.jump = i == 2;
        commands[i].yaw_degrees = 45.0f;
    }

    const std::vector<uint8_t> bytes = serialize_input_batch(commands);
    std::vector<InputCommand> decoded;
    ASSERT_TRUE(deserialize_input_batch(bytes, decoded));
    ASSERT_EQ(decoded.size(), commands.size());
    for (std::size_t i = 0; i < commands.size(); ++i) {
        EXPECT_EQ(decoded[i].sequence, commands[i].sequence);
        EXPECT_EQ(decoded[i].client_tick, commands[i].client_tick);
        EXPECT_FLOAT_EQ(decoded[i].yaw_degrees, commands[i].yaw_degrees);
        EXPECT_EQ(decoded[i].movement.jump, commands[i].movement.jump);
    }
}
TEST(Protocol, TimePingPongRoundTrip) {
    const TimePing ping{7, 123.25};
    TimePing decoded_ping;
    ASSERT_TRUE(deserialize_time_ping(serialize_time_ping(ping), decoded_ping));
    EXPECT_EQ(decoded_ping.sequence, ping.sequence);
    EXPECT_DOUBLE_EQ(decoded_ping.client_time, ping.client_time);

    const TimePong pong{7, 123.25, 456.5, 987};
    TimePong decoded_pong;
    ASSERT_TRUE(deserialize_time_pong(serialize_time_pong(pong), decoded_pong));
    EXPECT_EQ(decoded_pong.sequence, pong.sequence);
    EXPECT_DOUBLE_EQ(decoded_pong.client_time, pong.client_time);
    EXPECT_DOUBLE_EQ(decoded_pong.server_time, pong.server_time);
    EXPECT_EQ(decoded_pong.server_tick, pong.server_tick);
}

TEST(Protocol, FixedPacketsRejectTrailingBytes) {
    struct Case {
        std::vector<uint8_t> valid;
        std::function<bool(std::span<const uint8_t>)> deserialize;
    };

    const auto accept = [](std::span<const uint8_t>) { return true; };
    (void)accept;

    InputCommand input;
    std::vector<InputCommand> batch{input};
    TimePing ping;
    TimePong pong;
    ClientHello hello;
    ServerChallenge challenge;
    ServerWelcome welcome;
    ShotRequest shot;
    ThrowRequest thrown;
    BuyRequest buy;
    PlantRequest plant;
    DefuseRequest defuse;
    TeamRequest team;
    DisconnectRequest disconnect;
    DropRequest drop;
    ReloadRequest reload;
    SelectWeaponRequest select;
    WorldSnapshot snapshot;

    welcome.tick_rate = 128;
    shot.weapon_id = 0;

    Case cases[] = {
        {serialize_input_command(input),
         [](std::span<const uint8_t> bytes) {
             InputCommand out;
             return deserialize_input_command(bytes, out);
         }},
        {serialize_input_batch(batch),
         [](std::span<const uint8_t> bytes) {
             std::vector<InputCommand> out;
             return deserialize_input_batch(bytes, out);
         }},
        {serialize_time_ping(ping),
         [](std::span<const uint8_t> bytes) {
             TimePing out;
             return deserialize_time_ping(bytes, out);
         }},
        {serialize_time_pong(pong),
         [](std::span<const uint8_t> bytes) {
             TimePong out;
             return deserialize_time_pong(bytes, out);
         }},
        {serialize_snapshot(snapshot),
         [](std::span<const uint8_t> bytes) {
             WorldSnapshot out;
             return deserialize_snapshot(bytes, out);
         }},
        {serialize_client_hello(hello),
         [](std::span<const uint8_t> bytes) {
             ClientHello out;
             return deserialize_client_hello(bytes, out);
         }},
        {serialize_server_challenge(challenge),
         [](std::span<const uint8_t> bytes) {
             ServerChallenge out;
             return deserialize_server_challenge(bytes, out);
         }},
        {serialize_server_welcome(welcome),
         [](std::span<const uint8_t> bytes) {
             ServerWelcome out;
             return deserialize_server_welcome(bytes, out);
         }},
        {serialize_shot_request(shot),
         [](std::span<const uint8_t> bytes) {
             ShotRequest out;
             return deserialize_shot_request(bytes, out);
         }},
        {serialize_throw_request(thrown),
         [](std::span<const uint8_t> bytes) {
             ThrowRequest out;
             return deserialize_throw_request(bytes, out);
         }},
        {serialize_buy_request(buy),
         [](std::span<const uint8_t> bytes) {
             BuyRequest out;
             return deserialize_buy_request(bytes, out);
         }},
        {serialize_plant_request(plant),
         [](std::span<const uint8_t> bytes) {
             PlantRequest out;
             return deserialize_plant_request(bytes, out);
         }},
        {serialize_defuse_request(defuse),
         [](std::span<const uint8_t> bytes) {
             DefuseRequest out;
             return deserialize_defuse_request(bytes, out);
         }},
        {serialize_team_request(team),
         [](std::span<const uint8_t> bytes) {
             TeamRequest out;
             return deserialize_team_request(bytes, out);
         }},
        {serialize_disconnect(disconnect),
         [](std::span<const uint8_t> bytes) {
             DisconnectRequest out;
             return deserialize_disconnect(bytes, out);
         }},
        {serialize_drop_request(drop),
         [](std::span<const uint8_t> bytes) {
             DropRequest out;
             return deserialize_drop_request(bytes, out);
         }},
        {serialize_reload_request(reload),
         [](std::span<const uint8_t> bytes) {
             ReloadRequest out;
             return deserialize_reload_request(bytes, out);
         }},
        {serialize_select_weapon(select),
         [](std::span<const uint8_t> bytes) {
             SelectWeaponRequest out;
             return deserialize_select_weapon(bytes, out);
         }},
    };

    for (std::size_t i = 0; i < std::size(cases); ++i) {
        SCOPED_TRACE(i);
        EXPECT_TRUE(cases[i].deserialize(cases[i].valid));
        std::vector<uint8_t> trailing = cases[i].valid;
        trailing.push_back(0);
        EXPECT_FALSE(cases[i].deserialize(trailing));
        trailing.push_back(0);
        EXPECT_FALSE(cases[i].deserialize(trailing));
        if (!cases[i].valid.empty()) {
            std::vector<uint8_t> truncated = cases[i].valid;
            truncated.pop_back();
            EXPECT_FALSE(cases[i].deserialize(truncated));
        }
    }
}

TEST(Protocol, RejectsNonFiniteMovementAndPingValues) {
    const float bad_values[] = {
        std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::infinity(),
        -std::numeric_limits<float>::infinity(),
    };
    for (float bad : bad_values) {
        InputCommand input;
        input.movement.wish_dir = {bad, 0.0f, 0.0f};
        InputCommand decoded_input;
        EXPECT_FALSE(deserialize_input_command(serialize_input_command(input), decoded_input));

        input.movement.wish_dir = {1.0f, 0.0f, 0.0f};
        input.yaw_degrees = bad;
        EXPECT_FALSE(deserialize_input_command(serialize_input_command(input), decoded_input));

        TimePing ping{1, static_cast<double>(bad)};
        TimePing decoded_ping;
        EXPECT_FALSE(deserialize_time_ping(serialize_time_ping(ping), decoded_ping));

        TimePong pong{1, 0.0, static_cast<double>(bad), 1};
        TimePong decoded_pong;
        EXPECT_FALSE(deserialize_time_pong(serialize_time_pong(pong), decoded_pong));
    }

    InputCommand input;
    input.movement.wish_dir = {1.0e30f, 0.0f, 0.0f};
    InputCommand decoded_input;
    EXPECT_FALSE(deserialize_input_command(serialize_input_command(input), decoded_input));
}

TEST(Protocol, RejectsInvalidSnapshotValues) {
    const float bad_values[] = {
        std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::infinity(),
        -std::numeric_limits<float>::infinity(),
    };
    for (float bad : bad_values) {
        WorldSnapshot snapshot;
        snapshot.phase_time_left = bad;
        WorldSnapshot decoded;
        EXPECT_FALSE(deserialize_snapshot(serialize_snapshot(snapshot), decoded));

        snapshot.phase_time_left = 1.0f;
        snapshot.server_time = static_cast<double>(bad);
        EXPECT_FALSE(deserialize_snapshot(serialize_snapshot(snapshot), decoded));

        snapshot.server_time = 0.0;
        snapshot.bomb.position = {bad, 0.0f, 0.0f};
        EXPECT_FALSE(deserialize_snapshot(serialize_snapshot(snapshot), decoded));

        PlayerSnapshot player;
        player.position = {bad, 0.0f, 0.0f};
        snapshot.bomb.position = {};
        snapshot.players = {player};
        EXPECT_FALSE(deserialize_snapshot(serialize_snapshot(snapshot), decoded));
    }

    PlayerSnapshot player;
    player.team = 3;
    WorldSnapshot snapshot;
    snapshot.players = {player};
    WorldSnapshot decoded;
    EXPECT_FALSE(deserialize_snapshot(serialize_snapshot(snapshot), decoded));

    player.team = 1;
    player.health = 101.0f;
    snapshot.players = {player};
    EXPECT_FALSE(deserialize_snapshot(serialize_snapshot(snapshot), decoded));

    player.health = 100.0f;
    player.armor = -1.0f;
    snapshot.players = {player};
    EXPECT_FALSE(deserialize_snapshot(serialize_snapshot(snapshot), decoded));

    player.armor = 100.0f;
    player.ducking = 1.5f;
    snapshot.players = {player};
    EXPECT_FALSE(deserialize_snapshot(serialize_snapshot(snapshot), decoded));

    player.ducking = 1.0f;
    player.pitch_degrees = 90;
    snapshot.players = {player};
    EXPECT_FALSE(deserialize_snapshot(serialize_snapshot(snapshot), decoded));

    snapshot.phase_time_left = -1.0f;
    snapshot.players = {};
    EXPECT_FALSE(deserialize_snapshot(serialize_snapshot(snapshot), decoded));

    snapshot.phase_time_left = 1.0f;
    snapshot.bomb.timer = -1.0f;
    EXPECT_FALSE(deserialize_snapshot(serialize_snapshot(snapshot), decoded));

    snapshot.bomb.timer = 40.0f;
    snapshot.bomb.plant_progress = 1.5f;
    EXPECT_FALSE(deserialize_snapshot(serialize_snapshot(snapshot), decoded));

    snapshot.bomb.plant_progress = 0.5f;
    snapshot.round_phase = 99;
    EXPECT_FALSE(deserialize_snapshot(serialize_snapshot(snapshot), decoded));
}

TEST(Protocol, RejectsInvalidSemanticRequests) {
    TeamRequest team{1, 3};
    TeamRequest decoded_team;
    EXPECT_FALSE(deserialize_team_request(serialize_team_request(team), decoded_team));
    team.team = kTeamSpectateNext;
    EXPECT_TRUE(deserialize_team_request(serialize_team_request(team), decoded_team));

    SelectWeaponRequest select{1, static_cast<uint8_t>(WeaponSlot::count)};
    SelectWeaponRequest decoded_select;
    EXPECT_FALSE(deserialize_select_weapon(serialize_select_weapon(select), decoded_select));

    BuyRequest buy{1, 0xFF};
    BuyRequest decoded_buy;
    EXPECT_FALSE(deserialize_buy_request(serialize_buy_request(buy), decoded_buy));

    ThrowRequest thrown;
    thrown.grenade = kGrenadeTypes;
    ThrowRequest decoded_thrown;
    EXPECT_FALSE(deserialize_throw_request(serialize_throw_request(thrown), decoded_thrown));

    thrown.grenade = 0;
    thrown.direction = {0.0f, 0.0f, 1.0f};
    EXPECT_FALSE(deserialize_throw_request(serialize_throw_request(thrown), decoded_thrown));

    ShotRequest shot;
    shot.weapon_id = 0xFF;
    ShotRequest decoded_shot;
    EXPECT_FALSE(deserialize_shot_request(serialize_shot_request(shot), decoded_shot));

    shot.weapon_id = 0;
    shot.direction = {1.0e30f, 0.0f, 0.0f};
    EXPECT_FALSE(deserialize_shot_request(serialize_shot_request(shot), decoded_shot));

    PlantRequest plant{1, {1.0e30f, 0.0f, 0.0f}};
    PlantRequest decoded_plant;
    EXPECT_FALSE(deserialize_plant_request(serialize_plant_request(plant), decoded_plant));
}

TEST(Protocol, PlayerNameValidationPolicy) {
    EXPECT_TRUE(valid_player_name("Player"));
    EXPECT_TRUE(valid_player_name("Ninja"));
    EXPECT_TRUE(valid_player_name("Müller"));
    EXPECT_TRUE(valid_player_name("東京"));
    EXPECT_TRUE(valid_player_name("🎯"));

    EXPECT_FALSE(valid_player_name(""));
    EXPECT_FALSE(valid_player_name("   "));
    EXPECT_FALSE(valid_player_name(std::string("bad\0hidden", 10)));
    EXPECT_FALSE(valid_player_name("line\nbreak"));
    EXPECT_FALSE(valid_player_name("line\rbreak"));
    EXPECT_FALSE(valid_player_name("\x1B[31mRed"));
    EXPECT_FALSE(valid_player_name("\tTabbed"));
    EXPECT_FALSE(valid_player_name(std::string("\xC0\xAF")));
    EXPECT_FALSE(valid_player_name(std::string("\xE2\x82")));
    EXPECT_FALSE(valid_player_name(std::string("\xF4\x90\x80\x80")));
    EXPECT_FALSE(valid_player_name(std::string("\xC2\x80")));
    EXPECT_FALSE(valid_player_name(std::string("\xE2\x80\xAE")));
    EXPECT_TRUE(valid_player_name("1234567890"));
    EXPECT_FALSE(valid_player_name("12345678901"));
}

TEST(Protocol, ClientHelloNameValidation) {
    ClientHello hello;
    hello.name = "";
    ClientHello decoded;
    EXPECT_TRUE(deserialize_client_hello(serialize_client_hello(hello), decoded));
    EXPECT_TRUE(decoded.name.empty());

    hello.name = "1234567890";
    EXPECT_TRUE(deserialize_client_hello(serialize_client_hello(hello), decoded));

    hello.name = "12345678901";
    EXPECT_FALSE(deserialize_client_hello(serialize_client_hello(hello), decoded));

    hello.name = "bad\nname";
    EXPECT_FALSE(deserialize_client_hello(serialize_client_hello(hello), decoded));

    hello.name = "\x1B[31m";
    EXPECT_FALSE(deserialize_client_hello(serialize_client_hello(hello), decoded));

    hello.name = std::string("\xE2\x82");
    EXPECT_FALSE(deserialize_client_hello(serialize_client_hello(hello), decoded));
}

TEST(Protocol, SnapshotRejectsUnsafePlayerNames) {
    WorldSnapshot snapshot;
    snapshot.players.resize(1);
    snapshot.players[0].name = "Safe";
    WorldSnapshot decoded;
    EXPECT_TRUE(deserialize_snapshot(serialize_snapshot(snapshot), decoded));

    snapshot.players[0].name = "unsafe\nname";
    auto bytes = serialize_snapshot(snapshot);
    EXPECT_EQ(deserialize_snapshot(bytes, decoded), true);
    EXPECT_EQ(decoded.players[0].name, "Player");

    snapshot.players[0].name = "Safe";
    bytes = serialize_snapshot(snapshot);
    const std::array<uint8_t, 4> safe_bytes{'S', 'a', 'f', 'e'};
    const auto safe = std::search(bytes.begin(), bytes.end(), safe_bytes.begin(), safe_bytes.end());
    ASSERT_NE(safe, bytes.end());
    *(safe - 1) = 1;
    *safe = '\n';
    EXPECT_FALSE(deserialize_snapshot(bytes, decoded));
}

TEST(Protocol, SerialArithmeticHandlesUint32Wrap) {
    EXPECT_TRUE(serial_before(1, 2));
    EXPECT_FALSE(serial_before(2, 1));
    EXPECT_TRUE(serial_after(2, 1));
    EXPECT_FALSE(serial_after(1, 2));

    EXPECT_TRUE(serial_before(std::numeric_limits<uint32_t>::max() - 1,
                              std::numeric_limits<uint32_t>::max()));
    EXPECT_TRUE(serial_before(std::numeric_limits<uint32_t>::max(), 0));
    EXPECT_TRUE(serial_after(0, std::numeric_limits<uint32_t>::max()));
    EXPECT_EQ(serial_delta(std::numeric_limits<uint32_t>::max(), 0), 1u);
    EXPECT_EQ(serial_delta(0, std::numeric_limits<uint32_t>::max()),
              std::numeric_limits<uint32_t>::max());

    EXPECT_TRUE(serial_within(100, 104, 4));
    EXPECT_FALSE(serial_within(100, 105, 4));
    EXPECT_TRUE(serial_within(std::numeric_limits<uint32_t>::max(), 3, 4));
    EXPECT_FALSE(serial_within(std::numeric_limits<uint32_t>::max(), 5, 4));

    EXPECT_FALSE(serial_before(0, kSerialHalfRange));
    EXPECT_EQ(serial_delta(kSerialHalfRange, 0), kSerialHalfRange);
}

TEST(Protocol, ReplayWindowAcceptsOutOfOrderWithin64) {
    SerialReplayWindow replay;
    EXPECT_TRUE(replay.accept(100));
    EXPECT_TRUE(replay.accept(102));
    EXPECT_TRUE(replay.accept(101));
    EXPECT_FALSE(replay.accept(101));
    EXPECT_FALSE(replay.accept(100));
    EXPECT_TRUE(replay.accept(164));
    EXPECT_TRUE(replay.accept(103));
}

TEST(Protocol, ReplayWindowBoundaryAndUint32Wrap) {
    SerialReplayWindow replay;
    EXPECT_TRUE(replay.accept(std::numeric_limits<uint32_t>::max() - 1));
    EXPECT_TRUE(replay.accept(std::numeric_limits<uint32_t>::max()));
    EXPECT_TRUE(replay.accept(0));
    EXPECT_TRUE(replay.accept(1));
    EXPECT_FALSE(replay.accept(0));
    EXPECT_FALSE(replay.accept(std::numeric_limits<uint32_t>::max()));

    SerialReplayWindow bounded;
    EXPECT_TRUE(bounded.accept(100));
    EXPECT_FALSE(bounded.accept(164));
    EXPECT_TRUE(bounded.accept(163));
}

namespace {
TEST(Protocol, SmokeHolesRoundTripAndRejectBadRadius) {
    WorldSnapshot snapshot;
    snapshot.smoke_holes = {{{10.0f, 20.0f, 30.0f}, 14.0f}, {{-5.0f, 0.0f, 8.0f}, 110.0f}};
    const std::vector<uint8_t> bytes = serialize_snapshot(snapshot);
    WorldSnapshot decoded;
    ASSERT_TRUE(deserialize_snapshot(bytes, decoded));
    ASSERT_EQ(decoded.smoke_holes.size(), 2u);
    EXPECT_EQ(decoded.smoke_holes[1].radius, 110.0f);
    EXPECT_EQ(decoded.smoke_holes[0].position.z, 30.0f);

    snapshot.smoke_holes[0].radius = 5000.0f; // larger than any real gap
    WorldSnapshot rejected;
    EXPECT_FALSE(deserialize_snapshot(serialize_snapshot(snapshot), rejected));
}
} // namespace

namespace {
TEST(Protocol, ChatRoundTripsAndRejectsBadText) {
    ChatRequest request;
    request.sequence = 5;
    request.session_generation = 9;
    request.team_only = true;
    request.text = "rush B, smoke long";
    ChatRequest decoded;
    ASSERT_TRUE(deserialize_chat_request(serialize_chat_request(request), decoded));
    EXPECT_EQ(decoded.text, request.text);
    EXPECT_TRUE(decoded.team_only);

    request.text = std::string(kMaxChatLength + 1, 'a');
    EXPECT_FALSE(deserialize_chat_request(serialize_chat_request(request), decoded));
    request.text = "bad\x01text";
    EXPECT_FALSE(deserialize_chat_request(serialize_chat_request(request), decoded));
    EXPECT_FALSE(valid_chat_text(""));

    WorldSnapshot snapshot;
    snapshot.chat = {{1, 7, false, "gg"}, {2, 8, true, "eco round"}};
    WorldSnapshot parsed;
    ASSERT_TRUE(deserialize_snapshot(serialize_snapshot(snapshot), parsed));
    ASSERT_EQ(parsed.chat.size(), 2u);
    EXPECT_EQ(parsed.chat[1].text, "eco round");
    EXPECT_TRUE(parsed.chat[1].team_only);
}
} // namespace
