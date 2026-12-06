#pragma once

// Wrench UI helpers: style, animated tool rows, toasts, kind colours.

#include "editor/wrench/assets.h"
#include "editor/wrench/brush_geometry.h"
#include "editor/wrench/compiler.h"
#include "editor/wrench/document.h"
#include "editor/wrench/hub.h"
#include "editor/wrench/interop.h"
#include "editor/wrench/recent.h"
#include "editor/wrench/theme.h"
#include "editor/wrench/toolbar.h"
#include "engine/core/log.h"
#include "engine/input/input.h"
#include "engine/movement/movement.h"
#include "engine/platform/platform.h"
#include "engine/renderer/icons.h"
#include "engine/renderer/material_layers.h"
#include "engine/renderer/renderer.h"
#include "engine/weapons/weapon_catalog.h"
#include "game/maps/bsp.h"
#include "game/maps/map_geometry.h"
#include "game/maps/wmap_loader.h"

#include <imgui.h>

#include <string>
#include <string_view>
#include <vector>

namespace ose::editor {

void configure_wrench_style();
float animate(ImGuiID id, float target, float speed = 14.0f);
[[nodiscard]] ImU32 with_alpha(ImU32 color, float alpha);
void panel_caption(const char* text);
bool tool_row(const char* icon, const char* label, const char* shortcut, bool active);
struct Toast {
    std::string text;
    const char* icon;
    ImU32 color;
    double born;
};

void draw_toasts(std::vector<Toast>& toasts, ImVec2 anchor);
Toast make_toast(const std::string& text);
bool danger_button(const char* label);
[[nodiscard]] const char* kind_icon(editor::ObjectKind kind);
bool section_header(const char* label, ImGuiTreeNodeFlags flags = 0);
[[nodiscard]] ImU32 kind_color(editor::ObjectKind kind, bool selected);
[[nodiscard]] const char* kind_label(editor::ObjectKind kind);

} // namespace ose::editor
