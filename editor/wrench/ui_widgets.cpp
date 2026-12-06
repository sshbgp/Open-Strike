#include "editor/wrench/ui_widgets.h"
#include "editor/wrench/map_tools.h"

#include "editor/wrench/assets.h"
#include "editor/wrench/brush_geometry.h"
#include "editor/wrench/theme.h"
#include "editor/wrench/toolbar.h"
#include "engine/renderer/icons.h"

#include "editor/wrench/compiler.h"
#include "editor/wrench/document.h"
#include "editor/wrench/hub.h"
#include "editor/wrench/interop.h"
#include "editor/wrench/recent.h"
#include "engine/core/log.h"
#include "engine/input/input.h"
#include "engine/movement/movement.h"
#include "engine/platform/platform.h"
#include "engine/renderer/material_layers.h"
#include "engine/renderer/renderer.h"
#include "engine/weapons/weapon_catalog.h"
#include "game/maps/bsp.h"
#include "game/maps/map_geometry.h"
#include "game/maps/wmap_loader.h"
#include <imgui_internal.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

namespace ose::editor {

void configure_wrench_style() {
    namespace t = editor::theme;
    ImGuiIO& io = ImGui::GetIO();
    // Inter: a typeface designed for dense screen UI (SIL OFL, assets/fonts/Inter-OFL.txt).
    std::error_code font_error;
    if (std::filesystem::exists("assets/fonts/Inter-Regular.ttf", font_error)) {
        // Lucide icons are merged into each text font so labels can mix text and icons.
        ImFontConfig icons;
        icons.MergeMode = true;
        icons.GlyphMinAdvanceX = 16.0f; // fixed-width icons keep labels aligned
        icons.GlyphOffset = {0.0f, 2.0f};
        const bool have_icons = std::filesystem::exists("assets/fonts/lucide.ttf", font_error);
        // Inter ships its own private-use glyphs; drop them so Lucide's icons win.
        static const ImWchar private_use[] = {0xE000, 0xF8FF, 0};
        ImFontConfig text;
        text.GlyphExcludeRanges = private_use;
        if (ImFont* font =
                io.Fonts->AddFontFromFileTTF("assets/fonts/Inter-Regular.ttf", 15.0f, &text)) {
            io.FontDefault = font;
            if (have_icons) {
                (void)io.Fonts->AddFontFromFileTTF("assets/fonts/lucide.ttf", 15.0f, &icons);
            }
        }
        if (io.Fonts->AddFontFromFileTTF("assets/fonts/Inter-SemiBold.ttf", 15.0f, &text) !=
                nullptr &&
            have_icons) {
            (void)io.Fonts->AddFontFromFileTTF("assets/fonts/lucide.ttf", 15.0f, &icons);
        }
    }

    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 10.0f;
    style.ChildRounding = t::radius;
    style.FrameRounding = t::radius;
    style.PopupRounding = t::radius;
    style.ScrollbarRounding = t::radius;
    style.GrabRounding = t::radius;
    style.TabRounding = t::radius;
    style.WindowBorderSize = 0.0f;
    style.ChildBorderSize = 0.0f;
    style.PopupBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.WindowPadding = {t::space_l, t::space_l};
    style.FramePadding = {10.0f, 7.0f};
    style.ItemSpacing = {10.0f, t::space_s};
    style.ItemInnerSpacing = {6.0f, 6.0f};
    style.IndentSpacing = t::space_l;
    style.ScrollbarSize = 10.0f;
    style.GrabMinSize = 10.0f;
    style.WindowTitleAlign = {0.0f, 0.5f};
    style.SeparatorTextBorderSize = 1.0f;
    style.SeparatorTextPadding = {0.0f, 4.0f};

    ImVec4* c = style.Colors;
    c[ImGuiCol_Text] = t::vec(t::text);
    c[ImGuiCol_TextDisabled] = t::vec(t::text_disabled);
    c[ImGuiCol_WindowBg] = t::vec(t::bg1);
    c[ImGuiCol_ChildBg] = t::vec(t::bg1);
    c[ImGuiCol_PopupBg] = t::vec(t::bg2);
    c[ImGuiCol_MenuBarBg] = t::vec(t::bg0);
    c[ImGuiCol_Border] = t::vec(t::border);
    c[ImGuiCol_BorderShadow] = {0, 0, 0, 0};
    c[ImGuiCol_FrameBg] = t::vec(t::bg2);
    c[ImGuiCol_FrameBgHovered] = t::vec(t::bg3);
    c[ImGuiCol_FrameBgActive] = t::vec(t::bg4);
    c[ImGuiCol_TitleBg] = t::vec(t::bg0);
    c[ImGuiCol_TitleBgActive] = t::vec(t::bg0);
    c[ImGuiCol_TitleBgCollapsed] = t::vec(t::bg0);
    c[ImGuiCol_ScrollbarBg] = {0, 0, 0, 0};
    c[ImGuiCol_ScrollbarGrab] = t::vec(t::bg4);
    c[ImGuiCol_ScrollbarGrabHovered] = t::vec(t::border_strong);
    c[ImGuiCol_ScrollbarGrabActive] = t::vec(t::text_disabled);
    c[ImGuiCol_CheckMark] = t::vec(t::accent);
    c[ImGuiCol_SliderGrab] = t::vec(t::accent);
    c[ImGuiCol_SliderGrabActive] = t::vec(t::accent_hover);
    c[ImGuiCol_Button] = t::vec(t::bg2);
    c[ImGuiCol_ButtonHovered] = t::vec(t::bg3);
    c[ImGuiCol_ButtonActive] = t::vec(t::bg4);
    c[ImGuiCol_Header] = t::vec(t::accent_soft);
    c[ImGuiCol_HeaderHovered] = t::vec(t::bg3);
    c[ImGuiCol_HeaderActive] = t::vec(t::bg4);
    c[ImGuiCol_Separator] = t::vec(t::border);
    c[ImGuiCol_SeparatorHovered] = t::vec(t::accent);
    c[ImGuiCol_SeparatorActive] = t::vec(t::accent_hover);
    c[ImGuiCol_ResizeGrip] = {0, 0, 0, 0};
    c[ImGuiCol_ResizeGripHovered] = t::vec(t::accent);
    c[ImGuiCol_ResizeGripActive] = t::vec(t::accent_hover);
    c[ImGuiCol_Tab] = t::vec(t::bg1);
    c[ImGuiCol_TabHovered] = t::vec(t::bg3);
    c[ImGuiCol_TabSelected] = t::vec(t::bg2);
    c[ImGuiCol_TabSelectedOverline] = t::vec(t::accent);
    c[ImGuiCol_TableHeaderBg] = t::vec(t::bg2);
    c[ImGuiCol_TableBorderStrong] = t::vec(t::border);
    c[ImGuiCol_TableBorderLight] = t::vec(t::border);
    c[ImGuiCol_TableRowBgAlt] = {1, 1, 1, 0.02f};
    c[ImGuiCol_TextSelectedBg] = t::vec(t::accent_soft);
    c[ImGuiCol_DragDropTarget] = t::vec(t::accent);
    c[ImGuiCol_NavCursor] = t::vec(t::accent);
    c[ImGuiCol_ModalWindowDimBg] = {0, 0, 0, 0.55f};
}

float animate(ImGuiID id, float target, float speed) {
    ImGuiStorage* storage = ImGui::GetStateStorage();
    float value = storage->GetFloat(id, target);
    value += (target - value) * std::min(1.0f, ImGui::GetIO().DeltaTime * speed);
    storage->SetFloat(id, value);
    return value;
}

[[nodiscard]] ImU32 with_alpha(ImU32 color, float alpha) {
    return (color & 0x00FFFFFFu) |
           (static_cast<ImU32>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f) << 24);
}

