#include "game/ui/hud.h"

#include "game/ui/hud_layout.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>

namespace ose::ui {
namespace {

constexpr ImU32 kPanel = IM_COL32(10, 12, 16, 190);
constexpr ImU32 kBorder = IM_COL32(255, 255, 255, 45);
constexpr ImU32 kText = IM_COL32(235, 238, 240, 255);
constexpr ImU32 kMuted = IM_COL32(160, 168, 176, 255);
constexpr ImU32 kTeamT = IM_COL32(235, 160, 45, 255);
constexpr ImU32 kTeamCT = IM_COL32(80, 150, 240, 255);
constexpr ImU32 kHealth = IM_COL32(95, 220, 125, 255);
constexpr ImU32 kArmor = IM_COL32(90, 165, 245, 255);
constexpr ImU32 kMoney = IM_COL32(120, 225, 120, 255);
constexpr ImU32 kBomb = IM_COL32(245, 70, 60, 255);

[[nodiscard]] ImVec2 tl(const Rect& r) {
    return {r.x, r.y};
}
[[nodiscard]] ImVec2 br(const Rect& r) {
    return {r.right(), r.bottom()};
}

void text(ImDrawList* draw, ImVec2 pos, float size, ImU32 color, const char* fmt, ...) {
    char buffer[256];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    draw->AddText(ImGui::GetFont(), size, pos, color, buffer);
}

[[nodiscard]] const char* weapon_name(uint8_t slot) {
    return slot == 1 ? "RIFLE" : "PISTOL";
}

[[nodiscard]] const char* phase_name(uint8_t phase) {
    switch (phase) {
    case 0:
        return "WARMUP";
    case 1:
        return "FREEZE";
    case 2:
        return "LIVE";
    case 3:
        return "ROUND END";
    case 4:
        return "HALFTIME";
    case 5:
        return "MATCH END";
    default:
        return "";
    }
}

void format_clock(char* out, std::size_t size, float seconds) {
    const int total = std::max(0, static_cast<int>(std::ceil(seconds)));
    std::snprintf(out, size, "%d:%02d", total / 60, total % 60);
}

void panel(ImDrawList* draw, const Rect& rect, ImU32 fill = kPanel) {
    draw->AddRectFilled(tl(rect), br(rect), fill, 6.0f);
    draw->AddRect(tl(rect), br(rect), kBorder, 6.0f);
}

void draw_radar(ImDrawList* draw, const HudState& state, const Rect& r, float scale) {
    panel(draw, r);
    const ImVec2 center{r.x + r.w * 0.5f, r.y + r.h * 0.48f};
    const float radius = std::min(r.w, r.h) * 0.36f;
    draw->AddCircleFilled(center, radius, IM_COL32(24, 36, 28, 230));
    draw->AddCircle(center, radius, IM_COL32(90, 140, 100, 160), 48, 1.5f);
    draw->AddLine({center.x, center.y - radius}, {center.x, center.y + radius},
                  IM_COL32(80, 120, 90, 90), 1.0f);
    draw->AddLine({center.x - radius, center.y}, {center.x + radius, center.y},
                  IM_COL32(80, 120, 90, 90), 1.0f);
    draw->AddCircleFilled(center, 3.5f * scale, state.team == 1 ? kTeamT : kTeamCT);
    if (state.bomb_planted) {
        draw->AddCircleFilled({center.x + radius * 0.35f, center.y - radius * 0.25f}, 4.0f * scale,
                              kBomb);
    }
    text(draw, {r.x + r.w * 0.08f, r.bottom() - 20.0f * scale}, 12.0f * scale, kMuted, "RADAR");
}

void draw_top_center(ImDrawList* draw, const HudState& state, const Rect& r, float scale) {
    panel(draw, r);
    char clock[16];
    format_clock(clock, sizeof(clock), state.phase_time_left);

    text(draw, {r.x + r.w * 0.10f, r.y + r.h * 0.22f}, 20.0f * scale, kTeamT, "%d", state.score_t);
    text(draw, {r.right() - r.w * 0.18f, r.y + r.h * 0.22f}, 20.0f * scale, kTeamCT, "%d",
         state.score_ct);
    text(draw, {r.x + r.w * 0.12f, r.y + r.h * 0.62f}, 12.0f * scale, kMuted, "ALIVE %d",
         state.alive_t);
    text(draw, {r.right() - r.w * 0.24f, r.y + r.h * 0.62f}, 12.0f * scale, kMuted, "ALIVE %d",
         state.alive_ct);

    const float timer_size = 28.0f * scale;
    const char* phase = phase_name(state.round_phase);
    const ImVec2 timer_size_px = ImGui::GetFont()->CalcTextSizeA(timer_size, 1000.0f, 0.0f, clock);
    const ImVec2 phase_size_px =
        ImGui::GetFont()->CalcTextSizeA(12.0f * scale, 1000.0f, 0.0f, phase);
    draw->AddText(ImGui::GetFont(), timer_size,
                  {r.x + (r.w - timer_size_px.x) * 0.5f, r.y + r.h * 0.12f}, kText, clock);
    draw->AddText(ImGui::GetFont(), 12.0f * scale,
                  {r.x + (r.w - phase_size_px.x) * 0.5f, r.y + r.h * 0.70f}, kMuted, phase);

    if (state.bomb_planted) {
        text(draw, {r.x + r.w * 0.5f - 48.0f * scale, r.bottom() + 6.0f * scale}, 16.0f * scale,
             kBomb, "BOMB %.0fs", state.bomb_timer);
    }
}

void draw_money(ImDrawList* draw, const HudState& state, const Rect& r, float scale) {
    panel(draw, r);
    text(draw, {r.x + 10.0f * scale, r.y + 6.0f * scale}, 12.0f * scale, kMuted, "MONEY");
    text(draw, {r.x + 10.0f * scale, r.y + r.h * 0.36f}, 22.0f * scale, kMoney, "$%d", state.money);
}

void draw_health_ammo(ImDrawList* draw, const HudState& state, const Rect& r, float scale) {
    panel(draw, r);
    const float third = r.w / 3.0f;
    text(draw, {r.x + third * 0.16f, r.y + r.h * 0.20f}, 12.0f * scale, kMuted, "HEALTH");
    text(draw, {r.x + third * 0.16f, r.y + r.h * 0.42f}, 26.0f * scale, kHealth, "%d",
         state.health);

    text(draw, {r.x + third * 1.16f, r.y + r.h * 0.20f}, 12.0f * scale, kMuted, "ARMOR");
    text(draw, {r.x + third * 1.16f, r.y + r.h * 0.42f}, 26.0f * scale, kArmor, "%d", state.armor);

    text(draw, {r.x + third * 2.20f, r.y + r.h * 0.20f}, 12.0f * scale, kMuted,
         state.reloading ? "RELOADING" : "AMMO");
    text(draw, {r.x + third * 2.10f, r.y + r.h * 0.42f}, 26.0f * scale, kText, "%d", state.ammo);
    text(draw, {r.x + third * 2.72f, r.y + r.h * 0.58f}, 12.0f * scale, kMuted, "/ %d",
         state.reserve);
}

void draw_weapon(ImDrawList* draw, const HudState& state, const Rect& r, float scale) {
    panel(draw, r);
    text(draw, {r.x + 10.0f * scale, r.y + 8.0f * scale}, 13.0f * scale, kMuted,
         weapon_name(state.weapon_slot));
    text(draw, {r.x + 10.0f * scale, r.y + r.h * 0.32f}, 30.0f * scale, kText, "%d", state.ammo);
    text(draw, {r.right() - 58.0f * scale, r.y + r.h * 0.56f}, 14.0f * scale, kMuted, "/ %d",
         state.reserve);
    if (state.reloading) {
        text(draw, {r.x + 10.0f * scale, r.bottom() - 20.0f * scale}, 12.0f * scale, kTeamT,
             "RELOADING");
    }
}

void draw_kill_feed(ImDrawList* draw, const HudState& state, float width, float height,
                    float scale) {
    if (state.kill_feed.empty()) {
        return;
    }
    const Rect area = kill_feed_rect(width, height);
    const int count = std::min<int>(static_cast<int>(state.kill_feed.size()), 6);
    for (int i = 0; i < count; ++i) {
        const KillFeedEntry& entry = state.kill_feed[static_cast<std::size_t>(
            state.kill_feed.size() - 1 - static_cast<std::size_t>(i))];
        const float row_h = 26.0f * scale;
        const float y = area.y + static_cast<float>(i) * (row_h + 4.0f * scale);
        const Rect row{area.x + area.w * 0.30f, y, area.w * 0.70f, row_h};
        draw->AddRectFilled(tl(row), br(row), IM_COL32(8, 10, 14, 210), 4.0f);
        draw->AddRect(tl(row), br(row), IM_COL32(255, 255, 255, 35), 4.0f);
        text(draw, {row.x + 8.0f * scale, row.y + 5.0f * scale}, 12.0f * scale, kText, "%s  >  %s",
             entry.killer.c_str(), entry.victim.c_str());
    }
}

void draw_scoreboard(ImDrawList* draw, const HudState& state, float width, float height,
                     float scale) {
    draw->AddRectFilled({0.0f, 0.0f}, {width, height}, IM_COL32(0, 0, 0, 185));
    const float panel_w = width * 0.68f;
    const float panel_h = height * 0.62f;
    const Rect panel{(width - panel_w) * 0.5f, (height - panel_h) * 0.5f, panel_w, panel_h};
    draw->AddRectFilled(tl(panel), br(panel), IM_COL32(11, 14, 19, 248), 8.0f);
    draw->AddRect(tl(panel), br(panel), IM_COL32(255, 255, 255, 55), 8.0f, 0, 1.5f);

    text(draw, {panel.x + 24.0f * scale, panel.y + 18.0f * scale}, 24.0f * scale, kText,
         "SCOREBOARD");
    char header[128];
    std::snprintf(header, sizeof(header), "T %d   :   CT %d", state.score_t, state.score_ct);
    text(draw, {panel.x + 24.0f * scale, panel.y + 50.0f * scale}, 18.0f * scale, kMuted, "%s",
         header);

    const float column_x = panel.x + panel.w * 0.52f;
    text(draw, {column_x, panel.y + 18.0f * scale}, 12.0f * scale, kMuted, "K");
    text(draw, {column_x + 42.0f * scale, panel.y + 18.0f * scale}, 12.0f * scale, kMuted, "D");
    text(draw, {column_x + 84.0f * scale, panel.y + 18.0f * scale}, 12.0f * scale, kMuted, "PING");
    text(draw, {column_x + 140.0f * scale, panel.y + 18.0f * scale}, 12.0f * scale, kMuted,
         "MONEY");

    float y = panel.y + 82.0f * scale;
    const float row_h = 24.0f * scale;
    for (const ScoreboardPlayer& player : state.scoreboard) {
        if (y + row_h > panel.bottom() - 12.0f * scale) {
            break;
        }
        const ImU32 team_color = player.team == 1 ? kTeamT : kTeamCT;
        draw->AddRectFilled(
            {panel.x + 12.0f * scale, y}, {panel.right() - 12.0f * scale, y + row_h - 2.0f * scale},
            player.local ? IM_COL32(50, 68, 92, 220) : IM_COL32(20, 24, 31, 210), 3.0f);
        draw->AddRectFilled({panel.x + 12.0f * scale, y},
                            {panel.x + 16.0f * scale, y + row_h - 2.0f * scale}, team_color);
        const ImU32 name_color = player.alive ? kText : kMuted;
        text(draw, {panel.x + 24.0f * scale, y + 4.0f * scale}, 13.0f * scale, name_color, "%s",
             player.name.c_str());
        text(draw, {column_x, y + 4.0f * scale}, 13.0f * scale, kText, "%u",
             static_cast<unsigned>(player.kills));
        text(draw, {column_x + 42.0f * scale, y + 4.0f * scale}, 13.0f * scale, kMuted, "%u",
             static_cast<unsigned>(player.deaths));
        text(draw, {column_x + 84.0f * scale, y + 4.0f * scale}, 13.0f * scale, kMuted, "%u",
             static_cast<unsigned>(player.ping_ms));
        text(draw, {column_x + 140.0f * scale, y + 4.0f * scale}, 13.0f * scale, kMoney, "$%d",
             player.money);
        y += row_h;
    }
}

void draw_buy_menu(ImDrawList* draw, const HudState& state, float width, float height,
                   float scale) {
    draw->AddRectFilled({0.0f, 0.0f}, {width, height}, IM_COL32(0, 0, 0, 175));
    const Rect panel_rect = buy_menu_rect(width, height);
    draw->AddRectFilled(tl(panel_rect), br(panel_rect), IM_COL32(14, 17, 22, 245), 8.0f);
    draw->AddRect(tl(panel_rect), br(panel_rect), state.team == 1 ? kTeamT : kTeamCT, 8.0f, 0,
                  2.0f);

    text(draw, {panel_rect.x + panel_rect.w * 0.03f, panel_rect.y + panel_rect.h * 0.035f},
         28.0f * scale, kText, "BUY MENU");
    text(draw, {panel_rect.right() - panel_rect.w * 0.16f, panel_rect.y + panel_rect.h * 0.045f},
         22.0f * scale, kMoney, "$%d", state.money);

    const char* headers[5] = {"EQUIPMENT", "PISTOLS", "MID-TIER", "RIFLES", "GRENADES"};
    for (int i = 0; i < 5; ++i) {
        const Rect col = buy_menu_column_rect(panel_rect, i);
        text(draw, {col.x, panel_rect.y + panel_rect.h * 0.105f}, 13.0f * scale, kMuted, "%s",
             headers[i]);

        draw->AddRectFilled({col.x, col.y}, {col.right(), col.bottom()}, IM_COL32(22, 26, 32, 220),
                            6.0f);
        draw->AddRect({col.x, col.y}, {col.right(), col.bottom()}, kBorder, 6.0f);

        if (i == 0) {
            text(draw, {col.x + 10.0f * scale, col.y + 18.0f * scale}, 17.0f * scale, kText,
                 "Armor");
            text(draw, {col.x + 10.0f * scale, col.y + 44.0f * scale}, 14.0f * scale, kMoney,
                 "$650");
            text(draw, {col.x + 10.0f * scale, col.bottom() - 28.0f * scale}, 13.0f * scale, kMuted,
                 "[2]");
        } else if (i == 3) {
            text(draw, {col.x + 10.0f * scale, col.y + 18.0f * scale}, 17.0f * scale, kText,
                 "Rifle");
            text(draw, {col.x + 10.0f * scale, col.y + 44.0f * scale}, 14.0f * scale, kMoney,
                 "$2700");
            text(draw, {col.x + 10.0f * scale, col.bottom() - 28.0f * scale}, 13.0f * scale, kMuted,
                 "[1]");
        } else {
            text(draw, {col.x + 10.0f * scale, col.y + 18.0f * scale}, 14.0f * scale, kMuted, "—");
        }
    }

    text(draw, {panel_rect.x + panel_rect.w * 0.03f, panel_rect.bottom() - panel_rect.h * 0.055f},
         13.0f * scale, kMuted,
         "B close  |  1 rifle  |  2 armour  |  CS2-style five-column layout");
}

} // namespace

void draw_hud(const HudState& state) {
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    if (display.x <= 1.0f || display.y <= 1.0f) {
        return;
    }

    const float width = display.x;
    const float height = display.y;
    const float scale = std::clamp(height / 1080.0f, 0.75f, 1.5f);

    draw_radar(draw, state, radar_rect(width, height), scale);
    draw_top_center(draw, state, top_center_rect(width, height), scale);
    draw_money(draw, state, money_rect(width, height), scale);
    draw_health_ammo(draw, state, health_ammo_rect(width, height), scale);
    draw_weapon(draw, state, weapon_rect(width, height), scale);
    draw_kill_feed(draw, state, width, height, scale);

    if (state.show_scoreboard) {
        draw_scoreboard(draw, state, width, height, scale);
    }

    if (state.buy_menu_open) {
        draw_buy_menu(draw, state, width, height, scale);
    }
}

} // namespace ose::ui
