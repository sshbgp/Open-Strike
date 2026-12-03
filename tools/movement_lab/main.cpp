// Open-Strike movement laboratory.
//
// Replays deterministic input scenarios at a fixed 128 Hz tick and prints a CSV
// trace. This is the primary tool for reproducing and reviewing movement changes.
// It is intentionally headless: no window, no GPU, no frame-rate dependence.

#include "engine/movement/movement.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string_view>
#include <vector>

namespace {

using ose::CollisionWorld;
using ose::Movement;
using ose::MovementInput;
using ose::MovementProfile;
using ose::MovementRules;
using ose::MovementState;
using ose::Vec3;

constexpr float kTick = 1.0f / 128.0f;

struct Scenario {
    std::string_view name;
    MovementState initial;
    int ticks = 128;
    std::function<MovementInput(int, const MovementState&)> input;
};

[[nodiscard]] Vec3 right_of(const Vec3& velocity) {
    // up x velocity, horizontal, normalized
    const Vec3 up{0.0f, 0.0f, 1.0f};
    const Vec3 r = ose::cross(up, velocity);
    const Vec3 flat{r.x, r.y, 0.0f};
    return ose::normalized_2d(flat);
}

[[nodiscard]] std::vector<Scenario> make_scenarios() {
    std::vector<Scenario> scenarios;

    {
        Scenario s;
        s.name = "accelerate";
        s.ticks = 192;
        s.input = [](int, const MovementState&) {
            MovementInput in;
            in.wish_dir = {1.0f, 0.0f, 0.0f};
            return in;
        };
        scenarios.push_back(s);
    }

    {
        Scenario s;
        s.name = "friction";
        s.initial.velocity = {250.0f, 0.0f, 0.0f};
        s.ticks = 192;
        s.input = [](int, const MovementState&) { return MovementInput{}; };
        scenarios.push_back(s);
    }

    {
        Scenario s;
        s.name = "counter_strafe";
        s.ticks = 192;
        s.input = [](int tick, const MovementState&) {
            MovementInput in;
            in.wish_dir = tick < 128 ? Vec3{1.0f, 0.0f, 0.0f} : Vec3{-1.0f, 0.0f, 0.0f};
            return in;
        };
        scenarios.push_back(s);
    }

    {
        Scenario s;
        s.name = "jump";
        s.ticks = 256;
        s.input = [](int tick, const MovementState&) {
            MovementInput in;
            in.jump = (tick == 0);
            return in;
        };
        scenarios.push_back(s);
    }

    {
        Scenario s;
        s.name = "air_strafe";
        s.initial.velocity = {250.0f, 0.0f, 0.0f};
        s.ticks = 256;
        s.input = [](int tick, const MovementState& state) {
            MovementInput in;
            if (tick == 0) {
                in.jump = true;
                return in;
            }
            in.wish_dir = right_of(state.velocity);
            return in;
        };
        scenarios.push_back(s);
    }

    {
        Scenario s;
        s.name = "crouch_jump";
        s.ticks = 256;
        s.initial.ducking = 1.0f;
        s.input = [](int tick, const MovementState&) {
            MovementInput in;
            in.jump = (tick == 0);
            in.crouch = true;
            return in;
        };
        scenarios.push_back(s);
    }

    {
        Scenario s;
        s.name = "jump_hold";
        s.ticks = 512;
        MovementRules rules;
        (void)rules;
        s.input = [](int, const MovementState&) {
            MovementInput in;
            in.jump = true;
            return in;
        };
        scenarios.push_back(s);
    }

    {
        Scenario s;
        s.name = "wall_stop";
        s.initial.velocity = {250.0f, 0.0f, 0.0f};
        s.ticks = 192;
        s.input = [](int, const MovementState&) {
            MovementInput in;
            in.wish_dir = {1.0f, 0.0f, 0.0f};
            return in;
        };
        scenarios.push_back(s);
    }

    return scenarios;
}

void print_banner() {
    std::printf("scenario,tick,time,x,y,z,vx,vy,vz,speed,grounded,ducking\n");
}

void run_scenario(const Scenario& scenario, const MovementRules& rules) {
    Movement movement{rules};

    CollisionWorld world;
    if (scenario.name == "wall_stop") {
        // A wall 100 units ahead of the start position.
        world.add_box({{100.0f, -64.0f, 0.0f}, {132.0f, 64.0f, 72.0f}});
    }

    MovementState state = scenario.initial;
    for (int tick = 0; tick < scenario.ticks; ++tick) {
        const MovementInput input = scenario.input(tick, state);
        const auto step = movement.step(state, input, world);
        state = step.state;

        std::printf("%.*s,%d,%.6f,%.4f,%.4f,%.4f,%.3f,%.3f,%.3f,%.3f,%d,%.3f\n",
                    static_cast<int>(scenario.name.size()), scenario.name.data(), tick,
                    static_cast<double>(tick) * kTick, static_cast<double>(state.position.x),
                    static_cast<double>(state.position.y), static_cast<double>(state.position.z),
                    static_cast<double>(state.velocity.x), static_cast<double>(state.velocity.y),
                    static_cast<double>(state.velocity.z),
                    static_cast<double>(ose::length(state.velocity)), state.grounded ? 1 : 0,
                    static_cast<double>(state.ducking));
    }
}

} // namespace

