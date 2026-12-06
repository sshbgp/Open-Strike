#include "game/ui/hud.h"

#include "engine/renderer/icons.h"

#include "engine/weapons/grenade.h"
#include "engine/weapons/weapon_catalog.h"
#include "game/ui/hud_layout.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <tuple>

namespace ose::ui {
namespace {

static_assert(std::tuple_size_v<decltype(HudState{}.grenades)> ==
              static_cast<std::size_t>(GrenadeType::count));
static_assert(std::tuple_size_v<decltype(HudState{}.loadout)> ==
              static_cast<std::size_t>(WeaponSlot::count));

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

[[nodiscard]] ImFont* font(int index) {
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    if (index >= 0 && index < atlas->Fonts.Size) {
        return atlas->Fonts[index];
    }
    return ImGui::GetFont();
}

void shadow_text_font(ImDrawList* draw, int index, ImVec2 pos, float size, ImU32 color,
                      const char* value) {
    const float offset = std::max(1.0f, size * 0.045f);
    draw->AddText(font(index), size, {pos.x + offset, pos.y + offset}, kShadow, value);
    draw->AddText(font(index), size, pos, color, value);
}

void textf_font(ImDrawList* draw, int index, ImVec2 pos, float size, ImU32 color, const char* fmt,
                ...) {
    char buffer[256];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    shadow_text_font(draw, index, pos, size, color, buffer);
}

void text_right_font(ImDrawList* draw, int index, float right_x, float y, float size, ImU32 color,
                     const char* value) {
    const float w = font(index)->CalcTextSizeA(size, 10000.0f, 0.0f, value).x;
    shadow_text_font(draw, index, {right_x - w, y}, size, color, value);
}

void panel(ImDrawList* draw, const Rect& r, float scale, ImU32 fill = kPanel) {
    const float radius = 9.0f * scale;
    draw->AddRectFilled(tl(r), br(r), fill, radius);
    draw->AddRect(tl(r), br(r), kBorder, radius, 0, 1.0f * scale);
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
    panel(draw, r, scale, IM_COL32(10, 16, 14, 222));
    const ImVec2 center{r.x + r.w * 0.5f, r.y + r.h * 0.5f};
    const float half = std::min(r.w, r.h) * 0.5f - 4.0f * scale;
    // World units from centre to edge: 1600 at the default cl_radar_scale 0.7.
    const float kRange = 1600.0f * std::clamp(state.radar_scale, 0.25f, 1.0f) / 0.7f;
    const float k = half / kRange;
    // Rotate so the player always looks "up" on the radar.
    const float yaw = state.player_yaw * 0.01745329252f;
    const float cs = std::cos(yaw);
    const float sn = std::sin(yaw);
    const auto to_radar = [&](float wx, float wy) {
        const float dx = wx - state.player_x;
        const float dy = wy - state.player_y;
        const float fwd = dx * cs + dy * sn;  // along view
        const float side = dx * sn - dy * cs; // to the right
        return ImVec2{center.x + side * k, center.y - fwd * k};
    };

    draw->PushClipRect(tl(r), br(r), true);
    if (state.radar_geometry != nullptr) {
        for (const RadarRect& rect : *state.radar_geometry) {
            ImU32 fill = IM_COL32(56, 72, 64, 150);
            switch (rect.kind) {
            case RadarRect::Kind::obstacle:
                fill = IM_COL32(150, 168, 158, 120);
                break;
            case RadarRect::Kind::bombsite:
                fill = IM_COL32(255, 72, 64, 55);
                break;
            case RadarRect::Kind::buyzone:
                fill = IM_COL32(136, 224, 136, 40);
                break;
            default:
                break;
            }
            const ImVec2 q[4] = {to_radar(rect.x0, rect.y0), to_radar(rect.x1, rect.y0),
                                 to_radar(rect.x1, rect.y1), to_radar(rect.x0, rect.y1)};
            draw->AddConvexPolyFilled(q, 4, fill);
        }
    } else {
        draw->AddCircle(center, half * 0.5f, IM_COL32(112, 150, 122, 50), 48, 1.0f * scale);
    }
    for (const RadarBlip& blip : state.radar_blips) {
        const ImVec2 p = to_radar(blip.x, blip.y);
        const ImU32 c = !blip.alive      ? IM_COL32(120, 120, 120, 140)
                        : blip.team == 1 ? kTeamT
                        : blip.team == 2 ? kTeamCT
                                         : IM_COL32(255, 92, 80, 230);
        if (blip.alive) {
            draw->AddCircleFilled(p, 3.4f * scale, c, 12);
            if (blip.has_bomb) {
                draw->AddCircle(p, 5.6f * scale, IM_COL32(255, 196, 64, 230), 12, 1.5f * scale);
            }
        } else {
            const float x = 3.0f * scale;
            draw->AddLine({p.x - x, p.y - x}, {p.x + x, p.y + x}, c, 1.5f * scale);
            draw->AddLine({p.x - x, p.y + x}, {p.x + x, p.y - x}, c, 1.5f * scale);
        }
    }
    if (state.bomb_planted || (state.bomb_dropped && state.team == 1)) {
        const ImVec2 p = to_radar(state.bomb_x, state.bomb_y);
        const float pulse = 0.6f + 0.4f * std::sin(static_cast<float>(ImGui::GetTime()) * 8.0f);
        const ImU32 color = state.bomb_planted
                                ? IM_COL32(255, 72, 64, static_cast<int>(255 * pulse))
                                : IM_COL32(255, 176, 48, 230);
        draw->AddCircleFilled(p, 4.5f * scale, color);
    }
    draw->PopClipRect();

    // View cone + player arrow.
    const ImU32 player_color = state.team == 1 ? kTeamT : state.team == 2 ? kTeamCT : kText;
    const float cone = half * 0.55f;
    draw->AddTriangleFilled(center, {center.x - cone * 0.55f, center.y - cone},
                            {center.x + cone * 0.55f, center.y - cone},
                            IM_COL32(255, 255, 255, 14));
    const float arrow = 6.5f * scale;
    draw->AddTriangleFilled({center.x, center.y - arrow},
                            {center.x - arrow * 0.66f, center.y + arrow * 0.6f},
                            {center.x + arrow * 0.66f, center.y + arrow * 0.6f}, player_color);
    draw->AddRect(tl(r), br(r), IM_COL32(255, 255, 255, 36), 9.0f * scale, 0, 1.0f * scale);
}

// ---- Animated HUD state (one local player, so file-level state is fine) -------------------
struct HudAnim {
    bool init = false;
    float health = 100.0f;       // displayed number, eases to the real value
    float health_trail = 100.0f; // white "damage chip" that lingers, then drains
    float health_hit = 0.0f;     // 1 -> 0 after taking damage
    int last_health = 100;
    float armor = 0.0f;
    int last_money = 0;
    int money_delta = 0;
    float money_flash = 0.0f; // 1 -> 0 after money changes
    int last_ammo = 0;
    float ammo_pop = 0.0f; // 1 -> 0 after firing
    int last_slot = -1;
    float slots_visible = 0.0f; // weapon list shows after a switch, then fades
    float slots_hold = 0.0f;
    float reload_spin = 0.0f;
};
HudAnim g_anim;

[[nodiscard]] ImU32 alpha_mul(ImU32 color, float alpha) {
    const float a =
        static_cast<float>((color >> IM_COL32_A_SHIFT) & 0xFF) * std::clamp(alpha, 0.0f, 1.0f);
    return (color & ~IM_COL32_A_MASK) | (static_cast<ImU32>(a) << IM_COL32_A_SHIFT);
}

void update_anim(const HudState& state) {
    const float dt = std::min(ImGui::GetIO().DeltaTime, 0.05f);
    HudAnim& a = g_anim;
    if (!a.init) {
        a = HudAnim{};
        a.init = true;
        a.health = a.health_trail = static_cast<float>(state.health);
        a.last_health = state.health;
        a.armor = static_cast<float>(state.armor);
        a.last_money = state.money;
        a.last_ammo = state.ammo;
        a.last_slot = state.active_slot;
    }
    if (state.health < a.last_health) {
        a.health_hit = 1.0f;
    } else if (state.health > a.last_health) {
        a.health_trail = static_cast<float>(state.health); // healed / respawned: no chip
    }
    a.last_health = state.health;
    a.health += (static_cast<float>(state.health) - a.health) * std::min(1.0f, dt * 14.0f);
    a.health_hit = std::max(0.0f, a.health_hit - dt * 1.6f);
    if (a.health_hit < 0.55f) { // chip holds briefly, then drains toward real health
        a.health_trail +=
            (static_cast<float>(state.health) - a.health_trail) * std::min(1.0f, dt * 5.0f);
    }
    a.armor += (static_cast<float>(state.armor) - a.armor) * std::min(1.0f, dt * 14.0f);

    if (state.money != a.last_money) {
        a.money_delta = state.money - a.last_money;
        a.money_flash = 1.0f;
        a.last_money = state.money;
    }
    a.money_flash = std::max(0.0f, a.money_flash - dt * 0.6f);

    if (state.ammo < a.last_ammo) {
        a.ammo_pop = 1.0f;
    }
    a.last_ammo = state.ammo;
    a.ammo_pop = std::max(0.0f, a.ammo_pop - dt * 9.0f);

    if (state.active_slot != a.last_slot) {
        a.last_slot = state.active_slot;
        a.slots_hold = 2.2f;
    }
    a.slots_hold = std::max(0.0f, a.slots_hold - dt);
    const float slots_target = (a.slots_hold > 0.0f || state.buy_menu_open) ? 1.0f : 0.0f;
    a.slots_visible += (slots_target - a.slots_visible) * std::min(1.0f, dt * 10.0f);
    a.reload_spin += dt * 7.0f;
}

void draw_top_center(ImDrawList* draw, const HudState& state, const Rect& r, float scale) {
    // Compact score strip: [DEF score | clock | score ATK], alive pips under each team.
    const float h = 46.0f * scale;
    const float clock_w = 92.0f * scale;
    const float team_w = 64.0f * scale;
    const float cx = r.x + r.w * 0.5f;
    const float y = r.y;
    const ImVec2 clock_min{cx - clock_w * 0.5f, y};
    const ImVec2 clock_max{cx + clock_w * 0.5f, y + h};
    draw->AddRectFilled({clock_min.x - team_w, y}, {clock_min.x, y + h}, IM_COL32(92, 161, 255, 46),
                        4.0f * scale, ImDrawFlags_RoundCornersLeft);
    draw->AddRectFilled({clock_max.x, y}, {clock_max.x + team_w, y + h}, IM_COL32(247, 183, 62, 46),
                        4.0f * scale, ImDrawFlags_RoundCornersRight);
    draw->AddRectFilled(clock_min, clock_max, IM_COL32(8, 10, 13, 200));
    draw->AddRectFilled({clock_min.x - team_w, y + h - 2.0f * scale}, {clock_min.x, y + h},
                        kTeamCT);
    draw->AddRectFilled({clock_max.x, y + h - 2.0f * scale}, {clock_max.x + team_w, y + h}, kTeamT);

    char score[8];
    std::snprintf(score, sizeof(score), "%d", state.score_ct);
    text_center(draw, clock_min.x - team_w * 0.5f, y + 8.0f * scale, 28.0f * scale, kText, score);
    std::snprintf(score, sizeof(score), "%d", state.score_t);
    text_center(draw, clock_max.x + team_w * 0.5f, y + 8.0f * scale, 28.0f * scale, kText, score);

    char clock[16];
    format_clock(clock, sizeof(clock), state.phase_time_left);
    const bool urgent = state.round_phase == 2 && state.phase_time_left <= 10.0f;
    const float pulse =
        urgent ? 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 8.0f) : 0.0f;
    text_center(draw, cx, y + 5.0f * scale, 26.0f * scale,
                urgent ? alpha_mul(kHealthLow, 0.7f + 0.3f * pulse) : kText, clock);
    char round_label[32];
    if (state.round_phase == 2) {
        std::snprintf(round_label, sizeof(round_label), "ROUND %d", state.round_number);
    } else {
        std::snprintf(round_label, sizeof(round_label), "%s", phase_name(state.round_phase));
    }
    text_center(draw, cx, y + 31.0f * scale, 10.0f * scale, kMuted, round_label);

