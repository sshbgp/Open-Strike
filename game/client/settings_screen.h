#pragma once

// Settings screen: drawn by the client main loop while settings are open.

#include "engine/console/console.h"
#include "engine/networking/network_client.h"
#include "engine/platform/platform.h"

#include <memory>
#include <string>
#include <vector>

namespace ose::client {

// Client state the settings screen reads and edits (all owned by main()).
struct SettingsContext {
    Console& console;
    Platform& platform;
    const std::unique_ptr<net::NetworkClient>& network;
    bool& settings_open;
    bool main_menu_open;
    int& settings_category;
    std::string& settings_feedback;
    int& settings_width;
    int& settings_height;
    int& settings_refresh_hz;
    DisplayMode& current_display_mode;
    std::vector<DisplayResolution>& resolutions;
    int& mouse_dpi;
    int& binding_action; // key-rebind capture slot, -1 when idle
    void (*save_bindings_now)();
};

void draw_settings_screen(SettingsContext& ctx);

} // namespace ose::client