// Small muted section caption ("BRUSH", "ENTITY" ...).
void panel_caption(const char* text) {
    ImGui::Dummy({0.0f, 4.0f});
    ImGui::PushStyleColor(ImGuiCol_Text, editor::theme::vec(editor::theme::text_disabled));
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
}

// Tool palette row: icon, label, right-aligned shortcut, animated hover fill and accent bar.
bool tool_row(const char* icon, const char* label, const char* shortcut, bool active) {
    namespace t = editor::theme;
    ImGui::PushID(label);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float height = ImGui::GetFrameHeight();
    const bool clicked = ImGui::InvisibleButton("##tool", {width, height});
    const bool hovered = ImGui::IsItemHovered();
    const float hover = animate(ImGui::GetID("hover"), hovered ? 1.0f : 0.0f);
    const float on = animate(ImGui::GetID("active"), active ? 1.0f : 0.0f);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 end{pos.x + width, pos.y + height};
    if (hover > 0.01f) {
        draw->AddRectFilled(pos, end, with_alpha(t::bg3, hover), t::radius);
    }
    if (on > 0.01f) {
        draw->AddRectFilled(pos, end, with_alpha(t::accent, 0.2f * on), t::radius);
        draw->AddRectFilled({pos.x, pos.y + height * (0.5f - 0.32f * on)},
                            {pos.x + 3.0f, pos.y + height * (0.5f + 0.32f * on)}, t::accent, 2.0f);
    }
    const float text_y = pos.y + (height - ImGui::GetFontSize()) * 0.5f;
    draw->AddText({pos.x + 10.0f, text_y}, active ? t::accent_hover : t::text_muted, icon);
    draw->AddText({pos.x + 34.0f, text_y}, active ? t::text : t::rgb(0xC9CDD3), label);
    if (shortcut != nullptr) {
        const float w = ImGui::CalcTextSize(shortcut).x;
        draw->AddText({end.x - w - 8.0f, text_y}, t::text_disabled, shortcut);
    }
    if (hovered) {
        ImGui::SetTooltip("%s (%s)", label, shortcut != nullptr ? shortcut : "");
    }
    ImGui::PopID();
    return clicked;
}

