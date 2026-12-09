#pragma once

#include "engine/input/input.h"
#include "engine/movement/movement.h"
#include "engine/networking/udp_socket.h"
#include "engine/platform/platform.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace ose::client {

struct ClientOptions {
    int max_frames = 0;
    int window_width = 1920;
    int window_height = 1080;
    float mouse_sensitivity = kCS2DefaultSensitivity;
    float mouse_yaw = kDefaultMouseYaw;
    float mouse_pitch = kDefaultMousePitch;
    int mouse_dpi = 800;
    DisplayMode initial_display_mode = DisplayMode::fullscreen_windowed;
    std::string connect_address;
    std::string player_name = "Player";
    std::string map_path = "assets/maps/default.wmap";
    int control_port = 0;
    bool force_buy_menu = false;
    bool start_console = false;
    bool explicit_map = false;
    bool show_help = false;
    // Reproducible renderer benchmark: fixed practice scene, frozen input, JSON report.
    bool benchmark = false;
    int benchmark_warmup = 120;
    std::string benchmark_out;
    std::string screenshot_path;
    MovementProfile movement_profile = MovementProfile::csgo_inspired;
    std::vector<std::string> startup_commands;
};

[[nodiscard]] ClientOptions parse_client_options(int argc, char** argv);
[[nodiscard]] net::Endpoint parse_endpoint(std::string_view value);
[[nodiscard]] std::filesystem::path user_config_directory();

} // namespace ose::client
