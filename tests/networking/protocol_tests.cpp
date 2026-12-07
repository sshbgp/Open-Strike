#include "engine/networking/protocol.h"

#include <gtest/gtest.h>

#include <limits>

#include <cmath>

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
