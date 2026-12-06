#include "game/ui/front_end.h"

#include "engine/renderer/icons.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace ose::ui::fe {
namespace {

[[nodiscard]] ImU32 with_alpha(ImU32 color, float alpha) {
    const int a = static_cast<int>(std::clamp(alpha, 0.0f, 1.0f) *
                                   static_cast<float>((color >> IM_COL32_A_SHIFT) & 0xFF));
    return (color & ~IM_COL32_A_MASK) | (static_cast<ImU32>(a) << IM_COL32_A_SHIFT);
}

[[nodiscard]] ImU32 mix(ImU32 a, ImU32 b, float t) {
    const ImVec4 ca = ImGui::ColorConvertU32ToFloat4(a);
    const ImVec4 cb = ImGui::ColorConvertU32ToFloat4(b);
    return ImGui::ColorConvertFloat4ToU32({ca.x + (cb.x - ca.x) * t, ca.y + (cb.y - ca.y) * t,
                                           ca.z + (cb.z - ca.z) * t, ca.w + (cb.w - ca.w) * t});
}

[[nodiscard]] float dt() {
    return std::min(ImGui::GetIO().DeltaTime, 0.05f);
}

// Per-widget animation value persisted in ImGui storage.
[[nodiscard]] float& anim(const char* key, int slot = 0) {
    ImGui::PushID(slot);
    const ImGuiID id = ImGui::GetID(key);
    ImGui::PopID();
    return *ImGui::GetStateStorage()->GetFloatRef(id, 0.0f);
}

} // namespace

ImFont* font(int index) {
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    if (index >= 0 && index < atlas->Fonts.Size) {
        return atlas->Fonts[index];
    }
    return ImGui::GetFont();
}

float ease_out(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
}

float approach(float current, float target, float speed, float delta) {
    return target + (current - target) * std::exp(-speed * delta);
}

float text_width(int font_index, float size, const char* value) {
    return font(font_index)->CalcTextSizeA(size, 10000.0f, 0.0f, value).x;
}

