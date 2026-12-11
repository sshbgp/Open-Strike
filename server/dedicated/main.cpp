// Open-Strike dedicated server (M4b).
//
// Headless authoritative server: real UDP socket, fixed 128 Hz pacing, multi-client
// sessions, snapshots and lag-compensation history.

#include "engine/core/clock.h"
#include "engine/core/log.h"
#include "engine/core/tick_histogram.h"
#include "engine/networking/udp_socket.h"
#include "game/maps/map_geometry.h"
#include "game/maps/omap.h"
#include "game/maps/wmap_loader.h"
#include "server/simulation/game_server.h"
#include "server/simulation/server_cfg.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <format>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// clang-format off: windows.h must come before timeapi.h
#include <windows.h>
#include <timeapi.h>
// clang-format on
#endif

namespace {

std::atomic_bool g_running{true};

void handle_signal(int) {
    g_running = false;
}

// One loop pause of about 1 ms. Windows rounds Sleep() up to the system timer tick (15.6 ms) and
// can ignore timeBeginPeriod; a high-resolution waitable timer is not tied to either.
void pause_one_millisecond() {
#ifdef _WIN32
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x2
#endif
    static HANDLE timer = CreateWaitableTimerExW(
        nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (timer != nullptr) {
        LARGE_INTEGER due{};
        due.QuadPart = -10'000; // relative, in 100 ns units
        if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) != FALSE &&
            WaitForSingleObject(timer, 1000) == WAIT_OBJECT_0) {
            return;
        }
    }
#endif
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

[[nodiscard]] uint16_t parse_port(const char* value) {
    const int port = std::atoi(value);
    if (port <= 0 || port > 65535) {
        return 27015;
    }
    return static_cast<uint16_t>(port);
}

[[nodiscard]] int parse_int(const char* value, int fallback, int minimum, int maximum) {
    const int parsed = std::atoi(value);
    if (parsed < minimum || parsed > maximum) {
        return fallback;
    }
    return parsed;
}

} // namespace

int main(int argc, char** argv) {
    using namespace ose;

    uint16_t port = 27015;
    int tick_rate = 128;
    int snapshot_rate = 128;
    int max_clients = 16;
    std::string map_path;
    // Match rules come from cfg files; launch options and "+cvar value" pairs override them.
    std::string cfg_path = "cfg/server.cfg";
    std::vector<std::pair<std::string, std::string>> cvar_overrides;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--port" && i + 1 < argc) {
            port = parse_port(argv[++i]);
        } else if (arg == "--tick" && i + 1 < argc) {
            tick_rate = parse_int(argv[++i], 128, 16, 512);
        } else if (arg == "--snapshot-rate" && i + 1 < argc) {
            snapshot_rate = parse_int(argv[++i], 128, 1, 512);
        } else if (arg == "--max-clients" && i + 1 < argc) {
            max_clients = parse_int(argv[++i], 16, 1, 64);
        } else if (arg == "--freeze-time" && i + 1 < argc) {
            cvar_overrides.emplace_back("mp_freezetime", argv[++i]);
        } else if (arg == "--round-time" && i + 1 < argc) {
            cvar_overrides.emplace_back("mp_roundtime",
                                        std::format("{}", std::atof(argv[++i]) / 60.0));
        } else if (arg == "--bomb-timer" && i + 1 < argc) {
            cvar_overrides.emplace_back("mp_c4timer", argv[++i]);
        } else if (arg == "--round-end-delay" && i + 1 < argc) {
            cvar_overrides.emplace_back("mp_round_restart_delay", argv[++i]);
        } else if (arg == "--map" && i + 1 < argc) {
            map_path = argv[++i];
        } else if (arg == "--starting-money" && i + 1 < argc) {
            cvar_overrides.emplace_back("mp_startmoney", argv[++i]);
        } else if (arg == "--cfg" && i + 1 < argc) {
            cfg_path = argv[++i];
        } else if (arg.size() > 1 && arg.front() == '+' && i + 1 < argc) {
            cvar_overrides.emplace_back(std::string{arg.substr(1)}, argv[++i]);
        } else if (arg == "--profile") {
            if (i + 1 < argc) {
                ++i;
            }
            log::warn("Movement profiles are disabled; reference movement rules are always used");
        } else if (arg == "--help") {
            log::info("usage: openstrike_server [--port N] [--tick N] "
                      "[--snapshot-rate N] [--max-clients N] [--freeze-time S] "
                      "[--round-time S] [--bomb-timer S] [--round-end-delay S] "
                      "[--starting-money N] [--map PATH] "
                      "[--cfg PATH] [+cvar value ...]");
            return 0;
        }
    }

    std::signal(SIGINT, handle_signal);
