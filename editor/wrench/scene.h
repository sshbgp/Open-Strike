#pragma once

// Editor map -> renderer scene: picking rays, bounds, upload.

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

[[nodiscard]] bool ray_box_intersect(const Vec3& origin, const Vec3& direction, const Aabb& box,
                                     float& distance);
[[nodiscard]] Aabb object_bounds(const editor::MapObject& object);
[[nodiscard]] int pick_object(const editor::WrenchMap& map, const Vec3& origin,
                              const Vec3& direction,
                              const std::function<bool(const editor::MapObject&)>& filter = {});
[[nodiscard]] maps::RuntimeMap runtime_map_from_editor(const editor::WrenchMap& source);
void upload_editor_map(Renderer& renderer, const editor::WrenchMap& source);
void editor_map_bounds(const editor::WrenchMap& map, Vec3& center, float& radius);
[[nodiscard]] std::size_t editor_map_hash(const editor::WrenchMap& map);

} // namespace ose::editor