    // Alive pips.
    const float pip = 5.0f * scale;
    const float gap = 3.0f * scale;
    const float pip_y = y + h + 5.0f * scale;
    for (int i = 0; i < 5; ++i) {
        const float off = static_cast<float>(i) * (pip + gap);
        draw->AddRectFilled({clock_min.x - pip - off, pip_y}, {clock_min.x - off, pip_y + pip},
                            i < state.alive_ct ? kTeamCT : IM_COL32(92, 161, 255, 40), 1.0f);
        draw->AddRectFilled({clock_max.x + off, pip_y}, {clock_max.x + off + pip, pip_y + pip},
                            i < state.alive_t ? kTeamT : IM_COL32(247, 183, 62, 40), 1.0f);
    }

    if (state.bomb_planted ||
        (state.team == 1 && (state.carrying_bomb || state.bomb_dropped))) {
        const float beat = 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) *
                                                  (state.bomb_timer < 10.0f ? 14.0f : 6.0f));
        char bomb[32];
        if (state.bomb_planted) {
            std::snprintf(bomb, sizeof(bomb), "BOMB  %d",
                          std::max(0, static_cast<int>(std::ceil(state.bomb_timer))));
        } else if (state.carrying_bomb) {
            std::snprintf(bomb, sizeof(bomb), "C4");
        } else {
            std::snprintf(bomb, sizeof(bomb), "BOMB DOWN");
        }
        const float w = text_width(13.0f * scale, bomb) + 22.0f * scale;
        const ImVec2 min{cx - w * 0.5f, pip_y + pip + 8.0f * scale};
        const ImVec2 max{cx + w * 0.5f, min.y + 22.0f * scale};
        const int alpha = state.bomb_planted ? static_cast<int>(170 + 70 * beat) : 180;
        draw->AddRectFilled(min, max, IM_COL32(110, 14, 14, alpha), 4.0f * scale);
        text_center(draw, cx, min.y + 4.0f * scale, 13.0f * scale, kText, bomb);
    } else if (state.plant_progress > 0.0f) {
        const float width = 120.0f * scale;
        const ImVec2 min{cx - width * 0.5f, pip_y + pip + 8.0f * scale};
        const ImVec2 max{cx + width * 0.5f, min.y + 8.0f * scale};
        draw->AddRectFilled(min, max, IM_COL32(40, 16, 16, 200), 2.0f * scale);
        draw->AddRectFilled(min, {min.x + width * std::clamp(state.plant_progress, 0.0f, 1.0f), max.y},
                            IM_COL32(220, 64, 48, 230), 2.0f * scale);
    } else if (state.defuse_progress > 0.0f) {
        const float width = 120.0f * scale;
        const ImVec2 min{cx - width * 0.5f, pip_y + pip + 8.0f * scale};
        const ImVec2 max{cx + width * 0.5f, min.y + 8.0f * scale};
        draw->AddRectFilled(min, max, IM_COL32(16, 28, 48, 200), 2.0f * scale);
        draw->AddRectFilled(min,
                            {min.x + width * std::clamp(state.defuse_progress, 0.0f, 1.0f), max.y},
                            IM_COL32(90, 160, 255, 230), 2.0f * scale);
    }
    if (!state.alive || state.team == 0) {
        const char* mode = state.spec_mode == 1   ? "FREE CAM"
                           : state.spec_mode == 2 ? "OVERVIEW"
                                                  : "FIRST PERSON";
        char line[96];
        if (state.spectate_name.empty()) {
            std::snprintf(line, sizeof(line), "SPECTATING   %s", mode);
        } else {
            std::snprintf(line, sizeof(line), "SPECTATING  %s   %s", state.spectate_name.c_str(),
                          mode);
        }
        const float w = text_width(13.0f * scale, line) + 22.0f * scale;
        const ImVec2 min{cx - w * 0.5f, pip_y + pip + 34.0f * scale};
        const ImVec2 max{cx + w * 0.5f, min.y + 22.0f * scale};
        draw->AddRectFilled(min, max, IM_COL32(12, 16, 22, 200), 4.0f * scale);
        text_center(draw, cx, min.y + 4.0f * scale, 13.0f * scale, kText, line);
    }
}