#ifdef SIGTERM
    std::signal(SIGTERM, handle_signal);
#endif

    net::UdpSocket socket;
    std::string error;
    if (!socket.open(error) || !socket.bind_address("0.0.0.0", port, error) ||
        !socket.set_non_blocking(error)) {
        log::error("Server socket failed: {}", error);
        return 1;
    }

    MovementRules rules = make_movement_rules();
    rules.fixed_dt = 1.0f / static_cast<float>(tick_rate);

    CollisionWorld world;
    world.set_walkable_normal_z(rules.walkable_normal_z);
    maps::RuntimeMap runtime_map;
    bool has_map = false;
    if (!map_path.empty()) {
        std::string map_error;
        maps::CompiledMap compiled;
        has_map = maps::load_compiled_map(map_path, compiled, map_error);
        if (!has_map) {
            log::error("Map load failed: {}", map_error);
        } else if (!maps::build_compiled_collision(compiled, world, map_error)) {
            log::error("Map collision failed: {}", map_error);
            has_map = false;
        } else {
            runtime_map = std::move(compiled.map);
            log::info("Loaded map '{}' ({} brushes, {} T spawns, {} CT spawns, "
                      "{} bombsites, {} props, {} lights)",
                      runtime_map.name, runtime_map.brushes.size(),
                      runtime_map.terrorist_spawns.size(),
                      runtime_map.counter_terrorist_spawns.size(), runtime_map.bombsites.size(),
                      runtime_map.props.size(), runtime_map.lights.size());
            for (const std::string& issue : maps::validate_runtime_map(runtime_map)) {
                log::warn("Map validation: {}", issue);
            }
        }
    }

    if (!has_map) {
        world.add_box({{400.0f, -200.0f, 0.0f}, {432.0f, 200.0f, 72.0f}});
    }

    server::GameServerConfig config;
    config.max_clients = static_cast<uint32_t>(max_clients);
    config.tick_seconds = 1.0 / static_cast<double>(tick_rate);
    config.client_timeout_seconds = 10.0;
    config.history_ticks = static_cast<std::size_t>(tick_rate * 2);
    // Like Source: the game mode file sets the rules, server.cfg customises them, then the
    // command line wins. Missing files are fine (built-in defaults are reference competitive).
    Console cvars;
    server::register_match_cvars(cvars);
    cvars.register_command("exec", "Execute a cfg file: exec <path>",
                           [](Console& c, const std::vector<std::string>& args) {
                               std::string exec_error;
                               if (args.size() > 1 && !c.exec_file(args[1], exec_error)) {
                                   log::warn("exec {}: {}", args[1], exec_error);
                               }
                           });
    for (const std::string& path : {std::string{"cfg/gamemode_competitive.cfg"}, cfg_path}) {
        std::string cfg_error;
        if (!cvars.exec_file(path, cfg_error, true)) {
            log::warn("Config {}: {}", path, cfg_error);
        }
    }
    for (const auto& [name, value] : cvar_overrides) {
        if (!cvars.set_cvar(name, value)) {
            log::warn("Unknown or invalid setting: {} {}", name, value);
        }
    }
    config.match_config = server::match_config_from_cvars(cvars, config.match_config);
    log::info("Match rules ({}): freeze {}s, round {:.1f}s, buy {}s, c4 {}s, {} rounds, ${} start",
              cvars.get_cvar("hostname"), config.match_config.freeze_time,
              config.match_config.round_time, config.match_config.buy_time,
              config.match_config.bomb_timer, config.match_config.max_rounds,
              config.match_config.starting_money);

    if (has_map) {
        for (const maps::MapSpawn& spawn : runtime_map.terrorist_spawns) {
            config.terrorist_spawns.push_back({spawn.position, spawn.angle});
        }
        for (const maps::MapSpawn& spawn : runtime_map.counter_terrorist_spawns) {
            config.counter_terrorist_spawns.push_back({spawn.position, spawn.angle});
        }
        if (!config.terrorist_spawns.empty()) {
            config.terrorist_spawn = config.terrorist_spawns.front().position;
        }
        if (!config.counter_terrorist_spawns.empty()) {
            config.counter_terrorist_spawn = config.counter_terrorist_spawns.front().position;
        }
        for (const maps::MapZone& site : runtime_map.bombsites) {
            config.bombsites.push_back({site.box, site.name.empty() ? site.property : site.name});
        }
        if (!config.bombsites.empty()) {
            config.bombsite = config.bombsites.front().box;
        }
        const auto lower_copy = [](std::string value) {
            std::transform(value.begin(), value.end(), value.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return value;
        };
        for (const maps::MapZone& zone : runtime_map.buyzones) {
            const std::string team = lower_copy(zone.property);
            server::BuyZone buyzone;
            buyzone.box = zone.box;
            buyzone.team =
                team == "t" || team == "terrorist" || team == "terrorists" ? game::Team::terrorists
                : team == "ct" || team == "counter-terrorist" || team == "counter_terrorists"
                    ? game::Team::counter_terrorists
                    : game::Team::none;
            config.buyzones.push_back(std::move(buyzone));
        }
        for (const maps::MapBrush& brush : runtime_map.brushes) {
            config.combat_walls.push_back(maps::combat_wall(brush));
        }
    }

    server::GameServer game{config, rules, world};

#ifdef _WIN32
    // Default Windows timer resolution is ~15.6 ms, which bursts a 128 Hz loop. 1 ms lets the
    // sleep below wake in time for the tick. The histogram below is what shows whether it worked.
    struct HighResolutionSleep {
        HighResolutionSleep() {
            timeBeginPeriod(1);
            // Windows 11 can still ignore that request, and throttle execution, for a process with
            // no foreground window. A zero StateMask with the control bits set opts out of both.
#ifndef PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION
#define PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION 0x4
#endif
            PROCESS_POWER_THROTTLING_STATE throttling{};
            throttling.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
            throttling.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED |
                                     PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
            throttling.StateMask = 0;
            (void)SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &throttling,
                                        sizeof(throttling));
        }
        ~HighResolutionSleep() {
            timeEndPeriod(1);
        }
    } high_resolution_sleep;
