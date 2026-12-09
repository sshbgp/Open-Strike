// Headless UDP client for exercising the dedicated server (M4b).

#include "engine/core/clock.h"
#include "engine/core/log.h"
#include "engine/networking/network_client.h"
#include "engine/networking/udp_socket.h"

#include <chrono>
#include <cstdlib>
#include <string>
#include <string_view>
#include <thread>

namespace {

[[nodiscard]] ose::net::Endpoint parse_endpoint(std::string_view value) {
    ose::net::Endpoint endpoint;
    const auto colon = value.find(':');
    if (colon == std::string_view::npos) {
        endpoint.address = std::string{value};
        return endpoint;
    }
    endpoint.address = std::string{value.substr(0, colon)};
    endpoint.port = static_cast<uint16_t>(std::atoi(std::string{value.substr(colon + 1)}.c_str()));
    return endpoint;
}

} // namespace

int main(int argc, char** argv) {
    using namespace ose;

    net::Endpoint server{"127.0.0.1", 27015};
    int ticks = 512;
    int rate = 128;
    int fire_tick = -1;
    int throw_tick = -1; // buys an HE 64 ticks earlier, then throws it ahead and down
    int buy_tick = -1;
    int plant_tick = -1;
    int defuse_tick = -1;
    bool simple_scenario = false;
    bool objective = false;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--server" && i + 1 < argc) {
            server = parse_endpoint(argv[++i]);
        } else if (arg == "--ticks" && i + 1 < argc) {
            ticks = std::atoi(argv[++i]);
        } else if (arg == "--rate" && i + 1 < argc) {
            rate = std::atoi(argv[++i]);
        } else if (arg == "--simple") {
            simple_scenario = true;
        } else if (arg == "--objective") {
            objective = true;
        } else if (arg == "--fire-tick" && i + 1 < argc) {
            fire_tick = std::atoi(argv[++i]);
        } else if (arg == "--throw-tick" && i + 1 < argc) {
            throw_tick = std::atoi(argv[++i]);
        } else if (arg == "--buy-tick" && i + 1 < argc) {
            buy_tick = std::atoi(argv[++i]);
        } else if (arg == "--plant-tick" && i + 1 < argc) {
            plant_tick = std::atoi(argv[++i]);
        } else if (arg == "--defuse-tick" && i + 1 < argc) {
            defuse_tick = std::atoi(argv[++i]);
        } else if (arg == "--help") {
            log::info("usage: net_client [--server IP:PORT] [--ticks N] [--rate N] "
                      "[--simple] [--objective] [--fire-tick N] [--buy-tick N] "
                      "[--plant-tick N] [--defuse-tick N] [--throw-tick N]");
            return 0;
        }
    }

    MovementRules rules;
    rules.fixed_dt = 1.0f / static_cast<float>(rate);
    CollisionWorld world;
    world.add_box({{400.0f, -200.0f, 0.0f}, {432.0f, 200.0f, 72.0f}});

    net::NetworkClient client{rules, world, server, 1.0 / static_cast<double>(rate)};
    std::string error;
    if (!client.open(error)) {
        log::error("Client socket failed: {}", error);
        return 1;
    }

    log::info("Connecting to {} from local port {}", server.to_string(), client.local_port());

    const double tick_dt = 1.0 / static_cast<double>(rate);
    double last = now_seconds();
    double accumulator = 0.0;
    double log_timer = 0.0;
    int tick = 0;

    while (tick < ticks) {
        const double now = now_seconds();
        double frame_time = now - last;
        last = now;
        if (frame_time > 0.25) {
            frame_time = 0.25;
        }
        accumulator += frame_time;

        while (accumulator >= tick_dt && tick < ticks) {
            MovementInput input;
            input.wish_dir = {1.0f, 0.0f, 0.0f};
            if (objective) {
                Vec3 to_origin = -client.predicted_state().position;
                to_origin.z = 0.0f;
                const Vec3 direction = normalized_2d(to_origin);
                if (length_squared_2d(direction) > kEpsilon) {
                    input.wish_dir = direction;
                }
            }
            if (!simple_scenario) {
                input.jump = (tick % 96 == 0);
                input.crouch = (tick % 160 > 120);
            }
            // Plant is 3.125 s (400 ticks) and a bare defuse is 10 s (1280 ticks). Hold use still.
            const bool planting = plant_tick >= 0 && client.team() == 1 && tick >= plant_tick &&
                                  tick < plant_tick + 410;
            const bool defusing = defuse_tick >= 0 && client.team() == 2 && tick >= defuse_tick &&
                                  tick < defuse_tick + 1290;
            if (planting || defusing) {
                input = {};
            }
            const net::InputCommand command =
                client.send_input(input, 0.0f, 0.0f, now, false, planting || defusing);
            if (fire_tick >= 0 && tick == fire_tick) {
                const Vec3 origin = client.predicted_state().position + Vec3{0.0f, 0.0f, 64.0f};
                client.send_shot(origin, {1.0f, 0.0f, 0.0f}, command.client_tick,
                                 client.active_weapon());
            }
            if (throw_tick >= 0 && tick == throw_tick - 64) {
                client.send_buy(net::kBuyGrenadeFirst); // HE
            }
            if (throw_tick >= 0 && tick == throw_tick) {
                client.send_throw(0, normalized(Vec3{1.0f, 0.0f, -0.3f}), command.client_tick,
                                  false);
            }
            if (buy_tick >= 0 && tick == buy_tick) {
                client.send_buy(1); // armor
            }
            if (defuse_tick >= 128 && tick == defuse_tick - 128 && client.team() == 2) {
                client.send_buy(net::kBuyDefuseKit);
            }
            accumulator -= tick_dt;
            ++tick;
        }

        client.receive(now);

        log_timer += frame_time;
        if (log_timer >= 1.0) {
            const MovementState& state = client.predicted_state();
            log::info("tick {} | player {} {} ${} r{} phase {} score {}:{} "
                      "| hp {:.0f} | pos ({:.1f}, {:.1f}, {:.1f}) | ack {} | "
                      "snapshots {} | err {:.3f} | rtt {:.2f}ms | {}",
                      tick, client.player_id(), client.team() == 1 ? "T" : "CT", client.money(),
                      client.round_number(), static_cast<int>(client.round_phase()),
                      client.score_terrorists(), client.score_counter_terrorists(), client.health(),
                      state.position.x, state.position.y, state.position.z,
                      client.last_acknowledged(), client.snapshots_received(),
                      client.last_prediction_error(),
                      client.clock_synced() ? client.rtt_seconds() * 1000.0 : -1.0,
                      client.last_error().empty() ? "ok" : client.last_error());
            log_timer = 0.0;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // Drain late snapshots briefly.
    const double drain_end = now_seconds() + 0.5;
    while (now_seconds() < drain_end) {
        client.receive(now_seconds());
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

    const MovementState& state = client.predicted_state();
    log::info("Final: player {} {} ${} | hp {:.0f} | phase {} | score {}:{} | "
              "pos ({:.3f}, {:.3f}, {:.3f}) | ack {} | snapshots {} | "
              "avg correction {:.3f} | rtt {:.2f}ms",
              client.player_id(), client.team() == 1 ? "T" : "CT", client.money(), client.health(),
              static_cast<int>(client.round_phase()), client.score_terrorists(),
              client.score_counter_terrorists(), state.position.x, state.position.y,
              state.position.z, client.last_acknowledged(), client.snapshots_received(),
              client.average_prediction_error(),
              client.clock_synced() ? client.rtt_seconds() * 1000.0 : -1.0);
    client.close();
    return 0;
}
