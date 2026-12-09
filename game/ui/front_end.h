#pragma once

// Open-Strike UI primitives shared by the front end, settings, and pause menu.

#include <imgui.h>

#include <span>

namespace ose::ui::fe {

// Palette: graphite surfaces, warm signal amber, and restrained status colours.
inline constexpr ImU32 kAccent = IM_COL32(238, 174, 76, 255);
inline constexpr ImU32 kAccentSoft = IM_COL32(238, 174, 76, 34);
inline constexpr ImU32 kAmber = IM_COL32(255, 190, 96, 255);
inline constexpr ImU32 kDanger = IM_COL32(255, 92, 92, 255);
inline constexpr ImU32 kText = IM_COL32(240, 244, 248, 255);
inline constexpr ImU32 kMuted = IM_COL32(160, 170, 182, 255);
inline constexpr ImU32 kGlass = IM_COL32(14, 19, 26, 176);
inline constexpr ImU32 kGlassStrong = IM_COL32(10, 14, 20, 224);
inline constexpr ImU32 kHairline = IM_COL32(255, 255, 255, 26);
inline constexpr ImVec4 kAccentV4{238.0f / 255.0f, 174.0f / 255.0f, 76.0f / 255.0f, 1.0f};

[[nodiscard]] ImFont* font(int index); // 0 regular, 1 bold
[[nodiscard]] float ease_out(float t);
// Frame-rate independent exponential approach.
[[nodiscard]] float approach(float current, float target, float speed, float dt);

void glass(ImDrawList* draw, ImVec2 min, ImVec2 max, float rounding, ImU32 fill = kGlass);
void text(ImDrawList* draw, int font_index, float size, ImVec2 pos, ImU32 color, const char* value);
void text_centered(ImDrawList* draw, int font_index, float size, ImVec2 center, ImU32 color,
                   const char* value);
[[nodiscard]] float text_width(int font_index, float size, const char* value);

// Vignette + tint drawn over the (blurred) live scene behind menus.
void backdrop(ImDrawList* draw, ImVec2 size, float time, float strength);

struct NavResult {
    int clicked = -1;      // tab index
    bool settings = false; // gear icon
    bool quit = false;     // power icon
};
struct NavItem {
    const char* icon; // engine/renderer/icons.h
    const char* label;
};
// Left rail: wordmark, icon navigation, settings/quit, and local player profile.
// `selected` -1 = none highlighted.
NavResult side_nav(std::span<const NavItem> items, int selected, bool settings_active,
                   const char* profile_name);
[[nodiscard]] float side_nav_width();

struct ModeCard {
    const char* title;
    const char* subtitle;
    const char* tag;
    const char* glyph; // large icon (engine/renderer/icons.h)
    ImU32 accent;
    bool enabled = true;
};
// Selectable mode tile. Returns true when clicked.
bool mode_card(const char* id, const ModeCard& card, ImVec2 size, bool selected, int anim_slot);

enum class ButtonStyle { primary, ghost, danger };
bool button(const char* label, ImVec2 size, ButtonStyle style = ButtonStyle::ghost,
            int anim_slot = 0);

// Segmented chip selector (e.g. map list, difficulty). Returns the new selection.
int chips(const char* id, std::span<const char* const> labels, int selected);

enum class PauseAction { none, resume, settings, leave, quit };
// Full-screen in-game pause menu. `mode_label` / `map_label` show what is being played.
PauseAction pause_menu(const char* mode_label, const char* map_label, float appear);

} // namespace ose::ui::fe