// Transient notification ("toast") shown bottom-right; slides in and fades out.
void draw_toasts(std::vector<Toast>& toasts, ImVec2 anchor) {
    namespace t = editor::theme;
    constexpr double kLife = 4.0;
    const double now = ImGui::GetTime();
    std::erase_if(toasts, [&](const Toast& toast) { return now - toast.born > kLife; });
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    float y = anchor.y;
    for (auto it = toasts.rbegin(); it != toasts.rend(); ++it) {
        const float age = static_cast<float>(now - it->born);
        const float in = std::min(1.0f, age / 0.18f);
        const float out = std::clamp((static_cast<float>(kLife) - age) / 0.4f, 0.0f, 1.0f);
        const float alpha = std::min(in, out);
        const float ease = 1.0f - (1.0f - in) * (1.0f - in);
        const ImVec2 text_size = ImGui::CalcTextSize(it->text.c_str(), nullptr, false, 320.0f);
        const ImVec2 size{std::max(220.0f, text_size.x + 52.0f), text_size.y + 22.0f};
        const ImVec2 min{anchor.x - size.x + (1.0f - ease) * 40.0f, y - size.y};
        const ImVec2 max{min.x + size.x, y};
        draw->AddRectFilled({min.x + 2.0f, min.y + 4.0f}, {max.x + 2.0f, max.y + 4.0f},
                            with_alpha(IM_COL32(0, 0, 0, 255), alpha * 0.35f), 6.0f);
        draw->AddRectFilled(min, max, with_alpha(t::bg2, alpha), 6.0f);
        draw->AddRect(min, max, with_alpha(t::border_strong, alpha), 6.0f);
        draw->AddRectFilled(min, {min.x + 3.0f, max.y}, with_alpha(it->color, alpha), 2.0f);
        draw->AddText({min.x + 14.0f, min.y + 11.0f}, with_alpha(it->color, alpha), it->icon);
        draw->AddText(nullptr, 0.0f, {min.x + 38.0f, min.y + 11.0f}, with_alpha(t::text, alpha),
                      it->text.c_str(), nullptr, 320.0f);
        y = min.y - 8.0f;
    }
}