void text(ImDrawList* draw, int font_index, float size, ImVec2 pos, ImU32 color,
          const char* value) {
    draw->AddText(font(font_index), size, {pos.x + 1.0f, pos.y + 1.0f},
                  with_alpha(IM_COL32(0, 0, 0, 160), ((color >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f),
                  value);
    draw->AddText(font(font_index), size, pos, color, value);
}

void text_centered(ImDrawList* draw, int font_index, float size, ImVec2 center, ImU32 color,
                   const char* value) {
    const ImVec2 extent = font(font_index)->CalcTextSizeA(size, 10000.0f, 0.0f, value);
    text(draw, font_index, size, {center.x - extent.x * 0.5f, center.y - extent.y * 0.5f}, color,
         value);
}

void glass(ImDrawList* draw, ImVec2 min, ImVec2 max, float rounding, ImU32 fill) {
    draw->AddRectFilled(min, max, fill, rounding);
    // Top sheen + hairline border: reads as frosted glass over the blurred scene.
    const float sheen_h = std::min(42.0f, (max.y - min.y) * 0.5f);
    draw->AddRectFilledMultiColor({min.x + rounding * 0.3f, min.y + 1.0f},
                                  {max.x - rounding * 0.3f, min.y + sheen_h},
                                  IM_COL32(255, 255, 255, 14), IM_COL32(255, 255, 255, 14),
                                  IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 0));
    draw->AddRect(min, max, kHairline, rounding, 0, 1.0f);
}

void backdrop(ImDrawList* draw, ImVec2 size, float /*time*/, float strength) {
    // Plain dim over the blurred scene.
    draw->AddRectFilled({0.0f, 0.0f}, size,
                        with_alpha(IM_COL32(4, 6, 8, 170), std::clamp(strength, 0.0f, 1.0f)));
}

float side_nav_width() {
    return std::clamp(ImGui::GetIO().DisplaySize.x * 0.19f, 240.0f, 300.0f);
}

NavResult side_nav(std::span<const NavItem> items, int selected, bool settings_active,
                   const char* profile_name) {
    NavResult result;
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float delta = dt();
    const float width = side_nav_width();
    constexpr float kRow = 48.0f;
    constexpr float kPad = 28.0f;

    // Solid panel with a soft edge into the scene.
    draw->AddRectFilled({0.0f, 0.0f}, {width, display.y}, IM_COL32(9, 11, 14, 242));
    draw->AddRectFilledMultiColor({width, 0.0f}, {width + 48.0f, display.y},
                                  IM_COL32(9, 11, 14, 140), IM_COL32(9, 11, 14, 0),
                                  IM_COL32(9, 11, 14, 0), IM_COL32(9, 11, 14, 140));
    draw->AddLine({width, 0.0f}, {width, display.y}, kHairline);

    // Wordmark.
    text(draw, 1, 30.0f, {kPad, 36.0f}, kText, "OPEN");
    text(draw, 1, 30.0f, {kPad + text_width(1, 30.0f, "OPEN") + 2.0f, 36.0f}, kAccent, "STRIKE");
    text(draw, 0, 12.0f, {kPad, 72.0f}, kMuted, "TACTICAL SHOOTER  ·  ALPHA");

    const auto row = [&](const char* id, const NavItem& item, float y, bool active, ImU32 hot) {
        ImGui::SetCursorScreenPos({0.0f, y});
        const bool clicked = ImGui::InvisibleButton(id, {width, kRow});
        float& hover = anim(id);
        hover = approach(hover, ImGui::IsItemHovered() ? 1.0f : 0.0f, 16.0f, delta);
        float& on = anim(id, 1);
        on = approach(on, active ? 1.0f : 0.0f, 14.0f, delta);
        const ImVec2 min{12.0f, y + 4.0f};
        const ImVec2 max{width - 12.0f, y + kRow - 4.0f};
        if (hover > 0.01f || on > 0.01f) {
            draw->AddRectFilled(
                min, max,
                mix(with_alpha(IM_COL32(255, 255, 255, 12), hover), with_alpha(kAccent, 0.14f), on),
                6.0f);
        }
        if (on > 0.01f) {
            const float h = (kRow - 20.0f) * ease_out(on);
            draw->AddRectFilled({12.0f, y + kRow * 0.5f - h * 0.5f},
                                {15.0f, y + kRow * 0.5f + h * 0.5f}, kAccent, 2.0f);
        }
        // Hover nudges the label right; active rows are white with an amber icon.
        const float nudge = 4.0f * ease_out(hover);
        const ImU32 label = active ? kText : mix(kMuted, hot, hover);
        text(draw, 0, 20.0f, {kPad + nudge, y + (kRow - 20.0f) * 0.5f}, active ? kAccent : label,
             item.icon);
        text(draw, 1, 17.0f, {kPad + 34.0f + nudge, y + (kRow - 17.0f) * 0.5f}, label, item.label);
        return clicked;
    };

    float y = 128.0f;
    for (std::size_t i = 0; i < items.size(); ++i) {
        char id[32];
        std::snprintf(id, sizeof(id), "##side_nav_%zu", i);
        if (row(id, items[i], y, static_cast<int>(i) == selected && !settings_active, kText)) {
            result.clicked = static_cast<int>(i);
        }
        y += kRow;
    }

    // Bottom group: settings, quit, profile.
    float bottom = display.y - 28.0f - kRow * 2.0f - 44.0f;
    draw->AddLine({kPad, bottom - 12.0f}, {width - kPad, bottom - 12.0f}, kHairline);
    result.settings =
        row("##side_settings", NavItem{ICON_SETTINGS, "SETTINGS"}, bottom, settings_active, kText);
    result.quit = row("##side_quit", NavItem{ICON_POWER, "QUIT"}, bottom + kRow, false, kDanger);
    if (profile_name != nullptr) {
        const float py = display.y - 52.0f;
        draw->AddCircleFilled({kPad + 12.0f, py + 12.0f}, 13.0f, with_alpha(kAccent, 0.22f));
        text_centered(draw, 1, 14.0f, {kPad + 12.0f, py + 12.0f}, kAccent, ICON_USER);
        text(draw, 1, 14.0f, {kPad + 34.0f, py + 4.0f}, kText, profile_name);
    }
    return result;
}

bool mode_card(const char* id, const ModeCard& card, ImVec2 size, bool selected, int anim_slot) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float delta = dt();
    const ImVec2 slot = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(id, size) && card.enabled;
    const bool hovered = ImGui::IsItemHovered() && card.enabled;
    float& hover = anim("##card_hover", anim_slot);
    hover = approach(hover, hovered ? 1.0f : 0.0f, 14.0f, delta);
    float& pick = anim("##card_pick", anim_slot);
    pick = approach(pick, selected ? 1.0f : 0.0f, 12.0f, delta);
    // Hover lifts the card a few pixels; the hit box stays put so it never flickers.
    const float lift = 6.0f * ease_out(hover);
    const ImVec2 min{slot.x, slot.y - lift};
    const ImVec2 max{min.x + size.x, min.y + size.y};
    const float alpha = card.enabled ? 1.0f : 0.45f;
    if (hover > 0.01f) {
        draw->AddRectFilled({min.x + 4.0f, min.y + 10.0f}, {max.x + 4.0f, max.y + 10.0f},
                            IM_COL32(0, 0, 0, static_cast<int>(70 * hover)), 6.0f);
    }
    draw->AddRectFilled(
        min, max,
        with_alpha(mix(IM_COL32(12, 14, 17, 225), IM_COL32(24, 27, 31, 235), hover), alpha), 3.0f);
    // Mode colour washes up from the bottom as the card is hovered or picked.
    const float wash = std::max(hover * 0.6f, pick);
    draw->AddRectFilledMultiColor({min.x, min.y + size.y * 0.45f}, max, IM_COL32(0, 0, 0, 0),
                                  IM_COL32(0, 0, 0, 0),
                                  with_alpha(card.accent, 0.16f * wash * alpha),
                                  with_alpha(card.accent, 0.16f * wash * alpha));
    draw->AddRect(min, max, mix(kHairline, IM_COL32(255, 255, 255, 60), std::max(hover, pick)),
                  3.0f);
    if (pick > 0.01f) {
        const float w = size.x * ease_out(pick);
        draw->AddRectFilled(min, {min.x + w, min.y + 3.0f}, kAccent, 3.0f,
                            ImDrawFlags_RoundCornersTop);
    }
    if (card.glyph != nullptr) {
        const float icon_size = 56.0f + 6.0f * hover;
        text_centered(draw, 0, icon_size, {(min.x + max.x) * 0.5f, min.y + size.y * 0.40f},
                      with_alpha(card.accent, (0.55f + 0.45f * std::max(hover, pick)) * alpha),
                      card.glyph);
    }
    text(draw, 0, 12.0f, {min.x + 18.0f, min.y + 20.0f}, with_alpha(kMuted, alpha), card.tag);
    text(draw, 1, 24.0f, {min.x + 18.0f, max.y - 64.0f}, with_alpha(kText, alpha), card.title);
    draw->PushClipRect(min, {max.x - 12.0f, max.y}, true);
    text(draw, 0, 13.0f, {min.x + 18.0f, max.y - 34.0f}, with_alpha(kMuted, alpha), card.subtitle);
    draw->PopClipRect();
    return clicked;
}

