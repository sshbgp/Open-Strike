// Inspector panel: selection properties, faces, map settings, outliner, layers.

#include "editor/wrench/inspector.h"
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

void draw_inspector(InspectorContext& ctx) {
    auto& [map, selected, selection, selection_offset, bulk_material, outliner_filter,
           new_layer_name, layer_rename, active_layer, kind_visible, show_outliner, dirty,
           map_preview_dirty, snap_enabled, snap_size, status, io, ui_locked, kPanelFlags,
           push_undo_state, push_undo_fn, delete_selected, duplicate_selected, validate_current,
           find_layer, is_selected, toggle_selection, object_locked, snap_value] = ctx;
    const auto push_undo = [&](std::string label = "Edit") { push_undo_fn(std::move(label)); };
    ImGui::Begin(ICON_SETTINGS " Inspector###Inspector", nullptr, kPanelFlags);
    ImGui::BeginDisabled(ui_locked);
    if (selection.size() > 1) {
        ImGui::Text("%d objects selected", static_cast<int>(selection.size()));
        ImGui::Separator();
        ImGui::DragFloat3("Nudge", selection_offset, 1.0f, -4096.0f, 4096.0f);
        if (ImGui::Button("Apply Nudge")) {
            push_undo();
            for (const int index : selection) {
                if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                    editor::MapObject& object = map.objects[static_cast<std::size_t>(index)];
                    object.x += selection_offset[0];
                    object.y += selection_offset[1];
                    object.z += selection_offset[2];
                }
            }
            status = "Nudged selection.";
        }
        ImGui::SameLine();
        if (ImGui::Button("Snap to Grid")) {
            push_undo();
            for (const int index : selection) {
                if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                    editor::MapObject& object = map.objects[static_cast<std::size_t>(index)];
                    object.x = snap_value(object.x);
                    object.y = snap_value(object.y);
                }
            }
            status = "Snapped selection to grid.";
        }
        ImGui::InputTextWithHint("##bulk_material", "Material for selected brushes...",
                                 bulk_material, sizeof(bulk_material));
        ImGui::SameLine();
        if (ImGui::Button("Apply Material") && bulk_material[0] != '\0') {
            push_undo();
            for (const int index : selection) {
                if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                    editor::MapObject& object = map.objects[static_cast<std::size_t>(index)];
                    if (is_volume(object.kind)) {
                        object.material = bulk_material;
                    }
                }
            }
            status = "Applied material to selected volumes.";
        }
        ImGui::Separator();
        if (ImGui::Button("Align X")) {
            push_undo();
            float sum = 0.0f;
            int count = 0;
            for (const int index : selection) {
                if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                    sum += map.objects[static_cast<std::size_t>(index)].x;
                    ++count;
                }
            }
            if (count > 0) {
                const float value = sum / static_cast<float>(count);
                for (const int index : selection) {
                    if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                        map.objects[static_cast<std::size_t>(index)].x = value;
                    }
                }
            }
            status = "Aligned selection on X.";
        }
        ImGui::SameLine();
        if (ImGui::Button("Align Y")) {
            push_undo();
            float sum = 0.0f;
            int count = 0;
            for (const int index : selection) {
                if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                    sum += map.objects[static_cast<std::size_t>(index)].y;
                    ++count;
                }
            }
            if (count > 0) {
                const float value = sum / static_cast<float>(count);
                for (const int index : selection) {
                    if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                        map.objects[static_cast<std::size_t>(index)].y = value;
                    }
                }
            }
            status = "Aligned selection on Y.";
        }
        ImGui::SameLine();
        if (ImGui::Button("Align Z")) {
            push_undo();
            float sum = 0.0f;
            int count = 0;
            for (const int index : selection) {
                if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                    sum += map.objects[static_cast<std::size_t>(index)].z;
                    ++count;
                }
            }
            if (count > 0) {
                const float value = sum / static_cast<float>(count);
                for (const int index : selection) {
                    if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                        map.objects[static_cast<std::size_t>(index)].z = value;
                    }
                }
            }
            status = "Aligned selection on Z.";
        }
        if (ImGui::Button("Distribute X")) {
            push_undo();
            std::vector<int> indices = selection;
            std::sort(indices.begin(), indices.end(), [&](int a, int b) {
                return map.objects[static_cast<std::size_t>(a)].x <
                       map.objects[static_cast<std::size_t>(b)].x;
            });
            if (indices.size() >= 3) {
                const float first = map.objects[static_cast<std::size_t>(indices.front())].x;
                const float last = map.objects[static_cast<std::size_t>(indices.back())].x;
                const float step = (last - first) / static_cast<float>(indices.size() - 1);
                for (std::size_t i = 0; i < indices.size(); ++i) {
                    map.objects[static_cast<std::size_t>(indices[i])].x =
                        first + step * static_cast<float>(i);
                }
            }
            status = "Distributed selection on X.";
        }
        ImGui::SameLine();
        if (ImGui::Button("Distribute Y")) {
            push_undo();
            std::vector<int> indices = selection;
            std::sort(indices.begin(), indices.end(), [&](int a, int b) {
                return map.objects[static_cast<std::size_t>(a)].y <
                       map.objects[static_cast<std::size_t>(b)].y;
            });
            if (indices.size() >= 3) {
                const float first = map.objects[static_cast<std::size_t>(indices.front())].y;
                const float last = map.objects[static_cast<std::size_t>(indices.back())].y;
                const float step = (last - first) / static_cast<float>(indices.size() - 1);
                for (std::size_t i = 0; i < indices.size(); ++i) {
                    map.objects[static_cast<std::size_t>(indices[i])].y =
                        first + step * static_cast<float>(i);
                }
            }
            status = "Distributed selection on Y.";
        }
        ImGui::Separator();
        if (ImGui::Button("Duplicate Selected")) {
            duplicate_selected();
        }
        ImGui::SameLine();
        if (danger_button(ICON_DELETE " Delete Selected")) {
            delete_selected();
        }
    } else if (selected >= 0 && selected < static_cast<int>(map.objects.size())) {
        editor::MapObject& object = map.objects[static_cast<std::size_t>(selected)];
        const editor::WrenchMap inspector_start = map;
        bool inspector_undo_pushed = false;
        const auto push_inspector_undo = [&](const char* label) {
            if (!inspector_undo_pushed) {
                push_undo_state(inspector_start, label);
                inspector_undo_pushed = true;
            }
        };
        const auto after_item = [&](const char* label) {
            if (ImGui::IsItemActivated()) {
                push_inspector_undo(label);
            }
        };
        {
            // Header card: type icon in the type's colour, bold type name, muted id.
            const ImU32 kind_rgb = kind_color(object.kind, false) | IM_COL32_A_MASK;
            ImGui::TextColored(editor::theme::vec(kind_rgb), "%s", kind_icon(object.kind));
            ImGui::SameLine();
            const bool bold = ImGui::GetIO().Fonts->Fonts.Size > 1;
            if (bold) {
                ImGui::PushFont(ImGui::GetIO().Fonts->Fonts[1], 0.0f);
            }
            ImGui::TextUnformatted(kind_label(object.kind));
            if (bold) {
                ImGui::PopFont();
            }
            ImGui::SameLine();
            ImGui::TextDisabled("%s", object.id.c_str());
        }
        ImGui::Separator();
        char name_buffer[128];
        copy_text(name_buffer, sizeof(name_buffer), object.name);
        if (ImGui::InputText("Name", name_buffer, sizeof(name_buffer))) {
            object.name = name_buffer;
            dirty = true;
        }
        after_item("Edit name");
        const editor::MapLayer* current_layer = find_layer(object.layer);
        const char* layer_name = current_layer != nullptr ? current_layer->name.c_str() : "Default";
        if (ImGui::BeginCombo("Layer", layer_name)) {
            for (const editor::MapLayer& layer : map.layers) {
                const bool selected_layer = layer.id == object.layer;
                if (ImGui::Selectable(layer.name.c_str(), selected_layer)) {
                    if (!selected_layer) {
                        push_undo("Change layer");
                        object.layer = layer.id;
                        dirty = true;
                    }
                }
                if (selected_layer) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        bool hidden = object.hidden;
        if (ImGui::Checkbox("Hidden", &hidden)) {
            push_undo("Toggle object visibility");
            object.hidden = hidden;
            dirty = true;
            map_preview_dirty = true;
        }
        ImGui::SameLine();
        bool locked = object.locked;
        if (ImGui::Checkbox("Locked", &locked)) {
            push_undo("Toggle object lock");
            object.locked = locked;
            dirty = true;
        }
        if (ImGui::DragFloat("X", &object.x, 1.0f)) {
            dirty = true;
            map_preview_dirty = true;
        }
        after_item("Move object");
        if (ImGui::DragFloat("Y", &object.y, 1.0f)) {
            dirty = true;
            map_preview_dirty = true;
        }
        after_item("Move object");
        if (ImGui::DragFloat("Z", &object.z, 1.0f)) {
            dirty = true;
            map_preview_dirty = true;
        }
        after_item("Move object");
        if (is_volume(object.kind)) {
            if (ImGui::DragFloat("Width", &object.w, 1.0f, 1.0f, 8192.0f)) {
                dirty = true;
                map_preview_dirty = true;
            }
            after_item("Resize object");
            if (ImGui::DragFloat("Depth", &object.d, 1.0f, 1.0f, 8192.0f)) {
                dirty = true;
                map_preview_dirty = true;
            }
            after_item("Resize object");
            if (ImGui::DragFloat("Height", &object.h, 1.0f, 1.0f, 4096.0f)) {
                dirty = true;
                map_preview_dirty = true;
            }
            after_item("Resize object");
            if (object.kind == editor::ObjectKind::brush &&
                ImGui::DragFloat("Slope height", &object.slope_height, 1.0f, -1024.0f, 1024.0f)) {
                dirty = true;
                map_preview_dirty = true;
            }
            after_item("Edit slope");
            if (ImGui::BeginCombo("Material Preset", object.material.c_str())) {
                for (const std::string& preset : material_names()) {
                    const bool selected_preset = object.material == preset;
                    if (ImGui::Selectable(preset.c_str(), selected_preset)) {
                        if (!selected_preset) {
                            push_undo("Change material");
                            object.material = preset;
                            dirty = true;
                            map_preview_dirty = true;
                        }
                    }
                    if (selected_preset) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            char material_buffer[128];
            copy_text(material_buffer, sizeof(material_buffer), object.material);
            if (ImGui::InputText("Material Path", material_buffer, sizeof(material_buffer))) {
                object.material = material_buffer;
                dirty = true;
                map_preview_dirty = true;
            }
            after_item("Edit material");
            if (object.kind == editor::ObjectKind::brush && section_header(ICON_IMAGE "  Faces")) {
                if (object.planes.empty()) {
                    ImGui::TextWrapped("Box brushes share one material. Convert to edit each "
                                       "face's texture and alignment.");
                    if (ImGui::Button("Make Faces Editable", {-1, 0})) {
                        push_undo("Make faces editable");
                        const float slope = object.slope_height;
                        std::vector<Plane> planes = editor::box_planes(editor::object_box(object));
                        if (slope != 0.0f) { // slope rises along +X: tilt the top plane
                            const Vec3 n = normalized(Vec3{-slope, 0.0f, object.w});
                            planes[4] = {n, dot(n, Vec3{object.x, 0.0f, object.z + object.h})};
                            if (slope > 0.0f) {
                                planes.push_back({{0, 0, 1}, object.z + object.h + slope});
                            }
                        }
                        (void)editor::set_world_planes(
                            object, editor::hull_planes(editor::convex_vertices(planes)));
                        dirty = true;
                        map_preview_dirty = true;
                    }
                } else {
                    object.faces.resize(object.planes.size());
                    const std::vector<Plane> planes = editor::world_planes(object);
                    static int face_index = 0;
                    face_index =
                        std::clamp(face_index, 0, static_cast<int>(object.faces.size()) - 1);
                    const auto face_label = [&](int i) {
                        const auto& face = object.faces[static_cast<std::size_t>(i)];
                        return std::format(
                            "Face {} ({}) - {}", i + 1,
                            face_direction(planes[static_cast<std::size_t>(i)].normal),
                            face.material.empty() ? "brush material" : face.material);
                    };
                    if (ImGui::BeginCombo("Face", face_label(face_index).c_str())) {
                        for (int i = 0; i < static_cast<int>(object.faces.size()); ++i) {
                            if (ImGui::Selectable(face_label(i).c_str(), i == face_index)) {
                                face_index = i;
                            }
                        }
                        ImGui::EndCombo();
                    }
                    maps::FaceTexture& face = object.faces[static_cast<std::size_t>(face_index)];
                    const char* shown =
                        face.material.empty() ? "(brush material)" : face.material.c_str();
                    if (ImGui::BeginCombo("Face Material", shown)) {
                        if (ImGui::Selectable("(brush material)", face.material.empty())) {
                            push_undo("Face material");
                            face.material.clear();
                            map_preview_dirty = dirty = true;
                        }
                        for (const std::string& name : material_names()) {
                            if (ImGui::Selectable(name.c_str(), face.material == name)) {
                                push_undo("Face material");
                                face.material = name;
                                map_preview_dirty = dirty = true;
                            }
                        }
                        ImGui::EndCombo();
                    }
                    float offset[2]{face.offset_u, face.offset_v};
                    if (ImGui::DragFloat2("Shift (tiles)", offset, 0.01f)) {
                        face.offset_u = offset[0];
                        face.offset_v = offset[1];
                        map_preview_dirty = dirty = true;
                    }
                    after_item("Shift texture");
                    float scale[2]{face.scale_u, face.scale_v};
                    if (ImGui::DragFloat2("Scale", scale, 0.01f, 0.05f, 20.0f)) {
                        face.scale_u = std::clamp(scale[0], 0.05f, 20.0f);
                        face.scale_v = std::clamp(scale[1], 0.05f, 20.0f);
                        map_preview_dirty = dirty = true;
                    }
                    after_item("Scale texture");
                    if (ImGui::DragFloat("Rotation", &face.rotation, 1.0f, -360.0f, 360.0f,
                                         "%.0f deg")) {
                        map_preview_dirty = dirty = true;
                    }
                    after_item("Rotate texture");
                    if (ImGui::Button("Apply To All Faces")) {
                        push_undo("Apply face texture");
                        const maps::FaceTexture copy = face;
                        std::fill(object.faces.begin(), object.faces.end(), copy);
                        map_preview_dirty = dirty = true;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Reset Face")) {
                        push_undo("Reset face texture");
                        face = {};
                        map_preview_dirty = dirty = true;
                    }
                }
            }
        }
        if (is_point(object.kind) && (object.kind == editor::ObjectKind::terrorist_spawn ||
                                      object.kind == editor::ObjectKind::counter_terrorist_spawn ||
                                      object.kind == editor::ObjectKind::prop_static)) {
            if (ImGui::DragFloat("Angle", &object.angle, 1.0f, -180.0f, 180.0f)) {
                dirty = true;
                map_preview_dirty = true;
            }
            after_item("Rotate object");
        }
        if (object.kind == editor::ObjectKind::prop_static) {
            char model_buffer[256];
            copy_text(model_buffer, sizeof(model_buffer), object.model);
            if (ImGui::InputText("Model", model_buffer, sizeof(model_buffer))) {
                object.model = model_buffer;
                dirty = true;
                map_preview_dirty = true;
            }
            after_item("Edit model");
            if (ImGui::DragFloat("Scale", &object.scale, 0.01f, 0.05f, 20.0f)) {
                dirty = true;
                map_preview_dirty = true;
            }
            after_item("Scale object");
        }
        if (object.kind == editor::ObjectKind::light) {
            ImGui::SeparatorText("Light");
            float colour[3] = {object.light_color.x, object.light_color.y, object.light_color.z};
            if (ImGui::ColorEdit3("Colour", colour)) {
                object.light_color = {colour[0], colour[1], colour[2]};
                dirty = true;
                map_preview_dirty = true;
            }
            after_item("Edit light colour");
            if (ImGui::DragFloat("Intensity", &object.light_intensity, 0.01f, 0.0f, 16.0f)) {
                dirty = true;
                map_preview_dirty = true;
            }
            after_item("Edit light intensity");
            if (ImGui::DragFloat("Radius", &object.light_radius, 4.0f, 16.0f, 4096.0f)) {
                dirty = true;
                map_preview_dirty = true;
            }
            after_item("Edit light radius");
            if (ImGui::Checkbox("Spot", &object.light_spot)) {
                dirty = true;
                map_preview_dirty = true;
            }
            after_item("Toggle spot");
            if (object.light_spot) {
                if (ImGui::DragFloat("Yaw", &object.light_yaw, 1.0f, -180.0f, 180.0f) ||
                    ImGui::DragFloat("Pitch", &object.light_pitch, 1.0f, -90.0f, 90.0f) ||
                    ImGui::DragFloat("Cone", &object.light_cone, 1.0f, 1.0f, 89.0f)) {
                    dirty = true;
                    map_preview_dirty = true;
                }
                after_item("Edit spot aim");
            }
            if (ImGui::Checkbox("Dynamic (not baked)", &object.light_dynamic)) {
                dirty = true;
                map_preview_dirty = true;
            }
            after_item("Toggle dynamic");
        }
        if (object.kind == editor::ObjectKind::light ||
            object.kind == editor::ObjectKind::bot_spawn ||
            object.kind == editor::ObjectKind::buyzone ||
            object.kind == editor::ObjectKind::bombsite_a ||
            object.kind == editor::ObjectKind::bombsite_b) {
            char property_buffer[128];
            copy_text(property_buffer, sizeof(property_buffer), object.property);
            if (ImGui::InputText("Property", property_buffer, sizeof(property_buffer))) {
                object.property = property_buffer;
                dirty = true;
            }
            after_item("Edit property");
        }
        ImGui::SeparatorText("Properties");
        int remove_property = -1;
        for (std::size_t i = 0; i < object.properties.size(); ++i) {
            editor::MapProperty& property = object.properties[i];
            ImGui::PushID(static_cast<int>(i));
            char key_buffer[64];
            char value_buffer[160];
            copy_text(key_buffer, sizeof(key_buffer), property.key);
            copy_text(value_buffer, sizeof(value_buffer), property.value);
            ImGui::SetNextItemWidth(120.0f);
            if (ImGui::InputText("##key", key_buffer, sizeof(key_buffer))) {
                property.key = key_buffer;
                dirty = true;
            }
            after_item("Edit property key");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-62.0f);
            if (ImGui::InputText("##value", value_buffer, sizeof(value_buffer))) {
                property.value = value_buffer;
                dirty = true;
            }
            after_item("Edit property value");
            ImGui::SameLine();
            if (ImGui::SmallButton("X")) {
                remove_property = static_cast<int>(i);
            }
            ImGui::PopID();
        }
        if (remove_property >= 0) {
            push_undo("Remove property");
            object.properties.erase(object.properties.begin() + remove_property);
            dirty = true;
        }
        if (ImGui::Button("Add Property")) {
            push_undo("Add property");
            object.properties.push_back({"key", "value"});
            dirty = true;
        }
        ImGui::Separator();
        if (ImGui::Button("Duplicate Selected")) {
            duplicate_selected();
        }
        ImGui::SameLine();
        if (danger_button(ICON_DELETE " Delete Selected")) {
            delete_selected();
        }
    } else {
        ImGui::TextColored(editor::theme::vec(editor::theme::text_disabled), ICON_SELECT);
        ImGui::SameLine();
        ImGui::TextUnformatted("Nothing selected");
        ImGui::PushStyleColor(ImGuiCol_Text, editor::theme::vec(editor::theme::text_muted));
        ImGui::TextWrapped("Click an object in the viewport to edit it, or pick a tool on the "
                           "left to create one.");
        ImGui::PopStyleColor();
    }

    ImGui::Separator();
    if (section_header(ICON_MAP "  Map Properties", ImGuiTreeNodeFlags_DefaultOpen)) {
        char map_name_buffer[128];
        copy_text(map_name_buffer, sizeof(map_name_buffer), map.name);
        if (ImGui::InputText("Name", map_name_buffer, sizeof(map_name_buffer))) {
            map.name = map_name_buffer;
            dirty = true;
        }
        char map_author_buffer[128];
        copy_text(map_author_buffer, sizeof(map_author_buffer), map.author);
        if (ImGui::InputText("Author", map_author_buffer, sizeof(map_author_buffer))) {
            map.author = map_author_buffer;
            dirty = true;
        }
        ImGui::Text("Objects: %d", static_cast<int>(map.objects.size()));
        ImGui::Text("Grid: %.0f units (%s)", snap_size, snap_enabled ? "snap on" : "snap off");
        if (ImGui::Button("Validate Map", {-1, 0})) {
            validate_current();
        }
    }
    ImGui::Separator();
    if (show_outliner && section_header(ICON_OUTLINER "  Outliner")) {
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##outliner_filter", "Filter objects...", outliner_filter,
                                 sizeof(outliner_filter));
        ImGui::BeginChild("##outliner_list", {0.0f, 180.0f}, true);
        const std::string filter = outliner_filter;
        for (int i = 0; i < static_cast<int>(map.objects.size()); ++i) {
            const editor::MapObject& object = map.objects[static_cast<std::size_t>(i)];
            if (!filter.empty() && object.name.find(filter) == std::string::npos &&
                std::string{kind_label(object.kind)}.find(filter) == std::string::npos) {
                continue;
            }
            const editor::MapLayer* layer = find_layer(object.layer);
            const std::string state_tag =
                std::string{object.hidden ? " hidden" : ""} + (object.locked ? " locked" : "") +
                (layer != nullptr && !layer->visible ? " layer-hidden" : "");
            const std::string label = std::format("{}  [{}]{}##obj{}", object.name,
                                                  kind_label(object.kind), state_tag, i);
            if (ImGui::Selectable(label.c_str(), is_selected(i))) {
                if (!object_locked(object)) {
                    toggle_selection(i, io.KeyShift || io.KeyCtrl, io.KeyCtrl);
                } else {
                    status = "Object is locked.";
                }
            }
        }
        ImGui::EndChild();
    }
    if (section_header(ICON_EYE "  Visgroups")) {
        static constexpr std::array<const char*, kObjectKindCount> names{
            "Brushes",   "T Spawns", "CT Spawns", "Bombsite A",   "Bombsite B",
            "Buy Zones", "Lights",   "Props",     "Practice Bots"};
        for (std::size_t i = 0; i < names.size(); ++i) {
            if (ImGui::Checkbox(names[i], &kind_visible[i])) {
                map_preview_dirty = true;
            }
        }
    }
    if (section_header(ICON_LAYERS "  Layers", ImGuiTreeNodeFlags_DefaultOpen)) {
        const editor::MapLayer* active = find_layer(active_layer);
        ImGui::Text("Active: %s", active != nullptr ? active->name.c_str() : "(none)");
        for (editor::MapLayer& layer : map.layers) {
            ImGui::PushID(layer.id.c_str());
            if (ImGui::Checkbox("##visible", &layer.visible)) {
                dirty = true;
                map_preview_dirty = true;
            }
            ImGui::SameLine();
            if (ImGui::Selectable(layer.name.c_str(), layer.id == active_layer,
                                  ImGuiSelectableFlags_AllowDoubleClick)) {
                active_layer = layer.id;
                copy_text(layer_rename, sizeof(layer_rename), layer.name);
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    ImGui::OpenPopup("RenameLayer");
                }
            }
            ImGui::SameLine();
            if (ImGui::Checkbox("Lock", &layer.locked)) {
                dirty = true;
            }
            if (layer.id != "default") {
                ImGui::SameLine();
                if (ImGui::SmallButton("Remove")) {
                    push_undo("Remove layer");
                    for (editor::MapObject& object : map.objects) {
                        if (object.layer == layer.id) {
                            object.layer = "default";
                        }
                    }
                    map.layers.erase(std::remove_if(map.layers.begin(), map.layers.end(),
                                                    [&](const editor::MapLayer& candidate) {
                                                        return candidate.id == layer.id;
                                                    }),
                                     map.layers.end());
                    if (active_layer == layer.id) {
                        active_layer = "default";
                    }
                    map_preview_dirty = true;
                    ImGui::PopID();
                    break;
                }
            }
            if (ImGui::BeginPopup("RenameLayer")) {
                ImGui::SetNextItemWidth(180.0f);
                ImGui::InputText("##layer_name", layer_rename, sizeof(layer_rename));
                if (ImGui::Button("Rename")) {
                    if (layer_rename[0] != '\0') {
                        push_undo("Rename layer");
                        layer.name = layer_rename;
                        dirty = true;
                    }
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
        ImGui::SetNextItemWidth(150.0f);
        ImGui::InputTextWithHint("##new_layer", "New layer name...", new_layer_name,
                                 sizeof(new_layer_name));
        ImGui::SameLine();
        if (ImGui::Button("Add Layer") && new_layer_name[0] != '\0') {
            push_undo("Add layer");
            editor::MapLayer layer;
            layer.id = editor::generate_id();
            layer.name = new_layer_name;
            map.layers.push_back(std::move(layer));
            active_layer = map.layers.back().id;
            new_layer_name[0] = '\0';
            dirty = true;
        }
    }
    ImGui::EndDisabled();
    ImGui::End();
}

} // namespace ose::editor
