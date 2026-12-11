#pragma once

// Developer console window.

#include "engine/console/console.h"
#include "engine/platform/platform.h"

#include <string>
#include <vector>

namespace ose::client {

// Console UI state (all owned by main()).
struct ConsoleWindowContext {
    Console& console;
    Platform& platform;
    bool& console_open;
    bool& console_focus;
    bool& console_scroll_to_bottom;
    bool& console_window_placed;
    char (&console_input)[512];
    std::vector<std::string>& console_history;
    int& console_history_index;
    std::string& console_last_input;
    int& console_suggestion_index;
};

void draw_console_window(ConsoleWindowContext& ctx);

} // namespace ose::client
