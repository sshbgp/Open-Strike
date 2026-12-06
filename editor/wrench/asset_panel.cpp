// Assets panel: browser, filters, import.

#include "editor/wrench/asset_panel.h"
#include "editor/wrench/map_tools.h"
#include "editor/wrench/ui_widgets.h"

#include "editor/wrench/assets.h"
#include "editor/wrench/brush_geometry.h"
#include "editor/wrench/compiler.h"
#include "editor/wrench/document.h"
#include "editor/wrench/hub.h"
#include "editor/wrench/interop.h"
#include "editor/wrench/map_tools.h"
#include "editor/wrench/playtest.h"
#include "editor/wrench/recent.h"
#include "editor/wrench/scene.h"
#include "editor/wrench/theme.h"
#include "editor/wrench/toolbar.h"
#include "editor/wrench/ui_widgets.h"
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
#include <imgui_internal.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <functional>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_internal.h>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

namespace ose::editor {

void draw_asset_panel(AssetPanelContext& ctx) {
    auto& [renderer, asset_database, asset_thumbnails, selected_asset_path, asset_filter,
           asset_category_filter, show_asset_browser, status, ui_locked, kPanelFlags,
           begin_file_dialog, handle_asset, inspect_model] = ctx;
    if (show_asset_browser) {
        ImGui::Begin(ICON_IMAGE " Assets###Assets", &show_asset_browser, kPanelFlags);
        ImGui::BeginDisabled(ui_locked);
        if (ImGui::Button("Refresh")) {
            asset_database.refresh();
            status = "Asset index refreshed.";
        }
        ImGui::SameLine();
        if (ImGui::Button(ICON_IMPORT " Import Asset...")) {
            begin_file_dialog(FileAction::import_asset);
        }
        ImGui::SameLine();
        if (ImGui::Button("Open Assets Folder")) {
            std::string open_error;
            if (!editor::reveal_in_file_manager("assets", open_error)) {
                status = open_error;
            }
        }
        ImGui::SameLine();
        ImGui::Text("%d assets", static_cast<int>(asset_database.entries().size()));
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##asset_filter", "Filter assets...", asset_filter,
                                 sizeof(asset_filter));
        static constexpr const char* asset_categories[] = {
            "All assets", "Models", "Textures", "Materials", "Maps", "Weapons", "Prefabs", "Audio"};
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::Combo("##asset_category", &asset_category_filter, asset_categories,
                     static_cast<int>(std::size(asset_categories)));
        const auto category_matches = [&](const editor::AssetEntry& asset) {
            switch (asset_category_filter) {
            case 1:
                return asset.kind == editor::AssetKind::model;
            case 2:
                return asset.kind == editor::AssetKind::texture;
            case 3:
                return asset.kind == editor::AssetKind::material ||
                       asset.kind == editor::AssetKind::texture;
            case 4:
                return asset.kind == editor::AssetKind::map;
            case 5:
                return asset.kind == editor::AssetKind::weapon;
            case 6:
                return asset.kind == editor::AssetKind::prefab;
            case 7:
                return asset.kind == editor::AssetKind::audio;
            default:
                return asset.kind != editor::AssetKind::other;
            }
        };
        const auto texture_for_asset = [&](const editor::AssetEntry& asset) {
            if (asset.kind != editor::AssetKind::texture &&
                asset.kind != editor::AssetKind::material) {
                return Renderer::UiTextureHandle{0};
            }
            const auto existing = asset_thumbnails.find(asset.relative_path);
            if (existing != asset_thumbnails.end()) {
                return existing->second;
            }
            std::string texture_error;
            const Renderer::UiTextureHandle handle =
                renderer.create_ui_texture(asset.path.string(), texture_error);
            if (handle == 0) {
                log::warn("Asset thumbnail unavailable for {}: {}", asset.relative_path,
                          texture_error);
            }
            asset_thumbnails.emplace(asset.relative_path, handle);
            return handle;
        };
        if (!selected_asset_path.empty()) {
            const auto selected_asset =
                std::find_if(asset_database.entries().begin(), asset_database.entries().end(),
                             [&](const editor::AssetEntry& asset) {
                                 return asset.relative_path == selected_asset_path;
                             });
            if (selected_asset != asset_database.entries().end()) {
                const std::uint64_t texture_id =
                    renderer.ui_texture_id(texture_for_asset(*selected_asset));
                if (texture_id != 0) {
                    ImGui::Image(static_cast<ImTextureID>(texture_id), {96.0f, 96.0f});
                    ImGui::SameLine();
                }
                ImGui::BeginGroup();
                ImGui::TextUnformatted(selected_asset->relative_path.c_str());
                ImGui::TextDisabled("%s | %.1f KiB",
                                    editor::AssetDatabase::kind_name(selected_asset->kind),
                                    static_cast<double>(selected_asset->size) / 1024.0);
                ImGui::TextWrapped("Double-click to place/apply. Right-click for external "
                                   "editing actions.");
                ImGui::EndGroup();
                ImGui::Separator();
            }
        }
        ImGui::BeginChild("##asset_list", {0.0f, 0.0f}, true);
        const std::string filter = asset_filter;
        for (const editor::AssetEntry& asset : asset_database.entries()) {
            if (!category_matches(asset) ||
                (!filter.empty() && asset.relative_path.find(filter) == std::string::npos)) {
                continue;
            }
            const std::uint64_t texture_id = renderer.ui_texture_id(texture_for_asset(asset));
            if (texture_id != 0) {
                ImGui::Image(static_cast<ImTextureID>(texture_id), {40.0f, 40.0f});
                ImGui::SameLine();
            } else {
                // No thumbnail: a tile with the asset type's icon in its colour.
                namespace t = editor::theme;
                const auto [icon, color] = [&]() -> std::pair<const char*, ImU32> {
                    switch (asset.kind) {
                    case editor::AssetKind::model:
                        return {ICON_PROP, t::kind_prop};
                    case editor::AssetKind::texture:
                    case editor::AssetKind::material:
                        return {ICON_IMAGE, t::info};
                    case editor::AssetKind::map:
                        return {ICON_MAP, t::success};
                    case editor::AssetKind::weapon:
                        return {ICON_CROSSHAIR, t::kind_attacker};
                    case editor::AssetKind::prefab:
                        return {ICON_BLOCK, t::kind_bot};
                    case editor::AssetKind::audio:
                        return {ICON_INFO, t::warning};
                    case editor::AssetKind::other:
                        break;
                    }
                    return {ICON_FILE, t::text_muted};
                }();
                const ImVec2 tile = ImGui::GetCursorScreenPos();
                ImDrawList* tile_draw = ImGui::GetWindowDrawList();
                tile_draw->AddRectFilled(tile, {tile.x + 40.0f, tile.y + 40.0f}, t::bg2, t::radius);
                const ImVec2 icon_size = ImGui::CalcTextSize(icon);
                tile_draw->AddText(
                    {tile.x + (40.0f - icon_size.x) * 0.5f, tile.y + (40.0f - icon_size.y) * 0.5f},
                    color, icon);
                ImGui::Dummy({40.0f, 40.0f});
                ImGui::SameLine();
            }
            const double size_kb = static_cast<double>(asset.size) / 1024.0;
            const std::filesystem::path asset_path{asset.relative_path};
            const std::string label =
                std::format("{}\n{} · {:.1f} KiB · {}", asset_path.filename().string(),
                            editor::AssetDatabase::kind_name(asset.kind), size_kb,
                            asset_path.parent_path().string());
            const bool clicked =
                ImGui::Selectable(label.c_str(), asset.relative_path == selected_asset_path,
                                  ImGuiSelectableFlags_AllowDoubleClick, {0.0f, 40.0f});
            if (clicked) {
                selected_asset_path = asset.relative_path;
            }
            if (clicked && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                handle_asset(asset);
            }
            if (ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload("OS_ASSET_PATH", asset.relative_path.c_str(),
                                          asset.relative_path.size() + 1);
                ImGui::TextUnformatted(asset.relative_path.c_str());
                ImGui::EndDragDropSource();
            }
            if (ImGui::BeginPopupContextItem()) {
                if (ImGui::MenuItem("Place / Apply")) {
                    handle_asset(asset);
                }
                if (ImGui::MenuItem("Open in default application")) {
                    std::string open_error;
                    if (!editor::open_external(std::filesystem::absolute(asset.path).string(),
                                               editor::ExternalTool::default_application,
                                               open_error)) {
                        status = open_error;
                    }
                }
                if (asset.kind == editor::AssetKind::model && ImGui::MenuItem("Inspect Model")) {
                    inspect_model(asset.relative_path);
                }
                if (asset.kind == editor::AssetKind::model && ImGui::MenuItem("Open in Blender")) {
                    std::string open_error;
                    if (!editor::open_external(std::filesystem::absolute(asset.path).string(),
                                               editor::ExternalTool::blender, open_error)) {
                        status = open_error;
                    }
                }
                if (ImGui::MenuItem("Reveal in Explorer")) {
                    std::string open_error;
                    if (!editor::reveal_in_file_manager(
                            std::filesystem::absolute(asset.path).string(), open_error)) {
                        status = open_error;
                    }
                }
                ImGui::EndPopup();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s\nDouble-click to place/apply; right-click for actions",
                                  asset.path.generic_string().c_str());
            }
        }
        ImGui::EndChild();
        ImGui::EndDisabled();
        ImGui::End();
    }
}

} // namespace ose::editor