void draw_kill_feed(ImDrawList* draw, const HudState& state, const Rect& area, float scale) {
    const int count = std::min<int>(static_cast<int>(state.kill_feed.size()), 5);
    const float size = 14.0f * scale;
    float y = area.y;
    for (int i = 0; i < count; ++i) {
        const KillFeedEntry& entry =
            state.kill_feed[state.kill_feed.size() - 1 - static_cast<std::size_t>(i)];
        const float age = 6.0f - entry.time_left;
        const float in = std::clamp(age / 0.18f, 0.0f, 1.0f);
        const float out = std::clamp(entry.time_left / 0.5f, 0.0f, 1.0f);
        const float alpha = std::min(in, out);
        const float slide = (1.0f - in) * (1.0f - in) * 40.0f * scale;
        const float killer_w = text_width(size, entry.killer.c_str());
        const float victim_w = text_width(size, entry.victim.c_str());
        const float icon_w = 22.0f * scale;
        const float pad = 9.0f * scale;
        const float total = killer_w + icon_w + victim_w + pad * 2.0f + 12.0f * scale;
        const float x = area.right() - total + slide;
        const float row_h = 24.0f * scale;
        draw->AddRectFilled({x, y}, {x + total, y + row_h},
                            alpha_mul(IM_COL32(8, 10, 13, 170), alpha), 3.0f * scale);
        if (entry.local_involved) { // your kills get a red outline, as players expect
            draw->AddRect({x, y}, {x + total, y + row_h},
                          alpha_mul(IM_COL32(230, 60, 50, 230), alpha), 3.0f * scale, 0,
                          1.5f * scale);
        }
        const float ty = y + (row_h - size) * 0.5f;
        shadow_text(draw, {x + pad, ty}, size, alpha_mul(kTeamT, alpha), entry.killer.c_str());
        shadow_text(draw, {x + pad + killer_w + 6.0f * scale, ty}, size, alpha_mul(kText, alpha),
                    ICON_SKULL);
        shadow_text(draw, {x + pad + killer_w + icon_w + 6.0f * scale, ty}, size,
                    alpha_mul(kTeamCT, alpha), entry.victim.c_str());
        y += (row_h + 4.0f * scale) * alpha;
    }
}