bool button(const char* label, ImVec2 size, ButtonStyle style, int anim_slot) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float delta = dt();
    if (size.x <= 0.0f) {
        size.x = ImGui::GetContentRegionAvail().x;
    }
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(label, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool held = ImGui::IsItemActive();
    float& hover = anim(label, anim_slot);
    hover = approach(hover, hovered ? 1.0f : 0.0f, 14.0f, delta);
    const ImVec2 max{min.x + size.x, min.y + size.y};
    const float round = size.y * 0.5f;
    const char* visible = label;
    if (const char* hash = std::strstr(label, "##"); hash != nullptr) {
        static char buffer[128];
        const std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(hash - label), 127);
        std::memcpy(buffer, label, n);
        buffer[n] = 0;
        visible = buffer;
    }
    const ImU32 edge = style == ButtonStyle::danger ? kDanger : kAccent;
    if (style == ButtonStyle::primary) {
        const ImU32 fill = mix(kAccent, IM_COL32(255, 255, 255, 255), hover * 0.12f);
        draw->AddRectFilled(min, max, held ? mix(fill, IM_COL32(0, 0, 0, 255), 0.15f) : fill, 3.0f);
        text_centered(draw, 1, std::min(18.0f, size.y * 0.38f),
                      {(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f}, IM_COL32(8, 12, 12, 255),
                      visible);
    } else {
        draw->AddRectFilled(
            min, max, mix(IM_COL32(255, 255, 255, 8), IM_COL32(255, 255, 255, 20), hover), 3.0f);
        draw->AddRect(min, max, mix(kHairline, with_alpha(edge, 0.6f), hover), 3.0f);
        text_centered(draw, 1, std::min(17.0f, size.y * 0.36f),
                      {(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f},
                      style == ButtonStyle::danger ? mix(kText, kDanger, hover) : kText, visible);
    }
    (void)round;
    return clicked;
}

int chips(const char* id, std::span<const char* const> labels, int selected) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImGui::PushID(id);
    const float delta = dt();
    for (std::size_t i = 0; i < labels.size(); ++i) {
        if (i > 0) {
            ImGui::SameLine(0.0f, 8.0f);
        }
        const float w = text_width(1, 14.0f, labels[i]) + 30.0f;
        const ImVec2 min = ImGui::GetCursorScreenPos();
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::InvisibleButton("##chip", {w, 32.0f})) {
            selected = static_cast<int>(i);
        }
        float& hover = anim("##chip_hover", static_cast<int>(i));
        hover = approach(hover, ImGui::IsItemHovered() ? 1.0f : 0.0f, 14.0f, delta);
        ImGui::PopID();
        const bool active = static_cast<int>(i) == selected;
        const ImVec2 max{min.x + w, min.y + 32.0f};
        draw->AddRectFilled(
            min, max,
            active ? IM_COL32(64, 226, 196, 52)
                   : mix(IM_COL32(255, 255, 255, 10), IM_COL32(255, 255, 255, 24), hover),
            3.0f);
        draw->AddRect(min, max, active ? kAccent : kHairline, 3.0f, 0, 1.0f);
        text_centered(draw, 1, 14.0f, {(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f},
                      active ? kAccent : mix(kMuted, kText, hover), labels[i]);
    }
    ImGui::PopID();
    return selected;
}

