#pragma once

// Main menu: sidebar navigation, mode selection and session setup (see main_menu.cpp).

#include "engine/console/console.h"

#include <array>
#include <functional>
#include <string>

namespace ose::client {

enum class SessionMode {
    none,
    practice,
    deathmatch,
    team_deathmatch,
    duel,
    freeplay,
    surf,
    kz,
    competitive
};

// Client state the main menu reads and edits (all owned by main()).
struct MainMenuContext {
    Console& console;
    double now;
    bool has_map;
    bool& running;
    bool& settings_open;
    int& menu_tab;
    std::array<int, 4>& menu_card;
    int& menu_map;
    char (&menu_address)[128];
    std::string& menu_status;
    std::string& player_name;
    std::function<bool(SessionMode, std::string)> start_session;
    std::function<bool(const std::string&, std::string&)> start_network;
    std::string console_key; // the console key's name on this keyboard layout (² on AZERTY)
};

void draw_main_menu(MainMenuContext& ctx);

} // namespace ose::client