void bar(ImDrawList* draw, ImVec2 pos, float w, float h, float fraction, ImU32 color, float scale) {
    draw->AddRectFilled(pos, {pos.x + w, pos.y + h}, IM_COL32(255, 255, 255, 30), 1.0f * scale);
    const float f = std::clamp(fraction, 0.0f, 1.0f);
    if (f > 0.0f) {
        draw->AddRectFilled(pos, {pos.x + w * f, pos.y + h}, color, 1.0f * scale);
    }
}

void draw_health_armor(ImDrawList* draw, const HudState& state, const Rect& health,
                       const Rect& armor, float scale) {
    const HudAnim& a = g_anim;
    // Soft gradient instead of a box: keeps the screen clean, numbers stay readable.
    draw->AddRectFilledMultiColor({0.0f, health.y - 20.0f * scale},
                                  {armor.right() + 120.0f * scale, health.bottom() + 40.0f * scale},
                                  IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0),
                                  IM_COL32(0, 0, 0, 170));
    const bool low = state.health <= 25;
    const float pulse =
        low ? 0.65f + 0.35f * std::sin(static_cast<float>(ImGui::GetTime()) * 6.0f) : 1.0f;
    const ImU32 health_color = low ? alpha_mul(kHealthLow, pulse) : kHealth;
    const float num = 40.0f * scale;
    const float base_y = health.bottom() - 24.0f * scale - num;
    // Damage flash: the number briefly tints red.
    const ImU32 number_color = a.health_hit > 0.0f && !low
                                   ? IM_COL32(255, static_cast<int>(255 - 150 * a.health_hit),
                                              static_cast<int>(255 - 160 * a.health_hit), 255)
                                   : health_color;
    shadow_text(draw, {health.x, base_y + num * 0.22f}, 22.0f * scale, health_color, ICON_HEART);
    textf_font(draw, 1, {health.x + 30.0f * scale, base_y}, num, number_color, "%d",
               static_cast<int>(std::lround(std::clamp(a.health, 0.0f, 999.0f))));
    const float bar_w = health.w + 20.0f * scale;
    const ImVec2 bar_pos{health.x, health.bottom() - 16.0f * scale};
    draw->AddRectFilled(bar_pos, {bar_pos.x + bar_w, bar_pos.y + 4.0f * scale},
                        IM_COL32(255, 255, 255, 30));
    draw->AddRectFilled(bar_pos,
                        {bar_pos.x + bar_w * std::clamp(a.health_trail / 100.0f, 0.0f, 1.0f),
                         bar_pos.y + 4.0f * scale},
                        IM_COL32(255, 120, 100, 200));
    draw->AddRectFilled(
        bar_pos,
        {bar_pos.x + bar_w * std::clamp(a.health / 100.0f, 0.0f, 1.0f), bar_pos.y + 4.0f * scale},
        health_color);

    const ImU32 armor_color = state.armor > 0 ? kArmor : IM_COL32(122, 130, 140, 150);
    shadow_text(draw, {armor.x, base_y + num * 0.22f}, 22.0f * scale, armor_color, ICON_DEFENDER);
    textf_font(draw, 1, {armor.x + 30.0f * scale, base_y}, num, armor_color, "%d",
               static_cast<int>(std::lround(std::clamp(a.armor, 0.0f, 999.0f))));
    bar(draw, {armor.x, health.bottom() - 16.0f * scale}, armor.w, 4.0f * scale, a.armor / 100.0f,
        armor_color, scale);

    if (!state.practice) {
        const float my = base_y - 34.0f * scale;
        textf_font(draw, 1, {health.x, my}, 24.0f * scale, kMoney, "$%d", state.money);
        if (a.money_flash > 0.0f && a.money_delta != 0) {
            const float rise = (1.0f - a.money_flash) * 18.0f * scale;
            textf_font(draw, 1,
                       {health.x + text_width(24.0f * scale, "$00000") + 10.0f * scale, my - rise},
                       18.0f * scale,
                       alpha_mul(a.money_delta > 0 ? kMoney : kHealthLow, a.money_flash),
                       a.money_delta > 0 ? "+$%d" : "-$%d", std::abs(a.money_delta));
        }
    }
}

