// Weapon Maker window.

#include "editor/wrench/weapon_maker.h"
#include "editor/wrench/map_tools.h"
#include "editor/wrench/ui_widgets.h"

#include "editor/wrench/assets.h"
#include "editor/wrench/brush_geometry.h"
#include "engine/renderer/icons.h"
#include "editor/wrench/theme.h"
#include "editor/wrench/toolbar.h"
#include "editor/wrench/map_tools.h"
#include "editor/wrench/playtest.h"
#include "editor/wrench/scene.h"
#include "editor/wrench/ui_widgets.h"
#include <imgui_internal.h>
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
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_internal.h>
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
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

namespace ose::editor {

void draw_weapon_maker(WeaponMakerContext& ctx) {
    auto& [weapon, show_weapon_editor, status, kWeaponPath] = ctx;
    if (show_weapon_editor) {
        ImGui::SetNextWindowSize({440.0f, 560.0f}, ImGuiCond_FirstUseEver);
        ImGui::Begin("Weapon Maker", &show_weapon_editor, ImGuiWindowFlags_NoCollapse);
        char id_buffer[128];
        copy_text(id_buffer, sizeof(id_buffer), weapon.id);
        if (ImGui::InputText("Weapon id", id_buffer, sizeof(id_buffer))) {
            weapon.id = id_buffer;
        }
        ImGui::InputInt("Damage", &weapon.damage);
        ImGui::DragFloat("RPM", &weapon.rpm, 1.0f, 30.0f, 2000.0f);
        ImGui::InputInt("Magazine", &weapon.magazine);
        ImGui::InputInt("Reserve", &weapon.reserve);
        ImGui::DragFloat("Reload (s)", &weapon.reload_seconds, 0.05f, 0.1f, 10.0f);
        ImGui::DragFloat("Armor penetration", &weapon.armor_penetration, 0.01f, 0.0f, 1.0f);
        ImGui::DragFloat("First-shot spread", &weapon.first_shot_spread, 0.01f, 0.0f, 20.0f);
        ImGui::DragFloat("Spread per shot", &weapon.spread_per_shot, 0.01f, 0.0f, 20.0f);
        ImGui::DragFloat("Max spread", &weapon.max_spread, 0.01f, 0.0f, 30.0f);
        ImGui::DragFloat("Moving inaccuracy", &weapon.moving_inaccuracy, 0.01f, 0.0f, 30.0f);
        ImGui::DragFloat("Jumping inaccuracy", &weapon.jumping_inaccuracy, 0.01f, 0.0f, 40.0f);
        ImGui::DragFloat("Recoil recovery", &weapon.recoil_recovery_per_second, 0.1f, 0.0f,
                         60.0f);
        ImGui::DragFloat("Penetration power", &weapon.penetration_power, 0.01f, 0.0f, 2.0f);
        ImGui::InputInt("Pellets", &weapon.pellets);
        ImGui::SeparatorText("Presentation");
        char viewmodel_buffer[256];
        copy_text(viewmodel_buffer, sizeof(viewmodel_buffer), weapon.viewmodel);
        if (ImGui::InputText("Viewmodel", viewmodel_buffer, sizeof(viewmodel_buffer))) {
            weapon.viewmodel = viewmodel_buffer;
        }
        char skin_name_buffer[128];
        copy_text(skin_name_buffer, sizeof(skin_name_buffer), weapon.skin_name);
        if (ImGui::InputText("Skin Name", skin_name_buffer, sizeof(skin_name_buffer))) {
            weapon.skin_name = skin_name_buffer;
        }
        char skin_texture_buffer[256];
        copy_text(skin_texture_buffer, sizeof(skin_texture_buffer), weapon.skin_texture);
        if (ImGui::InputText("Skin Texture", skin_texture_buffer,
                             sizeof(skin_texture_buffer))) {
            weapon.skin_texture = skin_texture_buffer;
        }
        ImGui::Separator();
        ImGui::TextUnformatted("Hit multipliers");
        const char* hit_names[] = {"Head", "Chest", "Stomach", "Legs"};
        for (int i = 0; i < 4; ++i) {
            ImGui::DragFloat(hit_names[i], &weapon.hit_multipliers[static_cast<std::size_t>(i)],
                             0.01f, 0.0f, 10.0f);
        }
        ImGui::Separator();
        ImGui::TextUnformatted("Recoil pattern");
        int remove_index = -1;
        for (int i = 0; i < static_cast<int>(weapon.recoil_pattern.size()); ++i) {
            ImGui::PushID(i);
            ImGui::DragFloat("Yaw",
                             &weapon.recoil_pattern[static_cast<std::size_t>(i)].yaw_degrees,
                             0.01f, -20.0f, 20.0f);
            ImGui::SameLine();
            ImGui::DragFloat("Pitch",
                             &weapon.recoil_pattern[static_cast<std::size_t>(i)].pitch_degrees,
                             0.01f, -20.0f, 20.0f);
            ImGui::SameLine();
            if (ImGui::Button("Remove")) {
                remove_index = i;
            }
            ImGui::PopID();
        }
        if (remove_index >= 0) {
            weapon.recoil_pattern.erase(weapon.recoil_pattern.begin() + remove_index);
        }
        if (ImGui::Button("Add recoil sample")) {
            weapon.recoil_pattern.push_back(
                {0.0f, 0.1f + 0.05f * static_cast<float>(weapon.recoil_pattern.size())});
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear pattern")) {
            weapon.recoil_pattern.clear();
        }
        if (!weapon.recoil_pattern.empty()) {
            const ImVec2 plot_origin = ImGui::GetCursorScreenPos();
            const ImVec2 plot_size{360.0f, 110.0f};
            ImGui::InvisibleButton("##recoil_plot", plot_size);
            ImDrawList* plot = ImGui::GetWindowDrawList();
            plot->AddRectFilled(plot_origin,
                                {plot_origin.x + plot_size.x, plot_origin.y + plot_size.y},
                                editor::theme::bg0);
            plot->AddRect(plot_origin,
                          {plot_origin.x + plot_size.x, plot_origin.y + plot_size.y},
                          editor::theme::border_strong);
            const ImVec2 center{plot_origin.x + plot_size.x * 0.5f,
                                plot_origin.y + plot_size.y * 0.5f};
            plot->AddLine({center.x, plot_origin.y}, {center.x, plot_origin.y + plot_size.y},
                          editor::theme::grid_major);
            plot->AddLine({plot_origin.x, center.y}, {plot_origin.x + plot_size.x, center.y},
                          editor::theme::grid_major);
            ImVec2 previous = center;
            for (const RecoilSample& sample : weapon.recoil_pattern) {
                const ImVec2 point{center.x + sample.yaw_degrees * 8.0f,
                                   center.y + sample.pitch_degrees * 8.0f};
                plot->AddLine(previous, point, editor::theme::accent);
                plot->AddCircleFilled(point, 3.0f, editor::theme::accent);
                previous = point;
            }
        }
        ImGui::Separator();
        if (ImGui::Button("Save Weapon")) {
            std::string save_error;
            if (editor::save_weapon(kWeaponPath, weapon, save_error)) {
                status = std::string{"Saved "} + kWeaponPath;
            } else {
                status = "Weapon save failed: " + save_error;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Reload Weapon")) {
            std::string load_error;
            if (editor::load_weapon(kWeaponPath, weapon, load_error)) {
                status = std::string{"Loaded "} + kWeaponPath;
            } else {
                status = "Weapon load failed: " + load_error;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Reset to Rifle")) {
            weapon = make_default_rifle();
            status = "Weapon reset to default rifle.";
        }
        ImGui::End();
    }
}

} // namespace ose::editor
