#pragma once

#include "editor/wrench/recent.h"

#include <string>

namespace ose::editor {

enum class HubAction {
    none,
    new_empty_map,
    new_template_map,
    open_map,
    new_weapon,
    open_weapon,
    import_asset,
    open_assets_folder,
    open_project_folder,
};

struct HubState {
    bool open = true;
};

struct HubResult {
    HubAction action = HubAction::none;
    std::string path;
};

[[nodiscard]] HubResult draw_project_hub(HubState& state, const RecentFiles& recent,
                                         const std::string& current_map_path);

} // namespace ose::editor
