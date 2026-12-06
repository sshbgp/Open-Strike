#include "editor/wrench/hub.h"

#include <imgui.h>

namespace ose::editor {

HubResult draw_project_hub(HubState& state, const RecentFiles& recent,
                           const std::string& current_map_path) {
    HubResult result;
    if (!state.open) {
        return result;
    }

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImVec2 center{viewport->WorkPos.x + viewport->WorkSize.x * 0.5f,
                        viewport->WorkPos.y + viewport->WorkSize.y * 0.5f};
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({760.0f, 600.0f}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowFocus();
    ImGui::SetNextWindowBgAlpha(1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {24.0f, 20.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
    ImGui::Begin("Wrench — Briscard Editor", &state.open,
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);

    ImGui::TextColored({0.55f, 0.82f, 1.0f, 1.0f}, "OPEN-STRIKE WRENCH");
    ImGui::SameLine();
    ImGui::TextDisabled("0.2");
    ImGui::TextWrapped("Create and edit maps, weapons and game-ready assets. "
                       "All project files use open formats and can be edited "
                       "externally in Blender, Krita, Photoshop, GIMP or Audacity.");
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    const float column_width = (ImGui::GetContentRegionAvail().x - 16.0f) * 0.5f;
    ImGui::BeginChild("##map_column", {column_width, 230.0f}, true);
    ImGui::TextColored({0.95f, 0.72f, 0.35f, 1.0f}, "MAPS");
    ImGui::TextWrapped("Block out a level, add entities, materials, lights and props.");
    ImGui::Spacing();
    if (ImGui::Button("Create Empty Map", {-1.0f, 0.0f})) {
        result.action = HubAction::new_empty_map;
    }
    if (ImGui::Button("Create Blockout Map", {-1.0f, 0.0f})) {
        result.action = HubAction::new_template_map;
    }
    if (ImGui::Button("Open Existing Map...", {-1.0f, 0.0f})) {
        result.action = HubAction::open_map;
    }
    if (!current_map_path.empty()) {
        ImGui::Spacing();
        ImGui::TextDisabled("Current: %s", current_map_path.c_str());
        if (ImGui::Button("Continue Editing", {-1.0f, 0.0f})) {
            result.action = HubAction::none;
            state.open = false;
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("##weapon_column", {0.0f, 230.0f}, true);
    ImGui::TextColored({0.70f, 0.90f, 0.55f, 1.0f}, "WEAPONS");
    ImGui::TextWrapped("Tune damage, recoil, accuracy and weapon presentation data.");
    ImGui::Spacing();
    if (ImGui::Button("Create Weapon", {-1.0f, 0.0f})) {
        result.action = HubAction::new_weapon;
    }
    if (ImGui::Button("Open Weapon...", {-1.0f, 0.0f})) {
        result.action = HubAction::open_weapon;
    }
    if (ImGui::Button("Import Asset...", {-1.0f, 0.0f})) {
        result.action = HubAction::import_asset;
    }
    ImGui::EndChild();

    ImGui::Spacing();
    ImGui::TextColored({0.75f, 0.80f, 0.88f, 1.0f}, "PROJECT & CONTENT");
    if (ImGui::Button("Open Assets Folder")) {
        result.action = HubAction::open_assets_folder;
    }
    ImGui::SameLine();
    if (ImGui::Button("Open Project Folder")) {
        result.action = HubAction::open_project_folder;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("glTF / GLB / PNG / WAV / JSON / .wmap / .osweapon");

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Text("Recent maps");
    if (recent.paths().empty()) {
        ImGui::TextDisabled("No recent maps yet.");
    } else {
        ImGui::BeginChild("##recent_maps", {0.0f, 110.0f}, false);
        for (const std::string& path : recent.paths()) {
            if (ImGui::Selectable(path.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick) &&
                ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                result.action = HubAction::open_map;
                result.path = path;
            }
        }
        ImGui::EndChild();
    }

    ImGui::Spacing();
    ImGui::Separator();
    if (ImGui::Button("Close Project Hub", {-1.0f, 0.0f}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        state.open = false;
    }
    ImGui::TextDisabled("Tip: double-click an asset in the Asset Browser to place or apply it. "
                        "Use Blender for models and any image editor for textures.");

    ImGui::End();
    ImGui::PopStyleVar(2);
    return result;
}

} // namespace ose::editor
