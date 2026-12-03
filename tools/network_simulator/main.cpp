// Open-Strike network simulator.
//
// Runs an authoritative server and a predicting client over a deterministic
// simulated UDP link. Reports packet statistics, reconciliation corrections and
// final convergence. This is the M4 headless lab; real sockets/dedicated server
// arrive in the next networking step.

#include "engine/networking/authoritative_server.h"
#include "engine/networking/predicting_client.h"
#include "engine/networking/simulated_network.h"
#include "engine/networking/snapshot_interpolation.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace {

using namespace ose;
using namespace ose::net;

constexpr double kDt = 1.0 / 128.0;

[[nodiscard]] MovementInput input_for_tick(int tick) {
    MovementInput input;
    input.wish_dir = {1.0f, 0.0f, 0.0f};
    input.jump = (tick % 96 == 0);
    input.crouch = (tick % 160 > 120);
    return input;
}

void print_header() {
    std::printf("latency_ms,jitter_ms,loss,ticks,"
                "up_sent,up_dropped,up_delivered,"
                "down_sent,down_dropped,down_delivered,"
                "server_x,client_x,final_error,avg_correction,interp_x\n");
}

} // namespace

int main(int argc, char** argv) {
    double latency_ms = 30.0;
    double jitter_ms = 0.0;
    double loss = 0.0;
    int ticks = 512;
    uint64_t seed = 1;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        auto next = [&](double& value) {
            if (i + 1 < argc) {
                value = std::atof(argv[++i]);
            }
        };
        if (arg == "--latency-ms") {
            next(latency_ms);
        } else if (arg == "--jitter-ms") {
            next(jitter_ms);
        } else if (arg == "--loss") {
            next(loss);
        } else if (arg == "--ticks") {
            double value = static_cast<double>(ticks);
            next(value);
            ticks = static_cast<int>(value);
        } else if (arg == "--seed") {
            double value = static_cast<double>(seed);
            next(value);
            seed = static_cast<uint64_t>(value);
        } else if (arg == "--help") {
            std::printf("usage: network_simulator [--latency-ms N] [--jitter-ms N] "
                        "[--loss 0..1] [--ticks N] [--seed N]\n");
            return 0;
        }
    }

    MovementRules rules;
    rules.fixed_dt = static_cast<float>(kDt);
    CollisionWorld world;
    world.add_box({{400.0f, -200.0f, 0.0f}, {432.0f, 200.0f, 72.0f}});

    AuthoritativeServer server{1, rules, world, kDt};
    PredictingClient client{1, rules, world, kDt};
    SnapshotInterpolator interpolator{0.05};

    SimulatedNetwork upstream{{latency_ms, jitter_ms, loss}, seed};
    SimulatedNetwork downstream{{latency_ms, jitter_ms, loss}, seed + 1};

    double now = 0.0;
    double correction_sum = 0.0;
    int correction_count = 0;

    // Active phase: client produces and predicts input every tick.
    for (int tick = 0; tick < ticks; ++tick) {
        const MovementInput input = input_for_tick(tick);
        const InputCommand command = client.make_command(input);
        client.predict(command);
        upstream.send(serialize_input_command(command), now);

        for (const auto& packet : upstream.receive(now)) {
            InputCommand decoded;
            if (deserialize_input_command(packet, decoded)) {
                server.receive_command(decoded);
            }
        }

        server.tick();

        const WorldSnapshot snapshot = server.snapshot();
        downstream.send(serialize_snapshot(snapshot), now);

        for (const auto& packet : downstream.receive(now)) {
            WorldSnapshot decoded;
            if (deserialize_snapshot(packet, decoded)) {
                client.apply_snapshot(decoded);
                interpolator.add_snapshot(decoded);
                correction_sum += client.last_prediction_error();
                ++correction_count;
            }
        }

        now += kDt;
    }

    // Drain phase: stop producing commands and let all in-flight packets settle.
    const int drain_ticks = 512;
    for (int i = 0; i < drain_ticks; ++i) {
        for (const auto& packet : upstream.receive(now)) {
            InputCommand decoded;
            if (deserialize_input_command(packet, decoded)) {
                server.receive_command(decoded);
            }
        }

        server.tick();

        const WorldSnapshot snapshot = server.snapshot();
        downstream.send(serialize_snapshot(snapshot), now);
        for (const auto& packet : downstream.receive(now)) {
            WorldSnapshot decoded;
            if (deserialize_snapshot(packet, decoded)) {
                client.apply_snapshot(decoded);
                interpolator.add_snapshot(decoded);
            }
        }
        now += kDt;
    }

    const MovementState& server_state = server.player_state();
    const MovementState& client_state = client.predicted_state();
    const float final_error = length(server_state.position - client_state.position);
    const double average_correction =
        correction_count > 0 ? correction_sum / correction_count : 0.0;

    const InterpolatedPlayer interpolated =
        interpolator.interpolate_player(1, server.server_time());

    print_header();
    std::printf("%.1f,%.1f,%.3f,%d,"
                "%llu,%llu,%llu,"
                "%llu,%llu,%llu,"
                "%.3f,%.3f,%.4f,%.4f,%.3f\n",
                latency_ms, jitter_ms, loss, ticks,
                static_cast<unsigned long long>(upstream.stats().sent),
                static_cast<unsigned long long>(upstream.stats().dropped),
                static_cast<unsigned long long>(upstream.stats().delivered),
                static_cast<unsigned long long>(downstream.stats().sent),
                static_cast<unsigned long long>(downstream.stats().dropped),
                static_cast<unsigned long long>(downstream.stats().delivered),
                static_cast<double>(server_state.position.x),
                static_cast<double>(client_state.position.x), static_cast<double>(final_error),
                average_correction, static_cast<double>(interpolated.position.x));
    return 0;
}