void draw_ammo(ImDrawList* draw, const HudState& state, const Rect& r, float scale) {
    const HudAnim& a = g_anim;
    const uint8_t active =
        state.loadout[std::min<std::size_t>(state.active_slot, state.loadout.size() - 1)];
    const bool valid = is_valid_weapon(active);
    const WeaponDef* def = valid ? &weapon_def(active) : nullptr;
    draw->AddRectFilledMultiColor({r.x - 120.0f * scale, r.y - 20.0f * scale},
                                  {r.right() + 80.0f * scale, r.bottom() + 40.0f * scale},
                                  IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0),
                                  IM_COL32(0, 0, 0, 170), IM_COL32(0, 0, 0, 0));
    const float right = r.right();
    if (state.grenade != nullptr) {
        const float num_bottom = r.bottom() - 24.0f * scale;
        text_right_font(draw, 1, right, num_bottom - 34.0f * scale, 30.0f * scale, kText,
                        state.grenade);
        text_right(draw, right, num_bottom + 2.0f * scale, 14.0f * scale, kMuted,
                   "LMB throw  \xC2\xB7  4 next grenade");
        return;
    }
    if (def == nullptr || !def->melee) {
        char ammo[16];
        char reserve[24];
        std::snprintf(ammo, sizeof(ammo), "%d", state.ammo);
        std::snprintf(reserve, sizeof(reserve), "/ %d", state.reserve);
        const bool low = def != nullptr && state.ammo <= std::max(1, def->magazine / 5);
        const float reserve_w = text_width(20.0f * scale, reserve);
        // Firing "pops" the magazine count for a few frames.
        const float size = (44.0f + 6.0f * a.ammo_pop) * scale;
        const float num_bottom = r.bottom() - 24.0f * scale;
        text_right_font(draw, 1, right - reserve_w - 8.0f * scale, num_bottom - size, size,
                        low ? kHealthLow : kText, ammo);
        text_right(draw, right, num_bottom - 26.0f * scale, 20.0f * scale, kMuted, reserve);
        if (def != nullptr) {
            text_right_font(draw, 1, right, num_bottom - 44.0f * scale - 18.0f * scale,
                            14.0f * scale, kMuted, def->name.c_str());
        }
        if (def != nullptr && def->magazine > 0) {
            // One tick per round (capped) reads faster than a bar.
            const int mag = std::min(def->magazine, 40);
            const float tick_w =
                std::max(2.0f, (r.w * 0.8f) / static_cast<float>(mag) - 2.0f * scale);
            for (int i = 0; i < mag; ++i) {
                const float x = right - static_cast<float>(i + 1) * (tick_w + 2.0f * scale);
                const bool full = i < state.ammo * mag / std::max(1, def->magazine);
                draw->AddRectFilled({x, r.bottom() - 8.0f * scale},
                                    {x + tick_w, r.bottom() - 4.0f * scale},
                                    full ? (low ? kHealthLow : IM_COL32(255, 255, 255, 190))
                                         : IM_COL32(255, 255, 255, 30));
            }
        }
    }
    if (state.reloading) {
        // Spinning arc next to the ammo while reloading.
        const ImVec2 c{r.x + 10.0f * scale, r.bottom() - 46.0f * scale};
        const float rad = 9.0f * scale;
        draw->PathArcTo(c, rad, a.reload_spin, a.reload_spin + 4.2f, 24);
        draw->PathStroke(kTeamT, 0, 2.5f * scale);
        textf_font(draw, 1, {c.x + rad + 8.0f * scale, c.y - 7.0f * scale}, 13.0f * scale, kTeamT,
                   "RELOADING");
    }

    // Weapon list: slides in on a weapon switch, fades out after ~2 s (always shown in buy menu).
    if (a.slots_visible < 0.01f) {
        return;
    }
    float y = r.y - 10.0f * scale;
    const float slide = (1.0f - a.slots_visible) * 30.0f * scale;
    for (int slot = static_cast<int>(state.loadout.size()) - 1; slot >= 0; --slot) {
        const uint8_t id = state.loadout[static_cast<std::size_t>(slot)];
        if (!is_valid_weapon(id)) {
            continue;
        }
        const bool selected = slot == state.active_slot;
        const float h = 26.0f * scale;
        y -= h + 4.0f * scale;
        const Rect row{r.x + r.w * 0.25f + slide, y, r.w * 0.75f, h};
        draw->AddRectFilled(
            tl(row), br(row),
            alpha_mul(selected ? IM_COL32(255, 255, 255, 34) : IM_COL32(9, 11, 15, 120),
                      a.slots_visible),
            3.0f * scale);
        if (selected) {
            draw->AddRectFilled({row.right() - 3.0f * scale, row.y}, br(row),
                                alpha_mul(kTeamT, a.slots_visible));
        }
        char key[4];
        const int key_number = slot == static_cast<int>(WeaponSlot::equipment) ? 5 : slot + 1;
        std::snprintf(key, sizeof(key), "%d", key_number);
        textf(draw, {row.x + 8.0f * scale, row.y + 6.0f * scale}, 12.0f * scale,
              alpha_mul(kMuted, a.slots_visible), "%s", key);
        text_right(draw, row.right() - 12.0f * scale, row.y + 5.0f * scale, 14.0f * scale,
                   alpha_mul(selected ? kText : kMuted, a.slots_visible),
                   weapon_def(id).name.c_str());
    }
}

