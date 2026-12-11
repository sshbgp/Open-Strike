#pragma once

// Inspector panel: selection properties, faces, map settings, outliner, layers.

#include "editor/wrench/document.h"

#include <imgui.h>

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace ose::editor {

// Editor state the inspector reads and edits (owned by main()).
struct InspectorContext {
    WrenchMap& map;
    int& selected;
    std::vector<int>& selection;
    float (&selection_offset)[3];
    char (&bulk_material)[128];
    char (&outliner_filter)[128];
    char (&new_layer_name)[64];
    char (&layer_rename)[64];
    std::string& active_layer;
    std::array<bool, kObjectKindCount>& kind_visible;
    bool& show_outliner;
    bool& dirty;
    bool& map_preview_dirty;
    bool& snap_enabled;
    float& snap_size;
    std::string& status;
    ImGuiIO& io;
    bool ui_locked;
    ImGuiWindowFlags kPanelFlags;
    std::function<void(const WrenchMap&, std::string)> push_undo_state;
    std::function<void(std::string)> push_undo;
    std::function<void()> delete_selected;
    std::function<void()> duplicate_selected;
    std::function<void()> validate_current;
    std::function<MapLayer*(const std::string&)> find_layer;
    std::function<bool(int)> is_selected;
    std::function<void(int, bool, bool)> toggle_selection;
    std::function<bool(const MapObject&)> object_locked;
    std::function<float(float)> snap_value;
};

void draw_inspector(InspectorContext& ctx);

} // namespace ose::editor
