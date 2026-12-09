#include "engine/networking/authoritative_server.h"
#include "engine/networking/predicting_client.h"
#include "engine/networking/simulated_network.h"

#include <gtest/gtest.h>

#include <cmath>
#include <vector>

namespace {

using namespace ose;
using namespace ose::net;

constexpr double kDt = 1.0 / 128.0;

[[nodiscard]] MovementRules test_rules() {
    MovementRules rules;
    rules.fixed_dt = static_cast<float>(kDt);
    return rules;
}

[[nodiscard]] MovementInput forward_input() {
    MovementInput input;
    input.wish_dir = {1.0f, 0.0f, 0.0f};
    return input;
}

TEST(SimulatedNetwork, ZeroLatencyDeliversImmediately) {
    SimulatedNetwork network{{0.0, 0.0, 0.0}, 1};
    network.send({1, 2, 3}, 0.0);
    const auto received = network.receive(0.0);
    ASSERT_EQ(received.size(), 1u);
    EXPECT_EQ(received[0], std::vector<uint8_t>({1, 2, 3}));
}

TEST(SimulatedNetwork, LatencyDelaysDelivery) {
    SimulatedNetwork network{{50.0, 0.0, 0.0}, 1};
    network.send({9}, 0.0);
    EXPECT_TRUE(network.receive(0.049).empty());
    const auto received = network.receive(0.05);
    ASSERT_EQ(received.size(), 1u);
    EXPECT_EQ(received[0], std::vector<uint8_t>({9}));
}

TEST(SimulatedNetwork, DeterministicLoss) {
    SimulatedNetwork network{{0.0, 0.0, 1.0}, 1};
    for (int i = 0; i < 10; ++i) {
        network.send({static_cast<uint8_t>(i)}, 0.0);
    }
    EXPECT_TRUE(network.receive(1.0).empty());
    EXPECT_EQ(network.stats().sent, 10u);
    EXPECT_EQ(network.stats().dropped, 10u);
    EXPECT_EQ(network.stats().delivered, 0u);
}

TEST(SimulatedNetwork, JitterDeliversWithinWindow) {
    SimulatedNetwork network{{20.0, 10.0, 0.0}, 7};
    network.send({1}, 0.0);
    network.send({2}, 0.0);
    // 20 ms +/- 10 ms, so both are delivered by 35 ms.
    const auto received = network.receive(0.035);
    ASSERT_EQ(received.size(), 2u);
}

TEST(Networking, PredictionMatchesAuthoritativeServerAtZeroLatency) {
    const MovementRules rules = test_rules();
    const CollisionWorld world;

    AuthoritativeServer server{1, rules, world, kDt};
    PredictingClient client{1, rules, world, kDt};

    const MovementInput input = forward_input();
    for (int tick = 0; tick < 200; ++tick) {
        const InputCommand command = client.make_command(input);
        client.predict(command);
        server.receive_command(command);
        server.tick();

        const WorldSnapshot snapshot = server.snapshot();
        client.apply_snapshot(snapshot);

        EXPECT_NEAR(client.predicted_state().position.x, server.player_state().position.x, 1.0e-4f)
            << "tick " << tick;
        EXPECT_NEAR(client.predicted_state().position.y, server.player_state().position.y, 1.0e-4f);
        EXPECT_NEAR(client.predicted_state().position.z, server.player_state().position.z, 1.0e-4f);
    }
}

TEST(Networking, PredictionIgnoresRedactedEnemyPosition) {
    const MovementRules rules = test_rules();
    PredictingClient client{1, rules, CollisionWorld{}, kDt};
    WorldSnapshot snapshot;
    PlayerSnapshot local;
    local.player_id = 1;
    local.position = {};
    snapshot.players.push_back(local);
    PlayerSnapshot hidden_enemy;
    hidden_enemy.player_id = 2;
    hidden_enemy.alive = true;
    hidden_enemy.position_known = false;
    hidden_enemy.audible = true;
    hidden_enemy.position = {};
    snapshot.players.push_back(hidden_enemy);
    client.apply_snapshot(snapshot);

    client.predict(client.make_command(forward_input()));
    EXPECT_GT(client.predicted_state().position.x, 0.0f);
}

TEST(Networking, ReconciliationReplaysUnacknowledgedCommands) {
    const MovementRules rules = test_rules();
    const CollisionWorld world;

    AuthoritativeServer server{1, rules, world, kDt};
    PredictingClient client{1, rules, world, kDt};

    std::vector<InputCommand> commands;
    const MovementInput input = forward_input();
    for (int i = 0; i < 10; ++i) {
        commands.push_back(client.make_command(input));
        client.predict(commands.back());
    }

    for (int i = 0; i < 5; ++i) {
        server.receive_command(commands[static_cast<std::size_t>(i)]);
        server.tick();
    }

    const WorldSnapshot snapshot = server.snapshot();
    ASSERT_EQ(snapshot.players.size(), 1u);
    EXPECT_EQ(snapshot.players[0].last_processed_command, 5u);

    // Simulate a bad prediction, then reconcile against the server.
    client.debug_nudge_position({10.0f, 0.0f, 0.0f});
    client.apply_snapshot(snapshot);

    EXPECT_EQ(client.last_acknowledged(), 5u);
    EXPECT_EQ(client.unacked_commands(), 5u);

    for (int i = 5; i < 10; ++i) {
        server.receive_command(commands[static_cast<std::size_t>(i)]);
        server.tick();
    }

    EXPECT_NEAR(client.predicted_state().position.x, server.player_state().position.x, 1.0e-4f);
    EXPECT_NEAR(client.predicted_state().position.y, server.player_state().position.y, 1.0e-4f);
    EXPECT_NEAR(client.predicted_state().position.z, server.player_state().position.z, 1.0e-4f);
}

TEST(Networking, DroppedSnapshotsDoNotBreakCorrectPrediction) {
    const MovementRules rules = test_rules();
    const CollisionWorld world;

    AuthoritativeServer server{1, rules, world, kDt};
    PredictingClient client{1, rules, world, kDt};

    SimulatedNetwork upstream{{0.0, 0.0, 0.0}, 11};
    SimulatedNetwork downstream{{0.0, 0.0, 1.0}, 12}; // drop every snapshot

    const MovementInput input = forward_input();
    for (int tick = 0; tick < 128; ++tick) {
        const InputCommand command = client.make_command(input);
        client.predict(command);
        upstream.send(serialize_input_command(command), 0.0);

        for (const auto& packet : upstream.receive(0.0)) {
            InputCommand decoded;
            ASSERT_TRUE(deserialize_input_command(packet, decoded));
            server.receive_command(decoded);
        }
        server.tick();
        downstream.send(serialize_snapshot(server.snapshot()), 0.0);

        for (const auto& packet : downstream.receive(0.0)) {
            WorldSnapshot snapshot;
            ASSERT_TRUE(deserialize_snapshot(packet, snapshot));
            client.apply_snapshot(snapshot);
        }
    }

    EXPECT_EQ(downstream.stats().delivered, 0u);
    EXPECT_EQ(downstream.stats().dropped, 128u);
    EXPECT_NEAR(client.predicted_state().position.x, server.player_state().position.x, 1.0e-4f);
}

TEST(Networking, UnackedCommandBufferIsBoundedAndDeadPlayerStopsReplaying) {
    const MovementRules rules = test_rules();
    PredictingClient client{1, rules, CollisionWorld{}, kDt};

    const MovementInput input = forward_input();
    for (int i = 0; i < 400; ++i) {
        client.predict(client.make_command(input));
    }
    EXPECT_LE(client.unacked_commands(), 256u);

    WorldSnapshot dead_snapshot;
    PlayerSnapshot local;
    local.player_id = 1;
    local.alive = false;
    local.position = {42.0f, 0.0f, 0.0f};
    local.last_processed_command = 100;
    dead_snapshot.players.push_back(local);
    client.apply_snapshot(dead_snapshot);

    EXPECT_EQ(client.unacked_commands(), 0u);
    EXPECT_FLOAT_EQ(client.predicted_state().position.x, 42.0f);
}

} // namespace