void draw_feedback(ImDrawList* draw, const HudState& state, float width, float height,
                   float scale) {
    if (state.damage_flash > 0.0f) {
        const int a = static_cast<int>(std::clamp(state.damage_flash, 0.0f, 1.0f) * 120.0f);
        const ImU32 edge = IM_COL32(200, 20, 20, a);
        const ImU32 clear = IM_COL32(200, 20, 20, 0);
        const float band = height * 0.18f;
        draw->AddRectFilledMultiColor({0, 0}, {width, band}, edge, edge, clear, clear);
        draw->AddRectFilledMultiColor({0, height - band}, {width, height}, clear, clear, edge,
                                      edge);
        draw->AddRectFilledMultiColor({0, 0}, {band, height}, edge, clear, clear, edge);
        draw->AddRectFilledMultiColor({width - band, 0}, {width, height}, clear, edge, edge, clear);
    }
    if (state.hit_marker > 0.0f) {
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        const float t = std::clamp(state.hit_marker, 0.0f, 1.0f);
        const ImU32 c = state.hit_marker_kill ? IM_COL32(255, 70, 60, static_cast<int>(255 * t))
                                              : IM_COL32(255, 255, 255, static_cast<int>(235 * t));
        const ImVec2 m{width * 0.5f, height * 0.5f};
        const float in = 6.0f * scale;
        const float out = (state.hit_marker_kill ? 15.0f : 12.0f) * scale;
        const float th = 2.0f * scale;
        fg->AddLine({m.x - in, m.y - in}, {m.x - out, m.y - out}, c, th);
        fg->AddLine({m.x + in, m.y - in}, {m.x + out, m.y - out}, c, th);
        fg->AddLine({m.x - in, m.y + in}, {m.x - out, m.y + out}, c, th);
        fg->AddLine({m.x + in, m.y + in}, {m.x + out, m.y + out}, c, th);
    }
}

void draw_practice_stats(ImDrawList* draw, const HudState& state, const Rect& anchor, float scale) {
    const bool challenge = state.challenge_goal > 0;
    const Rect r{anchor.x, anchor.bottom() + 8.0f * scale, anchor.w,
                 (challenge ? 122.0f : 90.0f) * scale};
    panel(draw, r, scale, IM_COL32(9, 11, 15, 168));
    const float acc = state.practice_shots > 0 ? 100.0f * static_cast<float>(state.practice_hits) /
                                                     static_cast<float>(state.practice_shots)
                                               : 0.0f;
    const float hs = state.practice_kills > 0
                         ? 100.0f * static_cast<float>(state.practice_headshots) /
                               static_cast<float>(state.practice_kills)
                         : 0.0f;
    const float x = r.x + 10.0f * scale;
    textf_font(draw, 1, {x, r.y + 6.0f * scale}, 12.0f * scale, kTeamT, "PRACTICE");
    textf(draw, {x, r.y + 22.0f * scale}, 12.0f * scale, kText, "Kills %d   HS %.0f%%",
          state.practice_kills, hs);
    textf(draw, {x, r.y + 38.0f * scale}, 12.0f * scale, kText, "Accuracy %.0f%%  (%d/%d)", acc,
          state.practice_hits, state.practice_shots);
    textf(draw, {x, r.y + 54.0f * scale}, 12.0f * scale, kText, "TTK %.0f ms   %.1f kills/min",
          state.practice_ttk * 1000.0f, state.practice_kpm);
    float y = r.y + 70.0f * scale;
    if (challenge) {
        textf_font(draw, 1, {x, y}, 12.0f * scale, state.challenge_done ? kTeamCT : kTeamT,
                   "CHALLENGE %d/%d  %.2fs", state.challenge_kills, state.challenge_goal,
                   state.challenge_time);
        y += 16.0f * scale;
        if (state.challenge_best > 0.0f) {
            textf(draw, {x, y}, 11.0f * scale, kMuted, "Best %.2fs", state.challenge_best);
        }
        y += 16.0f * scale;
    }
    textf(draw, {x, y}, 10.0f * scale, kMuted, "B buy   T training   1/2/3 switch");
}

// Scope: black outside a circular lens, thin reticle lines through the centre.
void draw_scope(float width, float height) {
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    const ImVec2 c{width * 0.5f, height * 0.5f};
    const float r = height * 0.48f;
    const ImU32 black = IM_COL32(0, 0, 0, 255);
    draw->AddRectFilled({0, 0}, {c.x - r, height}, black);
    draw->AddRectFilled({c.x + r, 0}, {width, height}, black);
    // Lens edge: a thick ring hides the square corners between the bars and the circle.
    draw->AddCircle(c, r * 1.25f, black, 96, r * 0.5f);
    const ImU32 line = IM_COL32(0, 0, 0, 230);
    draw->AddLine({c.x - r, c.y}, {c.x + r, c.y}, line, 1.5f);
    draw->AddLine({c.x, c.y - r}, {c.x, c.y + r}, line, 1.5f);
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
                       player.money < 0 ? "-" : std::to_string(player.money).c_str());
            y += row_h;
            alt = !alt;
        }
    };

    draw_team(ct_panel, "DEFENDERS", state.score_ct, kTeamCT, 2);
    draw_team(t_panel, "ATTACKERS", state.score_t, kTeamT, 1);
}

