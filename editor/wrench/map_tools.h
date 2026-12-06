#pragma once

// Map editing helpers: object creation, picking, validation, template map.

#include "editor/wrench/assets.h"
#include "editor/wrench/brush_geometry.h"
#include "engine/renderer/icons.h"
#include "editor/wrench/theme.h"
#include "editor/wrench/toolbar.h"
#include "engine/renderer/material_layers.h"
#include "editor/wrench/compiler.h"
#include "editor/wrench/document.h"
#include "editor/wrench/hub.h"
#include "editor/wrench/interop.h"
#include "editor/wrench/recent.h"
#include "engine/core/log.h"
#include "engine/input/input.h"
#include "engine/movement/movement.h"
#include "engine/platform/platform.h"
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

enum class Tool {
    select,
    brush,
    vertex,
    clip,
    terrorist_spawn,
    counter_spawn,
    bombsite_a,
    bombsite_b,
    buyzone,
    light,
    prop,
    bot_spawn,
};
[[nodiscard]] bool is_volume(editor::ObjectKind kind);
[[nodiscard]] bool is_point(editor::ObjectKind kind);
[[nodiscard]] const std::vector<std::string>& material_names();
[[nodiscard]] const char* face_direction(const Vec3& n);
[[nodiscard]] std::vector<Plane> brush_world_planes(const editor::MapObject& object);
[[nodiscard]] std::vector<Vec3> top_outline(const std::vector<Plane>& planes);
[[nodiscard]] editor::MapObject make_object(Tool tool, float x, float y);
[[nodiscard]] bool hit_test(const editor::MapObject& object, float x, float y);
void copy_text(char* buffer, std::size_t size, const std::string& value);
[[nodiscard]] std::vector<std::string> validate_map(const editor::WrenchMap& map);
[[nodiscard]] editor::WrenchMap make_blockout_template();

} // namespace ose::editor
