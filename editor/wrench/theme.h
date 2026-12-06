#pragma once

// Wrench design tokens: one place for every colour and spacing value the editor uses.
// Design notes (docs/wrench.md, "Interface design"):
// - Neutral graphite greys, so textures and lighting in the viewport read true.
//   Depth comes from small lightness steps (bg0 darkest -> bg4), not from borders: windows
//   have none (2026-12 refresh: calmer, more space, softer corners, like the game menu).
// - One accent (blue) for "interactive / focused". Orange is reserved for *selected
//   objects* in the viewports (Unreal/Blender convention), so it never means anything else.
// - Status colours are fixed: green ok, amber warning, red error, blue info.
// - Axis colours X red, Y green, Z blue, as in every DCC tool.
// - Text contrast on bg1: primary ~13:1, muted ~6:1 (WCAG AA needs 4.5:1).

#include <imgui.h>

#include <cstdint>

namespace ose::editor::theme {

[[nodiscard]] constexpr ImU32 rgb(std::uint32_t hex, std::uint8_t alpha = 255) {
    return IM_COL32((hex >> 16) & 0xFF, (hex >> 8) & 0xFF, hex & 0xFF, alpha);
}
[[nodiscard]] inline ImVec4 vec(ImU32 color) {
    return ImGui::ColorConvertU32ToFloat4(color);
}

// Surfaces (darkest to lightest).
inline constexpr ImU32 bg0 = rgb(0x0F1012);      // viewport canvas, app background
inline constexpr ImU32 bg1 = rgb(0x17181B);      // panels
inline constexpr ImU32 bg2 = rgb(0x212328);      // inputs, buttons
inline constexpr ImU32 bg3 = rgb(0x2A2D33);      // hover
inline constexpr ImU32 bg4 = rgb(0x34383F);      // pressed / active
inline constexpr ImU32 border = rgb(0x24262B);
inline constexpr ImU32 border_strong = rgb(0x45484E);

// Text.
inline constexpr ImU32 text = rgb(0xE3E5E8);
inline constexpr ImU32 text_muted = rgb(0x9DA1A8);
inline constexpr ImU32 text_disabled = rgb(0x5F636A);

// Interaction.
inline constexpr ImU32 accent = rgb(0x3D8BFD);
inline constexpr ImU32 accent_hover = rgb(0x5A9DFF);
inline constexpr ImU32 accent_soft = rgb(0x3D8BFD, 34);  // selected list rows, open headers
inline constexpr ImU32 selection = rgb(0xFF9F1A);         // selected objects in viewports

// Status.
inline constexpr ImU32 success = rgb(0x3FB950);
inline constexpr ImU32 warning = rgb(0xD29922);
inline constexpr ImU32 error = rgb(0xF85149);
inline constexpr ImU32 info = rgb(0x58A6FF);

// Axes.
inline constexpr ImU32 axis_x = rgb(0xE5484D);
inline constexpr ImU32 axis_y = rgb(0x46A758);
inline constexpr ImU32 axis_z = rgb(0x3E7BFA);

// 2D grid.
inline constexpr ImU32 grid_minor = rgb(0x222427);
inline constexpr ImU32 grid_major = rgb(0x30333A);

// Map object kinds (distinct hues, readable on bg0).
inline constexpr ImU32 kind_brush = rgb(0x8B9099, 140);
inline constexpr ImU32 kind_attacker = rgb(0xF07167);  // coral: kept apart from selection orange
inline constexpr ImU32 kind_defender = rgb(0x4C9AFF);
inline constexpr ImU32 kind_bombsite = rgb(0xE5484D, 100);
inline constexpr ImU32 kind_buyzone = rgb(0x46A758, 90);
inline constexpr ImU32 kind_light = rgb(0xF5D90A);
inline constexpr ImU32 kind_prop = rgb(0x12A594);
inline constexpr ImU32 kind_bot = rgb(0xA371F7);

// Spacing scale (4 px grid) and radii.
inline constexpr float space_xs = 4.0f;
inline constexpr float space_s = 8.0f;
inline constexpr float space_m = 12.0f;
inline constexpr float space_l = 16.0f;
inline constexpr float radius = 6.0f;

} // namespace ose::editor::theme
