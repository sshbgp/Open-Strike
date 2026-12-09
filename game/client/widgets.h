#pragma once

// Settings/console ImGui widgets shared by the client screens.

#include "engine/console/console.h"
#include "engine/renderer/renderer.h"
#include "engine/weapons/combat.h"
#include "game/maps/map_geometry.h"
#include "game/maps/skinned_gltf.h"

#include <glm/glm.hpp>
#include <imgui.h>

#include <array>
#include <string>
#include <string_view>

namespace ose::client {

[[nodiscard]] ImVec4 console_color(ConsoleColor color);
void push_console_style();
void pop_console_style();
inline const ImVec4 kCs2SelectedNavColor{238.0f / 255.0f, 174.0f / 255.0f, 76.0f / 255.0f, 1.0f};
inline const ImVec4 kCs2MutedTextColor{0.62f, 0.66f, 0.70f, 1.0f};
bool primary_button(const char* label, const ImVec2& size);
void settings_icon(int kind, const ImVec2& center, float size, ImU32 color);
bool settings_toggle(const char* id, bool value);
bool settings_category_button(int category, const char* label, bool selected);
void draw_crosshair_preview(ImDrawList* draw, const ImVec2& center, float scale, int style,
                            float length, float gap, float thickness, bool t_style, bool dot,
                            bool outline, ImU32 color, ImU32 outline_color);

} // namespace ose::client
