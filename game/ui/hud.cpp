#include "game/ui/hud.h"

#include "game/ui/hud_layout.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <string>

namespace ose::ui {
namespace {

constexpr ImU32 kText = IM_COL32(244, 246, 249, 255);
constexpr ImU32 kMuted = IM_COL32(176, 183, 192, 235);
constexpr ImU32 kShadow = IM_COL32(0, 0, 0, 190);
constexpr ImU32 kTeamCT = IM_COL32(92, 161, 255, 255);
constexpr ImU32 kTeamT = IM_COL32(247, 183, 62, 255);
constexpr ImU32 kHealth = IM_COL32(240, 244, 248, 255);
constexpr ImU32 kHealthLow = IM_COL32(255, 76, 68, 255);
constexpr ImU32 kArmor = IM_COL32(112, 184, 255, 255);
constexpr ImU32 kMoney = IM_COL32(136, 224, 136, 245);
constexpr ImU32 kBomb = IM_COL32(255, 72, 64, 255);
constexpr ImU32 kPanel = IM_COL32(9, 11, 15, 196);
constexpr ImU32 kPanelSolid = IM_COL32(8, 10, 13, 246);
constexpr ImU32 kPanelSoft = IM_COL32(255, 255, 255, 12);
constexpr ImU32 kBorder = IM_COL32(255, 255, 255, 30);
constexpr ImU32 kRow = IM_COL32(255, 255, 255, 12);
constexpr ImU32 kRowAlt = IM_COL32(255, 255, 255, 20);
constexpr ImU32 kLocalRow = IM_COL32(100, 150, 220, 62);

[[nodiscard]] ImVec2 tl(const Rect& r) {
    return {r.x, r.y};
}
[[nodiscard]] ImVec2 br(const Rect& r) {
    return {r.right(), r.bottom()};
}

[[nodiscard]] float text_width(float size, const char* value) {
    return ImGui::GetFont()->CalcTextSizeA(size, 10000.0f, 0.0f, value).x;
}

void shadow_text(ImDrawList* draw, ImVec2 pos, float size, ImU32 color, const char* value) {
    const float offset = std::max(1.0f, size * 0.045f);
    draw->AddText(ImGui::GetFont(), size, {pos.x + offset, pos.y + offset}, kShadow, value);
    draw->AddText(ImGui::GetFont(), size, pos, color, value);
}

void textf(ImDrawList* draw, ImVec2 pos, float size, ImU32 color, const char* fmt, ...) {
    char buffer[256];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    shadow_text(draw, pos, size, color, buffer);
}

void text_center(ImDrawList* draw, float center_x, float y, float size, ImU32 color,
                 const char* value) {
    shadow_text(draw, {center_x - text_width(size, value) * 0.5f, y}, size, color, value);
}

void text_right(ImDrawList* draw, float right_x, float y, float size, ImU32 color,
                const char* value) {
    shadow_text(draw, {right_x - text_width(size, value), y}, size, color, value);
}

void panel(ImDrawList* draw, const Rect& r, float scale, ImU32 fill = kPanel) {
    const float radius = 9.0f * scale;
    draw->AddRectFilled(tl(r), br(r), fill, radius);
    draw->AddRect(tl(r), br(r), kBorder, radius, 0, 1.0f * scale);
}

[[nodiscard]] const char* weapon_name(uint8_t slot) {
    return slot == 1 ? "AK-47" : "M9";
}

[[nodiscard]] const char* phase_name(uint8_t phase) {
    switch (phase) {
    case 0:
        return "WARMUP";
    case 1:
        return "FREEZE TIME";
    case 2:
        return "ROUND LIVE";
    case 3:
        return "ROUND OVER";
    case 4:
        return "HALFTIME";
    case 5:
        return "MATCH OVER";
    default:
        return "";
    }
}

void format_clock(char* out, std::size_t size, float seconds) {
    const int total = std::max(0, static_cast<int>(std::ceil(seconds)));
    std::snprintf(out, size, "%d:%02d", total / 60, total % 60);
}

void draw_radar(ImDrawList* draw, const HudState& state, const Rect& r, float scale) {
    panel(draw, r, scale, IM_COL32(12, 20, 17, 218));
    const ImVec2 center{r.x + r.w * 0.5f, r.y + r.h * 0.53f};
    const float radius = std::min(r.w, r.h) * 0.35f;
    draw->AddCircleFilled(center, radius, IM_COL32(18, 30, 24, 205), 48);
    draw->AddCircle(center, radius * 0.72f, IM_COL32(112, 150, 122, 60), 48, 1.0f * scale);
    draw->AddLine({center.x, center.y - radius}, {center.x, center.y + radius},
                  IM_COL32(130, 160, 140, 36), 1.0f * scale);
    draw->AddLine({center.x - radius, center.y}, {center.x + radius, center.y},
                  IM_COL32(130, 160, 140, 36), 1.0f * scale);

    const ImU32 player_color = state.team == 1 ? kTeamT : state.team == 2 ? kTeamCT : kText;
    const float arrow = 7.5f * scale;
    draw->AddTriangleFilled({center.x, center.y - arrow},
                            {center.x - arrow * 0.62f, center.y + arrow * 0.55f},
                            {center.x + arrow * 0.62f, center.y + arrow * 0.55f}, player_color);
    if (state.bomb_planted) {
        draw->AddCircleFilled({center.x + radius * 0.32f, center.y - radius * 0.25f}, 4.0f * scale,
                              kBomb);
    }
    text_center(draw, r.x + r.w * 0.5f, r.y + 4.0f * scale, 10.0f * scale,
                IM_COL32(180, 190, 182, 110), "N");
}

void draw_top_center(ImDrawList* draw, const HudState& state, const Rect& r, float scale) {
    panel(draw, r, scale, IM_COL32(10, 12, 16, 210));
    const float inset = 8.0f * scale;
    const Rect ct_block{r.x + inset, r.y + inset, r.w * 0.30f, r.h - inset * 2.0f};
    const Rect t_block{r.right() - inset - ct_block.w, ct_block.y, ct_block.w, ct_block.h};
    draw->AddRectFilled(tl(ct_block), br(ct_block), IM_COL32(92, 161, 255, 26), 6.0f * scale);
    draw->AddRectFilled(tl(t_block), br(t_block), IM_COL32(247, 183, 62, 26), 6.0f * scale);

    const float ct_x = ct_block.x + ct_block.w * 0.5f;
    const float t_x = t_block.x + t_block.w * 0.5f;
    text_center(draw, ct_x, ct_block.y + 2.0f * scale, 11.0f * scale, kTeamCT, "CT");
    text_center(draw, t_x, t_block.y + 2.0f * scale, 11.0f * scale, kTeamT, "T");
    textf(draw,
          {ct_x - text_width(28.0f * scale, std::to_string(state.score_ct).c_str()) * 0.5f,
           ct_block.y + 15.0f * scale},
          28.0f * scale, kText, "%d", state.score_ct);
    textf(draw,
          {t_x - text_width(28.0f * scale, std::to_string(state.score_t).c_str()) * 0.5f,
           t_block.y + 15.0f * scale},
          28.0f * scale, kText, "%d", state.score_t);

    char clock[16];
    format_clock(clock, sizeof(clock), state.phase_time_left);
    text_center(draw, r.x + r.w * 0.5f, r.y + 6.0f * scale, 27.0f * scale, kText, clock);

    char round_label[32];
    if (state.round_phase == 2) {
        std::snprintf(round_label, sizeof(round_label), "ROUND %d", state.round_number);
    } else {
        std::snprintf(round_label, sizeof(round_label), "%s", phase_name(state.round_phase));
    }
    text_center(draw, r.x + r.w * 0.5f, r.y + 39.0f * scale, 10.0f * scale, kMuted, round_label);

    const int ct_pips = std::clamp(state.alive_ct, 0, 5);
    const int t_pips = std::clamp(state.alive_t, 0, 5);
    const float pip_w = 4.0f * scale;
    const float pip_h = 7.0f * scale;
    const float gap = 3.0f * scale;
    const float pip_y = r.bottom() - 14.0f * scale;
    for (int i = 0; i < 5; ++i) {
        const float cx =
            ct_x - (5.0f * (pip_w + gap) - gap) * 0.5f + static_cast<float>(i) * (pip_w + gap);
        draw->AddRectFilled({cx, pip_y}, {cx + pip_w, pip_y + pip_h},
                            i < ct_pips ? kTeamCT : IM_COL32(92, 161, 255, 38), 1.0f * scale);
        const float tx =
            t_x - (5.0f * (pip_w + gap) - gap) * 0.5f + static_cast<float>(i) * (pip_w + gap);
        draw->AddRectFilled({tx, pip_y}, {tx + pip_w, pip_y + pip_h},
                            i < t_pips ? kTeamT : IM_COL32(247, 183, 62, 38), 1.0f * scale);
    }

    if (state.bomb_planted) {
        char bomb[32];
        std::snprintf(bomb, sizeof(bomb), "BOMB %d",
                      std::max(0, static_cast<int>(std::ceil(state.bomb_timer))));
        const float w = text_width(12.0f * scale, bomb) + 16.0f * scale;
        const Rect pill{r.x + r.w * 0.5f - w * 0.5f, r.bottom() + 5.0f * scale, w, 20.0f * scale};
        draw->AddRectFilled(tl(pill), br(pill), IM_COL32(72, 12, 12, 225), 6.0f * scale);
        draw->AddRect(tl(pill), br(pill), IM_COL32(255, 86, 74, 100), 6.0f * scale, 0,
                      1.0f * scale);
        text_center(draw, r.x + r.w * 0.5f, pill.y + 3.0f * scale, 12.0f * scale, kBomb, bomb);
    }
}

void draw_kill_feed(ImDrawList* draw, const HudState& state, const Rect& area, float scale) {
    if (state.kill_feed.empty()) {
        return;
    }
    const int count = std::min<int>(static_cast<int>(state.kill_feed.size()), 5);
    const float size = 14.0f * scale;
    for (int i = 0; i < count; ++i) {
        const KillFeedEntry& entry = state.kill_feed[static_cast<std::size_t>(
            state.kill_feed.size() - 1 - static_cast<std::size_t>(i))];
        const float y = area.y + static_cast<float>(i) * 23.0f * scale;
        const float killer_w = text_width(size, entry.killer.c_str());
        const float victim_w = text_width(size, entry.victim.c_str());
        const float gap = 12.0f * scale;
        const float total = killer_w + victim_w + gap * 2.0f;
        const float x = area.right() - total;
        const Rect row{x - 7.0f * scale, y - 2.0f * scale, total + 14.0f * scale, 19.0f * scale};
        draw->AddRectFilled(tl(row), br(row), IM_COL32(8, 10, 13, 128), 5.0f * scale);
        shadow_text(draw, {x, y}, size, kText, entry.killer.c_str());
        draw->AddRectFilled({x + killer_w + gap - 2.0f * scale, y + 2.0f * scale},
                            {x + killer_w + gap + 2.0f * scale, y + size * 0.82f}, kBomb,
                            1.0f * scale);
        shadow_text(draw, {x + killer_w + gap * 2.0f - 2.0f * scale, y}, size, kMuted,
                    entry.victim.c_str());
    }
}

void draw_health_armor(ImDrawList* draw, const HudState& state, const Rect& health,
                       const Rect& armor, float scale) {
    const ImU32 health_color = state.health <= 25 ? kHealthLow : kHealth;
    const float icon = 9.0f * scale;
    const float hx = health.x + icon;
    const float hy = health.y + health.h * 0.52f;
    draw->AddLine({hx - icon, hy}, {hx + icon, hy}, health_color, 2.5f * scale);
    draw->AddLine({hx, hy - icon}, {hx, hy + icon}, health_color, 2.5f * scale);
    textf(draw, {health.x + icon * 2.7f, health.y + health.h * 0.18f}, 35.0f * scale, health_color,
          "%d", std::clamp(state.health, 0, 999));

    const ImU32 armor_color = state.armor > 0 ? kArmor : IM_COL32(122, 130, 140, 170);
    const float s = 7.5f * scale;
    const float ax = armor.x + s;
    const float ay = armor.y + armor.h * 0.52f;
    const ImVec2 shield[] = {{ax - s, ay - s},
                             {ax + s, ay - s},
                             {ax + s, ay + s * 0.35f},
                             {ax, ay + s * 1.25f},
                             {ax - s, ay + s * 0.35f}};
    draw->AddConvexPolyFilled(shield, 5, IM_COL32(112, 184, 255, 26));
    draw->AddPolyline(shield, 5, armor_color, ImDrawFlags_Closed, 1.8f * scale);
    textf(draw, {armor.x + s * 2.7f, armor.y + armor.h * 0.27f}, 27.0f * scale, armor_color, "%d",
          std::clamp(state.armor, 0, 999));
}

void draw_ammo(ImDrawList* draw, const HudState& state, const Rect& r, float scale) {
    textf(draw, {r.x, r.y + 1.0f * scale}, 11.0f * scale, kMuted, "%s",
          weapon_name(state.weapon_slot));

    char ammo[16];
    char reserve[24];
    std::snprintf(ammo, sizeof(ammo), "%d", state.ammo);
    std::snprintf(reserve, sizeof(reserve), "/ %d", state.reserve);
    text_right(draw, r.right(), r.y + 12.0f * scale, 46.0f * scale, kText, ammo);
    text_right(draw, r.right(), r.bottom() - 17.0f * scale, 17.0f * scale, kMuted, reserve);
    if (state.reloading) {
        textf(draw, {r.x, r.bottom() - 16.0f * scale}, 11.0f * scale, kTeamT, "RELOADING");
    }
}

void draw_crosshair(const HudState& state, float width, float height) {
    const CrosshairState& c = state.crosshair;
    if (c.style == 0) {
        return;
    }
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    const float ui_scale = std::clamp(height / 1080.0f, 0.75f, 1.5f);
    const ImVec2 center{width * 0.5f, height * 0.5f};
    const float size = std::clamp(c.size, 0.0f, 20.0f) * ui_scale * 1.75f;
    const float dynamic =
        (c.style == 1 || c.style == 2 || c.style == 5 || c.style == 7 || c.style == 9)
            ? std::clamp(c.dynamic_spread, 0.0f, 40.0f) * ui_scale
            : 0.0f;
    const float gap = std::max(0.0f, std::clamp(c.gap, -10.0f, 20.0f) * ui_scale + dynamic);
    const float thickness = std::max(1.0f, std::clamp(c.thickness, 0.0f, 8.0f) * ui_scale);
    const ImU32 color = IM_COL32(c.red, c.green, c.blue, c.alpha);
    const ImU32 outline = IM_COL32(c.outline_red, c.outline_green, c.outline_blue, c.outline_alpha);

    const auto line = [&](ImVec2 a, ImVec2 b, ImU32 line_color, float width_px) {
        draw->AddLine(a, b, line_color, width_px);
    };
    const auto bar = [&](ImVec2 a, ImVec2 b) {
        if (c.outline) {
            line(a, b, outline, thickness + 2.0f * ui_scale);
        }
        line(a, b, color, thickness);
    };

    if (c.style == 6) {
        draw->AddCircleFilled(center, thickness * 0.75f, color);
        return;
    }
    if (c.style == 8) {
        const float half = gap + size;
        if (c.outline) {
            draw->AddRect({center.x - half, center.y - half}, {center.x + half, center.y + half},
                          outline, 0.0f, 0, thickness + 2.0f * ui_scale);
        }
        draw->AddRect({center.x - half, center.y - half}, {center.x + half, center.y + half}, color,
                      0.0f, 0, thickness);
        return;
    }
    if (c.style == 1 || c.style == 3) {
        if (c.outline) {
            draw->AddCircle(center, gap + size, outline, 48, thickness + 2.0f * ui_scale);
        }
        draw->AddCircle(center, gap + size, color, 48, thickness);
        if (c.dot) {
            draw->AddCircleFilled(center, thickness * 0.75f, color);
        }
        return;
    }

    bar({center.x - gap - size, center.y}, {center.x - gap, center.y});
    bar({center.x + gap, center.y}, {center.x + gap + size, center.y});
    bar({center.x, center.y + gap}, {center.x, center.y + gap + size});
    if (!c.t_style) {
        bar({center.x, center.y - gap - size}, {center.x, center.y - gap});
    }
    if (c.dot) {
        draw->AddCircleFilled(center, thickness * 0.75f, color);
    }
}

void draw_scoreboard(ImDrawList* draw, const HudState& state, float width, float height,
                     float scale) {
    draw->AddRectFilled({0.0f, 0.0f}, {width, height}, IM_COL32(0, 0, 0, 168));
    const float panel_w = width * 0.86f;
    const float panel_h = height * 0.78f;
    const Rect panel{(width - panel_w) * 0.5f, (height - panel_h) * 0.5f, panel_w, panel_h};
    draw->AddRectFilled(tl(panel), br(panel), kPanelSolid, 12.0f * scale);
    draw->AddRect(tl(panel), br(panel), kBorder, 12.0f * scale, 0, 1.0f * scale);

    textf(draw, {panel.x + 24.0f * scale, panel.y + 18.0f * scale}, 20.0f * scale, kText, "MATCH");
    text_center(
        draw, panel.x + panel.w * 0.5f, panel.y + 18.0f * scale, 20.0f * scale, kText,
        std::string(std::to_string(state.score_ct) + "  :  " + std::to_string(state.score_t))
            .c_str());

    const float column_gap = panel.w * 0.025f;
    const float column_w = (panel.w - column_gap * 3.0f) * 0.5f;
    const Rect ct_panel{panel.x + column_gap, panel.y + 60.0f * scale, column_w,
                        panel.h - 78.0f * scale};
    const Rect t_panel{ct_panel.right() + column_gap, ct_panel.y, column_w, ct_panel.h};
    const auto draw_team = [&](const Rect& area, const char* name, int score, ImU32 color,
                               uint8_t team) {
        const Rect header{area.x, area.y, area.w, 32.0f * scale};
        draw->AddRectFilled(tl(header), br(header), color, 6.0f * scale);
        textf(draw, {header.x + 12.0f * scale, header.y + 6.0f * scale}, 15.0f * scale,
              IM_COL32(8, 10, 12, 235), "%s", name);
        text_right(draw, header.right() - 12.0f * scale, header.y + 4.0f * scale, 17.0f * scale,
                   IM_COL32(8, 10, 12, 235), std::to_string(score).c_str());

        const float cols[5] = {area.x + area.w * 0.50f, area.x + area.w * 0.62f,
                               area.x + area.w * 0.74f, area.x + area.w * 0.87f,
                               area.x + area.w * 0.98f};
        const char* labels[5] = {"PLAYER", "K", "D", "PING", "$"};
        for (int i = 0; i < 5; ++i) {
            if (i == 0) {
                textf(draw, {area.x + 12.0f * scale, header.bottom() + 6.0f * scale}, 9.0f * scale,
                      kMuted, "%s", labels[i]);
            } else {
                text_right(draw, cols[i], header.bottom() + 6.0f * scale, 9.0f * scale, kMuted,
                           labels[i]);
            }
        }

        float y = header.bottom() + 20.0f * scale;
        const float row_h = 24.0f * scale;
        bool alt = false;
        for (const ScoreboardPlayer& player : state.scoreboard) {
            if (player.team != team) {
                continue;
            }
            if (y + row_h > area.bottom()) {
                break;
            }
            if (player.local) {
                draw->AddRectFilled({area.x, y}, {area.right(), y + row_h - 1.0f * scale},
                                    kLocalRow, 4.0f * scale);
            } else if (alt) {
                draw->AddRectFilled({area.x, y}, {area.right(), y + row_h - 1.0f * scale}, kRow,
                                    4.0f * scale);
            }
            const ImU32 name_color = player.alive ? kText : kMuted;
            textf(draw, {area.x + 12.0f * scale, y + 3.0f * scale}, 12.0f * scale, name_color, "%s",
                  player.name.c_str());
            text_right(draw, cols[1], y + 3.0f * scale, 12.0f * scale, kText,
                       std::to_string(player.kills).c_str());
            text_right(draw, cols[2], y + 3.0f * scale, 12.0f * scale, kMuted,
                       std::to_string(player.deaths).c_str());
            text_right(draw, cols[3], y + 3.0f * scale, 12.0f * scale, kMuted,
                       std::to_string(player.ping_ms).c_str());
            text_right(draw, cols[4], y + 3.0f * scale, 12.0f * scale, kTeamT,
                       std::to_string(player.money).c_str());
            y += row_h;
            alt = !alt;
        }
    };

    draw_team(ct_panel, "COUNTER-TERRORISTS", state.score_ct, kTeamCT, 2);
    draw_team(t_panel, "TERRORISTS", state.score_t, kTeamT, 1);
}

void draw_buy_menu(ImDrawList* draw, const HudState& state, float width, float height,
                   float scale) {
    draw->AddRectFilled({0.0f, 0.0f}, {width, height}, IM_COL32(0, 0, 0, 172));
    const Rect panel = buy_menu_rect(width, height);
    draw->AddRectFilled(tl(panel), br(panel), kPanelSolid, 12.0f * scale);
    draw->AddRect(tl(panel), br(panel), kBorder, 12.0f * scale, 0, 1.0f * scale);

    textf(draw, {panel.x + 24.0f * scale, panel.y + 16.0f * scale}, 24.0f * scale, kText,
          "BUY MENU");
    text_right(draw, panel.right() - 24.0f * scale, panel.y + 20.0f * scale, 19.0f * scale, kTeamT,
               std::to_string(state.money).c_str());

    const char* headers[5] = {"EQUIPMENT", "PISTOLS", "MID-TIER", "RIFLES", "GRENADES"};
    for (int i = 0; i < 5; ++i) {
        const Rect col = buy_menu_column_rect(panel, i);
        textf(draw, {col.x, panel.y + panel.h * 0.125f}, 10.0f * scale, kMuted, "%s", headers[i]);
        draw->AddRectFilled({col.x, col.y - 4.0f * scale}, {col.right(), col.y - 2.0f * scale},
                            IM_COL32(255, 255, 255, 18));

        if (i == 0 || i == 3) {
            const bool armor = i == 0;
            const Rect card{col.x, col.y + 2.0f * scale, col.w - 6.0f * scale, 58.0f * scale};
            draw->AddRectFilled(tl(card), br(card), kPanelSoft, 6.0f * scale);
            draw->AddRect(tl(card), br(card), kBorder, 6.0f * scale, 0, 1.0f * scale);
            textf(draw, {card.x + 10.0f * scale, card.y + 8.0f * scale}, 15.0f * scale, kText, "%s",
                  armor ? "Kevlar" : "AK-47");
            textf(draw, {card.x + 10.0f * scale, card.y + 31.0f * scale}, 12.0f * scale, kTeamT,
                  "%s", armor ? "$650" : "$2700");
            text_right(draw, card.right() - 10.0f * scale, card.y + 31.0f * scale, 11.0f * scale,
                       kMuted, armor ? "[2]" : "[1]");
        } else {
            textf(draw, {col.x, col.y + 4.0f * scale}, 12.0f * scale, IM_COL32(120, 128, 138, 160),
                  "—");
        }
    }

    textf(draw, {panel.x + 24.0f * scale, panel.bottom() - 26.0f * scale}, 10.0f * scale, kMuted,
          "B close   |   1 rifle   |   2 armour");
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
    const float scale =
        std::clamp(height / 1080.0f, 0.75f, 1.5f) * std::clamp(state.hud_scale, 0.5f, 1.5f);
    const float safe_x = std::clamp(state.safezone_x, 0.5f, 1.0f);
    const float safe_y = std::clamp(state.safezone_y, 0.5f, 1.0f);
    const float hud_width = width * safe_x;
    const float hud_height = height * safe_y;
    const float offset_x = (width - hud_width) * 0.5f;
    const float offset_y = (height - hud_height) * 0.5f;
    const auto safe_rect = [&](Rect r) {
        r.x += offset_x;
        r.y += offset_y;
        return r;
    };

    draw_radar(draw, state, safe_rect(radar_rect(hud_width, hud_height)), scale);
    draw_top_center(draw, state, safe_rect(top_center_rect(hud_width, hud_height)), scale);
    draw_health_armor(draw, state, safe_rect(health_rect(hud_width, hud_height)),
                      safe_rect(armor_rect(hud_width, hud_height)), scale);
    draw_ammo(draw, state, safe_rect(ammo_rect(hud_width, hud_height)), scale);
    draw_kill_feed(draw, state, safe_rect(kill_feed_rect(hud_width, hud_height)), scale);

    if (state.show_scoreboard) {
        draw_scoreboard(draw, state, width, height, scale);
    }
    if (state.buy_menu_open) {
        draw_buy_menu(draw, state, width, height, scale);
    }
    draw_crosshair(state, width, height);
}

} // namespace ose::ui
