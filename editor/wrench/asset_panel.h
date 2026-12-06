#pragma once

// Assets panel: browser, filters, import.

#include "editor/wrench/assets.h"
#include "engine/renderer/renderer.h"

#include <imgui.h>

#include <functional>
#include <string>
#include <unordered_map>

namespace ose::editor {

enum class FileAction {
    none,
    open_map,
    save_map_as,
    open_weapon,
    save_weapon_as,
    import_asset,
};

// Asset browser state (owned by main()).
struct AssetPanelContext {
    Renderer& renderer;
    AssetDatabase& asset_database;
    std::unordered_map<std::string, Renderer::UiTextureHandle>& asset_thumbnails;
    std::string& selected_asset_path;
    char (&asset_filter)[128];
    int& asset_category_filter;
    bool& show_asset_browser;
    std::string& status;
    bool ui_locked;
    ImGuiWindowFlags kPanelFlags;
    std::function<void(FileAction)> begin_file_dialog;
    std::function<void(const AssetEntry&)> handle_asset;
    std::function<void(const std::string&)> inspect_model;
};

void draw_asset_panel(AssetPanelContext& ctx);

} // namespace ose::editor
