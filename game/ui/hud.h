#pragma once

#include <array>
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
    bool local_involved = false;
    float time_left = 6.0f; // seconds until the entry expires (drives slide-in / fade-out)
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

// Top-down map geometry for the radar, in world units.
struct RadarRect {
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
    enum class Kind : uint8_t { floor, obstacle, bombsite, buyzone } kind = Kind::floor;
};

struct RadarBlip {
    float x = 0.0f;
    float y = 0.0f;
    uint8_t team = 0; // 0 neutral/practice target, 1 attackers, 2 defenders
    bool alive = true;
    bool has_bomb = false;
};

// One directional damage arrow: where the hit came from relative to where the player faces
// (0 = ahead, +90 = left), and its brightness 0..1.
struct DamageArrow {
    float relative_degrees = 0.0f;
    float alpha = 0.0f;
};

// One chat line for the HUD with its brightness 0..1 (older lines fade).
struct ChatLineView {
    std::string text;
    bool team_only = false;
    float alpha = 1.0f;
};

struct HudState {
    float radar_scale = 0.7f; // cl_radar_scale: map zoom, larger shows more (reference 0.25-1.0)
    bool networked = false;
    std::array<DamageArrow, 4> damage_arrows{};
    std::vector<ChatLineView> chat;
    uint8_t round_end_reason = 0; // game::RoundEndReason while the round is over (online)
    bool practice = false;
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
    bool bomb_dropped = false;
    bool carrying_bomb = false;
    float bomb_timer = 0.0f;
    float plant_progress = 0.0f;  // 0..1 while holding use to plant
    float defuse_progress = 0.0f; // 0..1 while holding use to defuse
    bool has_defuse_kit = false;
    bool helmet = false;
    int spec_mode = 0; // 0 first person, 1 free camera, 2 overview
    std::string spectate_name;
    float bomb_x = 0.0f;
    float bomb_y = 0.0f;

    uint8_t team = 0;
    bool alive = true;
    bool reloading = false;
    bool buy_menu_open = false;
    bool inventory_open = false; // pick which gun each exclusive slot sells
    std::string loadout_pistol = "usp_s";
    std::string loadout_rifle = "rifle";
    std::string loadout_heavy = "deagle";
    bool free_buy = false; // practice: everything is free
    bool show_scoreboard = false;
    float safezone_x = 1.0f;
    float safezone_y = 1.0f;
    float hud_scale = 1.0f;

    // Inventory (weapon catalog ids, 0xFF = empty) indexed by WeaponSlot, including equipment.
    std::array<uint8_t, 4> loadout{0xFF, 0xFF, 0xFF, 0xFF};
    uint8_t active_slot = 1;

    // Feedback timers, 1 -> 0 as they fade.
    float damage_flash = 0.0f;
    float flash = 0.0f;                // flashbang white-out, 0..1
    const char* grenade = nullptr;     // equipped grenade name (replaces the ammo readout)
    std::array<uint8_t, 6> grenades{}; // carried per type; matches GrenadeType::count
    bool buy_grenades = false;         // online: the server sells grenades

    // Practice stats.
    int practice_kills = 0;
    int practice_shots = 0;
    int practice_hits = 0;
    int practice_headshots = 0;
    float practice_ttk = 0.0f; // average seconds from target spawn to kill
    float practice_kpm = 0.0f; // kills per minute since the first shot
    int challenge_goal = 0;    // 0 = no timed challenge running
    int challenge_kills = 0;
    float challenge_time = 0.0f;
    float challenge_best = 0.0f;
    bool challenge_done = false;

    // Radar: local player position/yaw (degrees, 0 = +X) plus map geometry and blips.
    float player_x = 0.0f;
    float player_y = 0.0f;
    float player_yaw = 0.0f;
    const std::vector<RadarRect>* radar_geometry = nullptr;
    std::vector<RadarBlip> radar_blips;

    CrosshairState crosshair;
    bool scoped = false; // sniper scope overlay replaces the crosshair
    std::vector<ScoreboardPlayer> scoreboard;
    std::vector<KillFeedEntry> kill_feed;
};

// What the player did in interactive HUD panels this frame.
struct HudActions {
    int buy_item = -1; // weapon catalog id or net::kBuyBodyArmor (254); -1 none
    bool close_buy_menu = false;
    bool toggle_inventory = false;
    const char* equip_loadout = nullptr; // weapon id to put in its loadout slot
};

inline constexpr int kHudBuyBodyArmor = 254;
inline constexpr int kHudBodyArmorPrice = 650;
inline constexpr int kHudBuyKevlarHelmet = 249;
inline constexpr int kHudKevlarHelmetPrice = 1000;
inline constexpr int kHudHelmetUpgradePrice = 350;
inline constexpr int kHudBuyDefuseKit = 253;
inline constexpr int kHudDefuseKitPrice = 400;
inline constexpr int kHudBuyGrenadeFirst = 250; // + type (he, flash, smoke), net::kBuyGrenadeFirst
inline constexpr int kHudBuyDecoy = 246;        // lowest server-only buy code (246–254)

HudActions draw_hud(const HudState& state);

} // namespace ose::ui