#endif

    const double tick_dt = 1.0 / static_cast<double>(tick_rate);
    const double snapshot_interval = 1.0 / static_cast<double>(snapshot_rate);

    log::info("Dedicated server listening on 0.0.0.0:{} ({} Hz tick, {} Hz snapshot, "
              "max {} clients)",
              socket.local_port(), tick_rate, snapshot_rate, max_clients);

    double last = now_seconds();
    double accumulator = 0.0;
    double snapshot_timer = 0.0;
    double stats_timer = 0.0;
    uint64_t packets_in = 0;
    uint64_t packets_out = 0;
    uint64_t ticks = 0;
    uint64_t last_stats_in = 0;
    uint64_t last_stats_out = 0;
    ose::TickHistogram tick_lateness; // scheduler delay: how long a due tick waited
    ose::TickHistogram tick_cost;     // wall time inside game.tick()
    ose::TickHistogram snapshot_cost; // wall time to build and send one round of snapshots
    uint64_t tick_overruns = 0;       // ticks whose cost alone exceeded the whole tick budget

    while (g_running) {
        const double now = now_seconds();
        double frame_time = now - last;
        last = now;
        if (frame_time > 0.25) {
            frame_time = 0.25;
        }
        accumulator += frame_time;

        std::string receive_error;
        for (const net::ReceivedDatagram& packet : socket.receive_all(&receive_error)) {
            ++packets_in;
            for (const auto& response : game.handle_packet(packet.from, packet.data, now)) {
                std::string send_error;
                if (socket.send_to(response.endpoint, response.data, send_error)) {
                    ++packets_out;
                } else {
                    log::warn("send handshake to {}: {}", response.endpoint.to_string(),
                              send_error);
                }
            }
        }
        if (!receive_error.empty()) {
            log::warn("receive: {}", receive_error);
            receive_error.clear();
        }

        int ticks_this_frame = 0;
        while (accumulator >= tick_dt && ticks_this_frame < 8) {
            tick_lateness.record(accumulator - tick_dt);
            const double tick_begin = now_seconds();
            game.tick(now);
            const double cost = now_seconds() - tick_begin;
            tick_cost.record(cost);
            tick_overruns += cost > tick_dt ? 1U : 0U;
            accumulator -= tick_dt;
            ++ticks;
            ++ticks_this_frame;
        }
        if (ticks_this_frame == 8) {
            accumulator = 0.0; // drop excess rather than spiral
        }

        for (const auto& message : game.build_time_sync_packets(now)) {
            std::string send_error;
            if (socket.send_to(message.endpoint, message.data, send_error)) {
                ++packets_out;
            } else {
                log::warn("send time sync to {}: {}", message.endpoint.to_string(), send_error);
            }
        }

        snapshot_timer += frame_time;
        if (snapshot_timer >= snapshot_interval) {
            snapshot_timer = 0.0;
            const double snapshot_begin = now_seconds();
            for (const server::SnapshotPacketView& packet : game.build_snapshot_packet_views()) {
                std::string send_error;
                if (socket.send_to(*packet.endpoint, packet.data, send_error)) {
                    ++packets_out;
                } else {
                    log::warn("send to {}: {}", packet.endpoint->to_string(), send_error);
                }
            }
            snapshot_cost.record(now_seconds() - snapshot_begin);
        }

        stats_timer += frame_time;
        if (stats_timer >= 1.0) {
            std::string players;
            for (const auto& session : game.sessions()) {
                players += std::format(
                    " | p{} ({:.1f},{:.1f},{:.1f}) hp{:.0f} ap{:.0f} ack{} rej{} "
                    "vf{} shots{}/{}/{} throws{}/{} q{}",
                    session.player_id, session.state.position.x, session.state.position.y,
                    session.state.position.z, session.health, session.armor,
                    session.last_processed_command, session.commands_rejected,
                    session.validation_failures, session.shots_received, session.shots_accepted,
                    session.shots_rejected, session.throws_accepted, session.throws_rejected,
                    session.commands.size());
            }
            log::info("clients {} | tick {} | in {} pkt/s | out {} pkt/s | tick late p99 {:.3f} ms "
                      "max {:.3f} ms | tick cost p99 {:.3f} ms max {:.3f} ms of {:.3f} ms, "
                      "overruns {} | snapshot cost p99 {:.3f} ms max {:.3f} ms{}",
                      game.client_count(), game.tick_count(), packets_in - last_stats_in,
                      packets_out - last_stats_out, tick_lateness.percentile(0.99) * 1000.0,
                      tick_lateness.max_seconds() * 1000.0, tick_cost.percentile(0.99) * 1000.0,
                      tick_cost.max_seconds() * 1000.0, tick_dt * 1000.0, tick_overruns,
                      snapshot_cost.percentile(0.99) * 1000.0, snapshot_cost.max_seconds() * 1000.0,
                      players);
            tick_lateness.clear();
            tick_cost.clear();
            snapshot_cost.clear();
            tick_overruns = 0;
            last_stats_in = packets_in;
            last_stats_out = packets_out;
            stats_timer = 0.0;
        }

        pause_one_millisecond();
    }

    log::info("Dedicated server shutting down: ticks {} in {} out {}", ticks, packets_in,
              packets_out);
    socket.close();
    return 0;
}
