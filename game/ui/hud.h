#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ose::ui {

struct ScoreboardPlayer {
    std::string name;
    uint8_t team = 0;
    uint16_t kills = 0;
    uint16_t deaths = 0;
    uint16_t ping_ms = 0;
    int money = 0;
    bool alive = true;
    bool local = false;
};

struct KillFeedEntry {
    std::string killer;
    std::string victim;
};

struct CrosshairState {
    int style = 2; // 0 none (Open-Strike), 2 legacy dynamic, 4 static cross, 6 dot
    float size = 5.0f;
    float gap = 0.0f;
    float thickness = 0.5f;
    float dynamic_spread = 0.0f;
    bool t_style = false;
    bool dot = false;
    bool outline = false;
    uint8_t red = 80;
    uint8_t green = 255;
    uint8_t blue = 120;
    uint8_t alpha = 230;
    uint8_t outline_red = 0;
    uint8_t outline_green = 0;
    uint8_t outline_blue = 0;
    uint8_t outline_alpha = 180;
};

struct HudState {
    bool networked = false;
    int health = 100;
    int armor = 0;
    int ammo = 0;
    int reserve = 0;
    int money = 0;

    uint8_t round_phase = 0;
    int round_number = 0;
    int score_t = 0;
    int score_ct = 0;
    int alive_t = 1;
    int alive_ct = 1;
    float phase_time_left = 0.0f;

    bool bomb_planted = false;
    float bomb_timer = 0.0f;

    uint8_t team = 0;
    bool alive = true;
    uint8_t weapon_slot = 0;
    bool reloading = false;
    bool buy_menu_open = false;
    bool show_scoreboard = false;
    float safezone_x = 1.0f;
    float safezone_y = 1.0f;
    float hud_scale = 1.0f;
    CrosshairState crosshair;
    std::vector<ScoreboardPlayer> scoreboard;
    std::vector<KillFeedEntry> kill_feed;
};

void draw_hud(const HudState& state);

} // namespace ose::ui