// Picks icon/colour from the message wording so the ~90 existing status messages need no changes.
Toast make_toast(const std::string& text) {
    namespace t = editor::theme;
    std::string lower = text;
    for (char& c : lower) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    const auto has = [&](const char* word) { return lower.find(word) != std::string::npos; };
    if (has("fail") || has("error") || has("could not") || has("cannot") || has("invalid")) {
        return {text, ICON_ERROR, t::error, ImGui::GetTime()};
    }
    if (has("warn") || has("missing") || has("issue")) {
        return {text, ICON_WARNING, t::warning, ImGui::GetTime()};
    }
    if (has("saved") || has("passed") || has("created") || has("compiled") || has("loaded")) {
        return {text, ICON_OK, t::success, ImGui::GetTime()};
    }
    return {text, ICON_INFO, t::info, ImGui::GetTime()};
}

// Destructive action: red text so it stands apart from neutral buttons.
bool danger_button(const char* label) {
    ImGui::PushStyleColor(ImGuiCol_Text, editor::theme::vec(editor::theme::error));
    const bool clicked = ImGui::Button(label);
    ImGui::PopStyleColor();
    return clicked;
}

[[nodiscard]] const char* kind_icon(editor::ObjectKind kind) {
    switch (kind) {
    case editor::ObjectKind::brush:
        return ICON_BLOCK;
    case editor::ObjectKind::terrorist_spawn:
        return ICON_ATTACKER;
    case editor::ObjectKind::counter_terrorist_spawn:
        return ICON_DEFENDER;
    case editor::ObjectKind::bombsite_a:
    case editor::ObjectKind::bombsite_b:
        return ICON_BOMBSITE;
    case editor::ObjectKind::buyzone:
        return ICON_BUYZONE;
    case editor::ObjectKind::light:
        return ICON_LIGHT;
    case editor::ObjectKind::prop_static:
        return ICON_PROP;
    case editor::ObjectKind::bot_spawn:
        return ICON_BOT;
    }
    return ICON_FILE;
}

// Panel section header: neutral surface, so blue stays reserved for selection/focus.
bool section_header(const char* label, ImGuiTreeNodeFlags flags) {
    namespace t = editor::theme;
    ImGui::PushStyleColor(ImGuiCol_Header, t::vec(t::bg2));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, t::vec(t::bg3));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, t::vec(t::bg4));
    const bool open = ImGui::CollapsingHeader(label, flags);
    ImGui::PopStyleColor(3);
    return open;
}

[[nodiscard]] ImU32 kind_color(editor::ObjectKind kind, bool selected) {
    namespace t = editor::theme;
    if (selected) {
        return t::rgb(0xFF9F1A, 110); // selection orange, translucent so the shape stays visible
    }
    switch (kind) {
    case editor::ObjectKind::brush:
        return t::kind_brush;
    case editor::ObjectKind::terrorist_spawn:
        return t::kind_attacker;
    case editor::ObjectKind::counter_terrorist_spawn:
        return t::kind_defender;
    case editor::ObjectKind::bombsite_a:
    case editor::ObjectKind::bombsite_b:
        return t::kind_bombsite;
    case editor::ObjectKind::buyzone:
        return t::kind_buyzone;
    case editor::ObjectKind::light:
        return t::kind_light;
    case editor::ObjectKind::prop_static:
        return t::kind_prop;
    case editor::ObjectKind::bot_spawn:
        return t::kind_bot;
    }
    return t::kind_brush;
}

[[nodiscard]] const char* kind_label(editor::ObjectKind kind) {
    switch (kind) {
    case editor::ObjectKind::brush:
        return "Brush";
    case editor::ObjectKind::terrorist_spawn:
        return "Attacker Spawn";
    case editor::ObjectKind::counter_terrorist_spawn:
        return "Defender Spawn";
    case editor::ObjectKind::bombsite_a:
        return "Bombsite A";
    case editor::ObjectKind::bombsite_b:
        return "Bombsite B";
    case editor::ObjectKind::buyzone:
        return "Buy Zone";
    case editor::ObjectKind::light:
        return "Light";
    case editor::ObjectKind::prop_static:
        return "Prop";
    case editor::ObjectKind::bot_spawn:
        return "Practice Bot";
    }
    return "?";
}

// Every material the renderer knows: built-ins plus every image in assets/materials/.
} // namespace ose::editor