HudActions draw_buy_menu(const HudState& state, float width, float height, float scale) {
    HudActions actions;
    ImGui::SetNextWindowPos({0.0f, 0.0f});
    ImGui::SetNextWindowSize({width, height});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.0f, 0.0f});
    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBackground |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;
    ImGui::Begin("##os_buy_menu", nullptr, kFlags);
    ImDrawList* draw = ImGui::GetWindowDrawList();

    draw->AddRectFilled({0.0f, 0.0f}, {width, height}, IM_COL32(0, 0, 0, 150));
    const Rect panel = buy_menu_rect(width, height);
    draw->AddRectFilled(tl(panel), br(panel), IM_COL32(10, 12, 16, 240), 14.0f * scale);
    draw->AddRect(tl(panel), br(panel), kBorder, 14.0f * scale, 0, 1.0f * scale);
    const ImU32 accent = state.team == 2 ? kTeamCT : kTeamT;
    draw->AddRectFilled({panel.x, panel.y}, {panel.right(), panel.y + 3.0f * scale}, accent,
                        14.0f * scale, ImDrawFlags_RoundCornersTop);

    textf_font(draw, 1, {panel.x + 24.0f * scale, panel.y + 18.0f * scale}, 28.0f * scale, kText,
               "ARMORY");
    textf(draw, {panel.x + 26.0f * scale, panel.y + 50.0f * scale}, 12.0f * scale, kMuted, "%s",
          state.team == 2 ? "DEFENDERS LOADOUT" : "ATTACKERS LOADOUT");
    char money[32];
    if (state.free_buy) {
        std::snprintf(money, sizeof(money), "FREE");
    } else {
        std::snprintf(money, sizeof(money), "$%d", state.money);
    }
    text_right_font(draw, 1, panel.right() - 64.0f * scale, panel.y + 18.0f * scale, 28.0f * scale,
                    kMoney, money);

    // Close button.
    {
        const float s = 26.0f * scale;
        const ImVec2 p{panel.right() - 20.0f * scale - s, panel.y + 20.0f * scale};
        ImGui::SetCursorScreenPos(p);
        if (ImGui::InvisibleButton("##close", {s, s})) {
            actions.close_buy_menu = true;
        }
        const ImU32 c = ImGui::IsItemHovered() ? kText : kMuted;
        const float m = 7.0f * scale;
        draw->AddLine({p.x + m, p.y + m}, {p.x + s - m, p.y + s - m}, c, 2.0f * scale);
        draw->AddLine({p.x + s - m, p.y + m}, {p.x + m, p.y + s - m}, c, 2.0f * scale);
    }

    const auto affordable = [&](int price) { return state.free_buy || state.money >= price; };
    const auto card = [&](const Rect& c, const char* id, const char* title, const char* sub,
                          int price, bool owned, bool enabled) {
        ImGui::SetCursorScreenPos(tl(c));
        const bool clicked = ImGui::InvisibleButton(id, {c.w, c.h});
        const bool hovered = ImGui::IsItemHovered() && enabled && !owned;
        ImU32 fill = IM_COL32(255, 255, 255, 10);
        if (owned) {
            fill = IM_COL32(136, 224, 136, 26);
        } else if (hovered) {
            fill = IM_COL32(255, 255, 255, 34);
        }
        draw->AddRectFilled(tl(c), br(c), fill, 6.0f * scale);
        draw->AddRect(tl(c), br(c),
                      hovered ? accent
                      : owned ? IM_COL32(136, 224, 136, 90)
                              : kBorder,
                      6.0f * scale, 0, (hovered ? 1.6f : 1.0f) * scale);
        const ImU32 text = enabled ? kText : IM_COL32(120, 126, 134, 200);
        textf_font(draw, 1, {c.x + 10.0f * scale, c.y + 7.0f * scale}, 15.0f * scale, text, "%s",
                   title);
        textf(draw, {c.x + 10.0f * scale, c.y + c.h - 20.0f * scale}, 11.0f * scale, kMuted, "%s",
              sub);
        char p[24];
        if (owned) {
            std::snprintf(p, sizeof(p), "OWNED");
        } else if (state.free_buy) {
            std::snprintf(p, sizeof(p), "FREE");
        } else {
            std::snprintf(p, sizeof(p), "$%d", price);
        }
        text_right(draw, c.right() - 10.0f * scale, c.y + c.h - 21.0f * scale, 13.0f * scale,
                   owned               ? kMoney
                   : affordable(price) ? kTeamT
                                       : kHealthLow,
                   p);
        return clicked && enabled && !owned;
    };

    // Columns: gear+pistols, SMGs, shotguns+heavy, rifles, snipers.
    struct Column {
        const char* title;
        WeaponCategory a;
        WeaponCategory b;
    };
    constexpr Column kColumns[5] = {
        {"PISTOLS", WeaponCategory::pistol, WeaponCategory::pistol},
        {"SMGS", WeaponCategory::smg, WeaponCategory::smg},
        {"SHOTGUNS / HEAVY", WeaponCategory::shotgun, WeaponCategory::heavy},
        {"RIFLES", WeaponCategory::rifle, WeaponCategory::rifle},
        {"SNIPERS", WeaponCategory::sniper, WeaponCategory::sniper},
    };
    const float card_h = 54.0f * scale;
    const float card_gap = 6.0f * scale;
    const auto catalog = weapon_catalog();
    for (int i = 0; i < 5; ++i) {
        const Rect col = buy_menu_column_rect(panel, i);
        textf_font(draw, 1, {col.x, col.y - 24.0f * scale}, 12.0f * scale, kMuted, "%s",
                   kColumns[i].title);
        draw->AddRectFilled({col.x, col.y - 6.0f * scale}, {col.right(), col.y - 5.0f * scale},
                            IM_COL32(255, 255, 255, 30));
        float y = col.y;
        for (std::size_t id = 0; id < catalog.size(); ++id) {
            const WeaponDef& def = catalog[id];
            if (def.category != kColumns[i].a && def.category != kColumns[i].b) {
                continue;
            }
            const auto wid = static_cast<WeaponId>(id);
            if (state.team != 0 && !weapon_available_to(wid, state.team)) {
                continue;
            }
            if (y + card_h > col.bottom()) {
                break;
            }
            const bool owned = state.loadout[static_cast<std::size_t>(def.slot)] == wid;
            char label[24];
            std::snprintf(label, sizeof(label), "##buy%zu", id);
            char sub[48];
            std::snprintf(sub, sizeof(sub), "%d / %d", def.magazine, def.reserve);
            if (card({col.x, y, col.w, card_h}, label, def.name.c_str(), sub, def.price, owned,
                     affordable(def.price))) {
                actions.buy_item = static_cast<int>(id);
            }
            y += card_h + card_gap;
        }
    }

    // Gear row in the footer.
    const Rect gear{panel.x + panel.w * 0.022f, panel.bottom() - panel.h * 0.09f + 4.0f * scale,
                    std::min(260.0f * scale, panel.w * 0.3f), panel.h * 0.09f - 14.0f * scale};
    if (card(gear, "##buy_armor", "Kevlar", "body only", kHudBodyArmorPrice, state.armor >= 100,
             affordable(kHudBodyArmorPrice))) {
        actions.buy_item = kHudBuyBodyArmor;
    }
    float gear_x = gear.right() + 8.0f * scale;
    const bool helmet_full = state.helmet && state.armor >= 100;
    const int helmet_price = state.helmet && state.armor < 100 ? kHudBodyArmorPrice
                             : !state.helmet && state.armor > 0 ? kHudHelmetUpgradePrice
                                                                : kHudKevlarHelmetPrice;
    {
        const Rect helm{gear_x, gear.y, gear.w * 0.7f, gear.h};
        if (card(helm, "##buy_helmet", "Kevlar + Helmet", "covers head", helmet_price, helmet_full,
                 affordable(helmet_price))) {
            actions.buy_item = kHudBuyKevlarHelmet;
        }
        gear_x = helm.right() + 8.0f * scale;
    }
    if (state.team == 2) {
        const Rect kit{gear_x, gear.y, gear.w * 0.62f, gear.h};
        if (card(kit, "##buy_kit", "Defuse Kit", "5s defuse", kHudDefuseKitPrice,
                 state.has_defuse_kit, affordable(kHudDefuseKitPrice))) {
            actions.buy_item = kHudBuyDefuseKit;
        }
        gear_x = kit.right() + 8.0f * scale;
    }
    {
        WeaponId zeus = kNoWeapon;
        for (std::size_t id = 0; id < catalog.size(); ++id) {
            if (catalog[id].id == "zeus") {
                zeus = static_cast<WeaponId>(id);
                break;
            }
        }
        if (zeus != kNoWeapon &&
            (state.team == 0 || weapon_available_to(zeus, state.team))) {
            const WeaponDef& def = weapon_def(zeus);
            const bool owned =
                state.loadout[static_cast<std::size_t>(WeaponSlot::equipment)] == zeus;
            const Rect charge{gear_x, gear.y, gear.w * 0.5f, gear.h};
            if (card(charge, "##buy_zeus", def.name.c_str(), "one charge", def.price, owned,
                     affordable(def.price))) {
                actions.buy_item = static_cast<int>(zeus);
            }
            gear_x = charge.right() + 8.0f * scale;
        }
    }
    if (state.buy_grenades) {
        int column = 0;
        for (std::size_t i = 0; i < static_cast<std::size_t>(GrenadeType::count); ++i) {
            const auto type = static_cast<GrenadeType>(i);
            if (!grenade_for_team(type, state.team)) {
                continue;
            }
            const Rect slot{gear_x + (8.0f * scale + gear.w * 0.62f) * static_cast<float>(column),
                            gear.y, gear.w * 0.62f, gear.h};
            ++column;
            char id[24];
            std::snprintf(id, sizeof(id), "##buy_nade_%u", static_cast<unsigned>(i));
            char sub[24];
            std::snprintf(sub, sizeof(sub), "%u / %u", state.grenades[i], kGrenadeLimit[i]);
            if (card(slot, id, grenade_name(type), sub, kGrenadePrice[i],
                     state.grenades[i] >= kGrenadeLimit[i], affordable(kGrenadePrice[i]))) {
                actions.buy_item = grenade_buy_code(type);
            }
        }
    }
    text_right(draw, panel.right() - 24.0f * scale, gear.y + gear.h * 0.5f - 7.0f * scale,
               12.0f * scale, kMuted, "Click to buy   |   B / Esc close");

    ImGui::End();
    ImGui::PopStyleVar();
    return actions;
}

} // namespace

