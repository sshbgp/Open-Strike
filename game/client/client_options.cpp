#include "game/client/client_options.h"

#include "engine/core/log.h"
#include "engine/networking/protocol.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdlib>
#include <string>

namespace ose::client {

ClientOptions parse_client_options(int argc, char** argv) {
    ClientOptions options;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--frames" && i + 1 < argc) {
            options.max_frames = std::atoi(argv[++i]);
        } else if (arg == "--width" && i + 1 < argc) {
            options.window_width = std::max(320, std::atoi(argv[++i]));
        } else if (arg == "--height" && i + 1 < argc) {
            options.window_height = std::max(240, std::atoi(argv[++i]));
        } else if (arg == "--sensitivity" && i + 1 < argc) {
            options.mouse_sensitivity =
                std::clamp(static_cast<float>(std::atof(argv[++i])), 0.0001f, 8.0f);
        } else if (arg == "--windowed") {
            options.initial_display_mode = DisplayMode::windowed;
        } else if (arg == "--fullscreen") {
            options.initial_display_mode = DisplayMode::fullscreen;
        } else if (arg == "--fullscreen-windowed" || arg == "--borderless") {
            options.initial_display_mode = DisplayMode::fullscreen_windowed;
        } else if (arg == "--control") {
            options.control_port = 27900;
        } else if (arg == "--map" && i + 1 < argc) {
            options.map_path = argv[++i];
            options.explicit_map = true;
        } else if (arg == "--connect" && i + 1 < argc) {
            options.connect_address = argv[++i];
        } else if (arg == "--name" && i + 1 < argc) {
            options.player_name = argv[++i];
            if (!net::valid_player_name(options.player_name)) {
                log::warn("Invalid --name: use 1-10 UTF-8 bytes with no controls");
                options.player_name = "Player";
            }
        } else if (arg == "--buy-menu") {
            options.force_buy_menu = true;
        } else if (arg == "--console") {
            options.start_console = true;
        } else if (arg == "--profile") {
            if (i + 1 < argc) {
                ++i;
            }
            log::warn("Movement profiles are disabled; reference movement rules are always used");
        } else if (arg == "--exec" && i + 1 < argc) {
            options.startup_commands.emplace_back(argv[++i]);
        } else if (arg == "--benchmark") {
            options.benchmark = true;
        } else if (arg == "--benchmark-warmup" && i + 1 < argc) {
            options.benchmark_warmup = std::clamp(std::atoi(argv[++i]), 0, 100000);
        } else if (arg == "--benchmark-out" && i + 1 < argc) {
            options.benchmark_out = argv[++i];
        } else if (arg == "--screenshot" && i + 1 < argc) {
            options.screenshot_path = argv[++i];
        } else if (arg == "--config-dir") {
            options.config_directory =
                i + 1 < argc && !std::string_view{argv[i + 1]}.starts_with("--") ? argv[++i] : "";
        } else if (arg == "--help") {
            options.show_help = true;
            break;
        }
    }

    return options;
}

net::Endpoint parse_endpoint(std::string_view value) {
    net::Endpoint endpoint;
    const auto colon = value.find(':');
    if (colon == std::string_view::npos) {
        endpoint.address = std::string{value};
        return endpoint;
    }
    endpoint.address = std::string{value.substr(0, colon)};
    endpoint.port = static_cast<uint16_t>(std::atoi(std::string{value.substr(colon + 1)}.c_str()));
    return endpoint;
}

std::filesystem::path user_config_directory() {
    if (char* preference = SDL_GetPrefPath("open-strike", "Open-Strike"); preference != nullptr) {
        const std::filesystem::path directory{preference};
        SDL_free(preference);
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        return directory;
    }
    return std::filesystem::current_path();
}

} // namespace ose::client
