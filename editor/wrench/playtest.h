#pragma once

// Launching the compiled map in the game (local server + client).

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

[[nodiscard]] std::wstring widen(std::string_view text);
[[nodiscard]] bool start_process(const std::string& executable,
                                 const std::vector<std::string>& arguments, bool new_console,
                                 std::string& error);
[[nodiscard]] bool launch_playtest(const std::string& map_path, std::string& error);

} // namespace ose::editor