HudActions draw_hud(const HudState& state) {
    HudActions actions;
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    if (display.x <= 1.0f || display.y <= 1.0f) {
        return actions;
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

    update_anim(state);
    if (state.flash > 0.0f) {
        // Drawn in the foreground list so the white-out also covers the HUD.
        const int alpha = static_cast<int>(std::pow(std::min(state.flash, 1.0f), 0.6f) * 255.0f);
        ImGui::GetForegroundDrawList()->AddRectFilled({0.0f, 0.0f}, display,
                                                      IM_COL32(255, 255, 255, alpha));
    }
    draw_feedback(draw, state, width, height, scale);
    const Rect radar = safe_rect(radar_rect(hud_width, hud_height));
    draw_radar(draw, state, radar, scale);
    if (state.practice) {
        draw_practice_stats(draw, state, radar, scale);
    } else {
        draw_top_center(draw, state, safe_rect(top_center_rect(hud_width, hud_height)), scale);
    }
    if (state.alive) {
        draw_health_armor(draw, state, safe_rect(health_rect(hud_width, hud_height)),
                          safe_rect(armor_rect(hud_width, hud_height)), scale);
        draw_ammo(draw, state, safe_rect(ammo_rect(hud_width, hud_height)), scale);
    } else {
        text_center(draw, width * 0.5f, height * 0.78f, 22.0f * scale, kMuted,
                    "YOU ARE DEAD  -  waiting for next round");
    }
    draw_kill_feed(draw, state, safe_rect(kill_feed_rect(hud_width, hud_height)), scale);

    if (state.show_scoreboard) {
        draw_scoreboard(draw, state, width, height, scale);
    }
    if (state.buy_menu_open) {
        actions = draw_buy_menu(state, width, height, scale);
    } else if (state.alive && state.scoped) {
        draw_scope(width, height);
    } else if (state.alive) {
        draw_crosshair(state, width, height);
    }
    return actions;
}

} // namespace ose::ui