PauseAction pause_menu(const char* mode_label, const char* map_label, float appear) {
    PauseAction action = PauseAction::none;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float t = ease_out(appear);
    ImGui::SetNextWindowPos({0.0f, 0.0f});
    ImGui::SetNextWindowSize(display);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.0f, 0.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##pause_menu", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    backdrop(draw, display, static_cast<float>(ImGui::GetTime()), 0.75f * t);

    const float column_w = 420.0f;
    const float x = display.x * 0.11f - (1.0f - t) * 60.0f;
    float y = display.y * 0.30f;
    text(draw, 0, 15.0f, {x, y}, IM_COL32(64, 226, 196, static_cast<int>(255 * t)), mode_label);
    text(draw, 0, 15.0f, {x + text_width(0, 15.0f, mode_label) + 14.0f, y},
         IM_COL32(160, 170, 182, static_cast<int>(255 * t)), map_label);
    y += 26.0f;
    text(draw, 1, 40.0f, {x, y}, IM_COL32(240, 244, 248, static_cast<int>(255 * t)), "PAUSED");
    y += 70.0f;
    draw->AddRectFilled({x, y - 14.0f}, {x + 64.0f, y - 11.0f}, kAccent, 2.0f);

    struct Entry {
        const char* label;
        PauseAction action;
        ButtonStyle style;
    };
    constexpr Entry entries[] = {
        {"RESUME", PauseAction::resume, ButtonStyle::primary},
        {"SETTINGS", PauseAction::settings, ButtonStyle::ghost},
        {"LEAVE TO MAIN MENU", PauseAction::leave, ButtonStyle::ghost},
        {"QUIT TO DESKTOP", PauseAction::quit, ButtonStyle::danger},
    };
    int index = 0;
    for (const Entry& entry : entries) {
        const float stagger = ease_out(std::clamp(appear * 1.8f - index * 0.15f, 0.0f, 1.0f));
        ImGui::SetCursorScreenPos({x - (1.0f - stagger) * 40.0f, y});
        if (button(entry.label, {column_w, 44.0f}, entry.style, 40 + index)) {
            action = entry.action;
        }
        y += 52.0f;
        ++index;
    }
    text(draw, 0, 13.0f, {x, y + 10.0f}, kMuted, "ESC  resume      ~  console");
    ImGui::End();
    ImGui::PopStyleVar(2);
    return action;
}

} // namespace ose::ui::fe