int main(int argc, char** argv) {
    std::string_view only;
    MovementProfile profile = MovementProfile::csgo_inspired;
    bool bench = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--scenario" && i + 1 < argc) {
            only = argv[++i];
        } else if (arg == "--profile" && i + 1 < argc) {
            const std::string_view name{argv[++i]};
            if (!ose::movement_profile_from_name(name, profile)) {
                std::fprintf(stderr, "unknown movement profile: %.*s\n",
                             static_cast<int>(name.size()), name.data());
                return 1;
            }
        } else if (arg == "--bench") {
            bench = true;
        } else if (arg == "--help") {
            std::printf("usage: movement_lab [--scenario NAME] [--profile NAME] [--bench]\n");
            std::printf("scenarios: accelerate friction counter_strafe jump "
                        "air_strafe crouch_jump jump_hold wall_stop\n");
            std::printf("profiles: csgo cs2 openstrike\n");
            return 0;
        }
    }

    MovementRules rules = ose::make_movement_rules(profile);
    rules.fixed_dt = kTick;
    std::fprintf(stderr, "movement profile: %s\n", ose::movement_profile_name(profile));

    if (bench) {
        CollisionWorld world;
        world.add_box({{100.0f, -64.0f, 0.0f}, {132.0f, 64.0f, 72.0f}});
        Movement movement{rules};
        MovementState state;
        constexpr int kBenchTicks = 2'000'000;
        const auto start = std::chrono::steady_clock::now();
        for (int tick = 0; tick < kBenchTicks; ++tick) {
            MovementInput input;
            input.wish_dir = {1.0f, (tick % 3 == 0) ? 0.25f : -0.25f, 0.0f};
            input.jump = (tick % 37 == 0);
            state = movement.step(state, input, world).state;
        }
        const auto end = std::chrono::steady_clock::now();
        const double seconds = std::chrono::duration<double>(end - start).count();
        std::printf("bench_ticks=%d seconds=%.6f ticks_per_second=%.0f ns_per_tick=%.2f\n",
                    kBenchTicks, seconds, static_cast<double>(kBenchTicks) / seconds,
                    seconds * 1.0e9 / static_cast<double>(kBenchTicks));
        return 0;
    }

    print_banner();

    for (const Scenario& scenario : make_scenarios()) {
        if (!only.empty() && scenario.name != only) {
            continue;
        }
        run_scenario(scenario, rules);
    }

    return 0;
}
