// Wrench — the Briscard engine editor.
//
// A 2D brush/entity map editor plus a data-driven weapon maker. This is the first
// Wrench slice: brush/room blockouts, spawns, bombsites, buy zones, lights, and
// weapon stats, saved as Open-Strike JSON documents.

#include "editor/wrench/asset_panel.h"
#include "editor/wrench/assets.h"
#include "editor/wrench/brush_geometry.h"
#include "editor/wrench/inspector.h"
#include "editor/wrench/map_tools.h"
#include "editor/wrench/model_inspector.h"
#include "editor/wrench/movement_panel.h"
#include "editor/wrench/playtest.h"
#include "editor/wrench/scene.h"
#include "editor/wrench/theme.h"
#include "editor/wrench/toolbar.h"
#include "editor/wrench/ui_widgets.h"
#include "editor/wrench/weapon_maker.h"
#include "engine/networking/control_server.h"
#include "engine/renderer/icons.h"

#include "editor/wrench/compiler.h"
#include "editor/wrench/document.h"
#include "editor/wrench/hub.h"
#include "editor/wrench/interop.h"
#include "editor/wrench/recent.h"
#include "engine/core/log.h"
#include "engine/input/input.h"
#include "engine/movement/movement.h"
#include "engine/platform/platform.h"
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

namespace {

using namespace ose;
using namespace ose::editor;

constexpr const char* kMapPath = "assets/maps/wrench_map.wmap";
constexpr const char* kAutosavePath = "assets/maps/wrench_autosave.wmap";
constexpr const char* kWeaponPath = "assets/weapons/custom_rifle.osweapon";

void ensure_repository_root() {
    std::error_code ec;
    if (std::filesystem::exists("assets", ec)) {
        return;
    }
    std::filesystem::path current = std::filesystem::current_path(ec);
    if (ec) {
        return;
    }
    while (current.has_parent_path()) {
        if (std::filesystem::exists(current / "assets", ec)) {
            std::filesystem::current_path(current, ec);
            return;
        }
        const std::filesystem::path parent = current.parent_path();
        if (parent == current) {
            break;
        }
        current = parent;
    }
}

void forward_sdl_event(const void* event) {
    ImGui_ImplSDL3_ProcessEvent(static_cast<const SDL_Event*>(event));
}

struct FileDialogResult {
    std::mutex mutex;
    std::string path;
    bool canceled = false;
    bool failed = false;
    std::atomic<bool> complete{false};
};

void SDLCALL file_dialog_callback(void* userdata, const char* const* filelist, int) {
    auto* result = static_cast<FileDialogResult*>(userdata);
    std::lock_guard lock(result->mutex);
    if (filelist == nullptr) {
        result->failed = true;
    } else if (*filelist == nullptr) {
        result->canceled = true;
    } else {
        result->path = *filelist;
    }
    result->complete.store(true, std::memory_order_release);
}

} // namespace

int main(int argc, char** argv) {
    using namespace ose;

    ensure_repository_root();

    bool start_template = false;
    bool export_template = false;
    bool start_3d = true;
    std::string compile_input;
    std::string compile_output;
    std::string validate_input;
    std::string startup_map;
    std::string startup_weapon;
    std::string startup_model; // --inspect <model.glb>: opens the Model Inspector
    for (int i = 1; i < argc; ++i) {
        if (std::string_view{argv[i]} == "--export-template") {
            export_template = true;
        } else if (std::string_view{argv[i]} == "--template") {
            start_template = true;
        } else if (std::string_view{argv[i]} == "--3d") {
            start_3d = true;
        } else if (std::string_view{argv[i]} == "--2d") {
            start_3d = false;
        } else if (std::string_view{argv[i]} == "--compile" && i + 2 < argc) {
            compile_input = argv[++i];
            compile_output = argv[++i];
        } else if (std::string_view{argv[i]} == "--validate" && i + 1 < argc) {
            validate_input = argv[++i];
        } else if (std::string_view{argv[i]} == "--map" && i + 1 < argc) {
            startup_map = argv[++i];
        } else if (std::string_view{argv[i]} == "--inspect" && i + 1 < argc) {
            startup_model = argv[++i];
        } else if (std::string_view{argv[i]} == "--weapon" && i + 1 < argc) {
            startup_weapon = argv[++i];
        } else if (std::string_view{argv[i]}.ends_with(".wmap")) {
            startup_map = argv[i]; // positional path, e.g. double-clicked file
        }
    }

    if (!compile_input.empty() || !validate_input.empty()) {
        const std::string input = !compile_input.empty() ? compile_input : validate_input;
        editor::WrenchMap map;
        std::string load_error;
        if (!editor::load_map(input, map, load_error)) {
            std::fprintf(stderr, "Could not load %s: %s\n", input.c_str(), load_error.c_str());
            return 1;
        }
        const editor::CompileResult result = editor::compile_document(map);
        for (const std::string& issue : result.issues) {
            std::fprintf(stderr, "error: %s\n", issue.c_str());
        }
        std::printf("brushes=%zu spawns=%zu zones=%zu lights=%zu props=%zu checksum=%016llx\n",
                    result.stats.brushes, result.stats.spawns, result.stats.zones,
                    result.stats.lights, result.stats.props,
                    static_cast<unsigned long long>(result.checksum));
        if (!compile_input.empty()) {
            if (!result.ok) {
                return 2;
            }
            std::string write_error;
            if (!editor::write_compiled_document(compile_output, map, write_error)) {
                std::fprintf(stderr, "Compile failed: %s\n", write_error.c_str());
                return 1;
            }
            std::printf("Wrote %s\n", compile_output.c_str());
        }
        return result.ok ? 0 : 2;
    }

    if (export_template) {
        const editor::WrenchMap sample = make_blockout_template();
        std::string save_error;
        if (!editor::save_map("assets/maps/default.wmap", sample, save_error)) {
            log::error("Could not export template: {}", save_error);
            return 1;
        }
        log::info("Exported assets/maps/default.wmap");
        return 0;
    }

    PlatformConfig config;
    config.title = "Wrench — Briscard Editor";
    config.width = 1600;
    config.height = 900;
    config.display_mode = DisplayMode::windowed;

    Platform platform;
    std::string error;
    if (!platform.create(config, error)) {
        log::error("{}", error);
        return 1;
    }
    platform.set_event_callback(forward_sdl_event);
    platform.set_relative_mouse(false);

    Renderer renderer;
    if (!renderer.init(platform, error)) {
        log::error("Renderer init failed: {}", error);
        platform.destroy();
        return 1;
    }
    renderer.set_scene_visible(false);
    renderer.set_viewmodel_visible(false);
    configure_wrench_style();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::LoadIniSettingsFromDisk("wrench_layout.ini");

    editor::WrenchMap map;
    if (start_template) {
        map = make_blockout_template();
    } else if (std::filesystem::exists(kMapPath)) {
        std::string load_error;
        if (!editor::load_map(kMapPath, map, load_error)) {
            log::warn("Could not load {}: {}", kMapPath, load_error);
        }
    } else if (std::filesystem::exists(kAutosavePath)) {
        std::string load_error;
        if (editor::load_map(kAutosavePath, map, load_error)) {
            log::info("Recovered autosave {}", kAutosavePath);
        }
    }
    if (!startup_map.empty()) {
        std::string load_error;
        if (!editor::load_map(startup_map, map, load_error)) {
            log::warn("Could not load {}: {}", startup_map, load_error);
        }
    }
    editor::ensure_document_ids(map);
    WeaponDef weapon = make_default_rifle();
    if (!startup_weapon.empty()) {
        std::string load_error;
        if (!editor::load_weapon(startup_weapon, weapon, load_error)) {
            log::warn("Could not load {}: {}", startup_weapon, load_error);
        }
    } else if (std::filesystem::exists(kWeaponPath)) {
        std::string load_error;
        if (!editor::load_weapon(kWeaponPath, weapon, load_error)) {
            log::warn("Could not load {}: {}", kWeaponPath, load_error);
        }
    }

    Tool tool = Tool::select;
    int selected = -1;
    std::vector<int> selection;
    bool vertex_dragging = false;
    std::vector<Vec3> vertex_drag_points;
    ImVec2 vertex_drag_xy{};
    std::array<bool, 8> kind_visible{true, true, true, true, true, true, true, true};
    char outliner_filter[128]{};
    char new_layer_name[64]{};
    char layer_rename[64]{};
    std::string active_layer = "default";
    bool show_outliner = true;
    double autosave_timer = 0.0;
    bool show_weapon_editor = !startup_weapon.empty();
    bool running = true;
    float pixels_per_unit = 0.55f;
    ImVec2 pan{120.0f, 120.0f};
    bool center_pending = true;
    bool dragging = false;
    float drag_start_x = 0.0f;
    float drag_start_y = 0.0f;
    float drag_end_x = 0.0f;
    float drag_end_y = 0.0f;
    std::string status = "Ready. Select or Block tool; drag to create.";
    std::string toast_status = status;
    editor::Toolbar toolbar;
    bool reset_layout = false;
    std::vector<Toast> toasts;
    float mouse_world_x = 0.0f;
    float mouse_world_y = 0.0f;

    struct UndoEntry {
        editor::WrenchMap map;
        std::vector<std::string> selection;
        std::string label;
    };
    std::vector<UndoEntry> undo_stack;
    std::vector<UndoEntry> redo_stack;
    std::vector<editor::MapObject> clipboard;
    bool has_clipboard = false;
    bool move_dragging = false;
    bool drag_select_additive = false;
    float selection_offset[3] = {0.0f, 0.0f, 0.0f};
    char bulk_material[128] = {};
    int gizmo_axis = 0;
    bool gizmo_dragging = false;
    float gizmo_start_object[3] = {0.0f, 0.0f, 0.0f};
    ImVec2 gizmo_drag_mouse{};
    ImVec2 gizmo_drag_axis_screen{};
    bool move_undo_pushed = false;
    float move_start_mouse_x = 0.0f;
    float move_start_mouse_y = 0.0f;
    std::vector<float> move_start_x;
    std::vector<float> move_start_y;
    bool snap_enabled = true;
    float snap_size = 32.0f;
    std::vector<std::string> validation_issues;
    bool show_validation = false;
    bool show_help = false;
    bool show_asset_browser = true;
    editor::AssetDatabase asset_database;
    asset_database.refresh();
    std::unordered_map<std::string, Renderer::UiTextureHandle> asset_thumbnails;
    ModelInspector model_inspector;
    editor::MovementPanel movement_lab;
    bool show_movement_lab = false;
    std::string selected_asset_path;
    char asset_filter[128]{};
    int asset_category_filter = 0;
    bool show_3d_preview = start_3d;
    Vec3 fly_position{};
    float fly_yaw = 45.0f;
    float fly_pitch = -20.0f;
    float fly_speed = 900.0f;
    bool fly_initialized = false;
    bool fly_navigating = false;
    bool first_person_view = true;
    bool first_person_mouse_captured = false;
    bool first_person_escape_released = false;
    bool relative_mouse_active = false;
    MovementRules first_person_rules;
    Movement first_person_movement{first_person_rules};
    CollisionWorld first_person_world;
    MovementState first_person_state;
    float first_person_yaw = 0.0f;
    float first_person_pitch = 0.0f;
    double first_person_accumulator = 0.0;
    bool first_person_initialized = false;
    bool first_person_world_dirty = true;
    std::size_t uploaded_map_hash = 0;
    bool map_preview_dirty = true;
    std::string current_map_path = startup_map.empty() ? kMapPath : startup_map;
    std::string current_weapon_path = startup_weapon.empty() ? kWeaponPath : startup_weapon;
    editor::RecentFiles recent_files;
    recent_files.load();
    editor::HubState hub_state;
    hub_state.open =
        !start_template && startup_map.empty() && startup_weapon.empty() && startup_model.empty();
    if (!startup_model.empty()) {
        model_inspector.open(startup_model, renderer, status);
    }
    if (!startup_map.empty()) {
        recent_files.add(startup_map);
    }
    bool dirty = false;
    std::string last_window_title;
    std::unique_ptr<FileDialogResult> file_dialog;
    FileAction pending_file_action = FileAction::none;

    const auto capture_selection = [&] {
        std::vector<std::string> ids;
        ids.reserve(selection.size());
        for (const int index : selection) {
            if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                ids.push_back(map.objects[static_cast<std::size_t>(index)].id);
            }
        }
        return ids;
    };
    const auto restore_selection = [&](const std::vector<std::string>& ids) {
        selection.clear();
        selected = -1;
        for (const std::string& id : ids) {
            const auto it =
                std::find_if(map.objects.begin(), map.objects.end(),
                             [&](const editor::MapObject& object) { return object.id == id; });
            if (it != map.objects.end()) {
                const int index = static_cast<int>(std::distance(map.objects.begin(), it));
                selection.push_back(index);
                selected = index;
            }
        }
    };
    const auto find_layer = [&](const std::string& id) -> editor::MapLayer* {
        const auto it = std::find_if(map.layers.begin(), map.layers.end(),
                                     [&](const editor::MapLayer& layer) { return layer.id == id; });
        return it == map.layers.end() ? nullptr : &*it;
    };
    const auto object_visible = [&](const editor::MapObject& object) {
        if (object.hidden || !kind_visible[static_cast<std::size_t>(object.kind)]) {
            return false;
        }
        const editor::MapLayer* layer = find_layer(object.layer);
        return layer == nullptr || layer->visible;
    };
    const auto object_locked = [&](const editor::MapObject& object) {
        if (object.locked) {
            return true;
        }
        const editor::MapLayer* layer = find_layer(object.layer);
        return layer != nullptr && layer->locked;
    };
    auto push_undo_state = [&](const editor::WrenchMap& state, std::string label) {
        undo_stack.push_back(UndoEntry{state, capture_selection(), std::move(label)});
        if (undo_stack.size() > 128) {
            undo_stack.erase(undo_stack.begin());
        }
        redo_stack.clear();
        dirty = true;
        map_preview_dirty = true;
        first_person_world_dirty = true;
    };
    auto push_undo = [&](std::string label = "Edit") { push_undo_state(map, std::move(label)); };
    auto undo = [&] {
        if (undo_stack.empty()) {
            return;
        }
        const UndoEntry entry = std::move(undo_stack.back());
        undo_stack.pop_back();
        redo_stack.push_back(UndoEntry{map, capture_selection(), entry.label});
        map = entry.map;
        restore_selection(entry.selection);
        dirty = true;
        map_preview_dirty = true;
        first_person_world_dirty = true;
        status = "Undo: " + entry.label;
    };
    auto redo = [&] {
        if (redo_stack.empty()) {
            return;
        }
        const UndoEntry entry = std::move(redo_stack.back());
        redo_stack.pop_back();
        undo_stack.push_back(UndoEntry{map, capture_selection(), entry.label});
        map = entry.map;
        restore_selection(entry.selection);
        dirty = true;
        map_preview_dirty = true;
        first_person_world_dirty = true;
        status = "Redo: " + entry.label;
    };
    auto set_relative_mouse = [&](bool enabled) {
        if (relative_mouse_active == enabled) {
            return;
        }
        platform.set_relative_mouse(enabled);
        relative_mouse_active = enabled;
    };
    auto save_to = [&](const std::string& path) {
        std::string save_error;
        if (editor::save_map(path, map, save_error)) {
            current_map_path = path;
            recent_files.add(path);
            dirty = false;
            status = std::string{"Saved "} + path;
        } else {
            status = "Save failed: " + save_error;
        }
    };
    auto save_current = [&] { save_to(current_map_path); };
    auto load_from = [&](const std::string& path) {
        std::string load_error;
        if (editor::load_map(path, map, load_error)) {
            current_map_path = path;
            recent_files.add(path);
            dirty = false;
            hub_state.open = false;
            selection.clear();
            selected = -1;
            status = std::string{"Loaded "} + path;
            center_pending = true;
            map_preview_dirty = true;
            fly_initialized = false;
            first_person_initialized = false;
            first_person_world_dirty = true;
        } else {
            status = "Load failed: " + load_error;
        }
    };
    auto load_current = [&] { load_from(current_map_path); };
    auto begin_file_dialog = [&](FileAction action) {
        if (file_dialog) {
            return;
        }
        auto result = std::make_unique<FileDialogResult>();
        SDL_Window* window = static_cast<SDL_Window*>(platform.native_window());
        static const SDL_DialogFileFilter map_filters[] = {{"Wrench map", "wmap"},
                                                           {"All files", "*"}};
        static const SDL_DialogFileFilter weapon_filters[] = {{"Open-Strike weapon", "osweapon"},
                                                              {"All files", "*"}};
        const bool saving =
            action == FileAction::save_map_as || action == FileAction::save_weapon_as;
        const bool map_dialog = action == FileAction::open_map || action == FileAction::save_map_as;
        const SDL_DialogFileFilter* filters = map_dialog ? map_filters : weapon_filters;
        const int filter_count = 2;
        const std::string& default_path = map_dialog ? current_map_path : current_weapon_path;
        if (saving) {
            if (map_dialog) {
                SDL_ShowSaveFileDialog(file_dialog_callback, result.get(), window, filters,
                                       filter_count, default_path.c_str());
            } else {
                SDL_ShowSaveFileDialog(file_dialog_callback, result.get(), window, filters,
                                       filter_count, default_path.c_str());
            }
        } else if (map_dialog) {
            SDL_ShowOpenFileDialog(file_dialog_callback, result.get(), window, filters,
                                   filter_count, "assets/maps/", false);
        } else {
            SDL_ShowOpenFileDialog(file_dialog_callback, result.get(), window, filters,
                                   filter_count, "assets/weapons/", false);
        }
        file_dialog = std::move(result);
        pending_file_action = action;
    };
    auto delete_selected = [&] {
        if (selection.empty()) {
            return;
        }
        push_undo("Delete");
        std::sort(selection.begin(), selection.end(), std::greater<int>());
        std::size_t count = 0;
        for (const int index : selection) {
            if (index >= 0 && index < static_cast<int>(map.objects.size()) &&
                !object_locked(map.objects[static_cast<std::size_t>(index)])) {
                map.objects.erase(map.objects.begin() + index);
                ++count;
            }
        }
        selection.clear();
        selected = -1;
        status = count > 0 ? "Deleted " + std::to_string(count) + " object(s)."
                           : "No unlocked objects to delete.";
    };
    auto copy_selected = [&] {
        clipboard.clear();
        for (const int index : selection) {
            if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                clipboard.push_back(map.objects[static_cast<std::size_t>(index)]);
            }
        }
        has_clipboard = !clipboard.empty();
        status = has_clipboard ? std::to_string(clipboard.size()) + " object(s) copied."
                               : "Nothing to copy.";
    };
    auto paste_clipboard = [&] {
        if (!has_clipboard) {
            return;
        }
        push_undo();
        const int first = static_cast<int>(map.objects.size());
        for (editor::MapObject copy : clipboard) {
            copy.id = editor::generate_id();
            copy.x += snap_size;
            copy.y += snap_size;
            map.objects.push_back(std::move(copy));
        }
        selection.clear();
        for (int i = first; i < static_cast<int>(map.objects.size()); ++i) {
            selection.push_back(i);
        }
        selected = selection.empty() ? -1 : selection.back();
        status = std::to_string(clipboard.size()) + " object(s) pasted.";
    };
    auto duplicate_selected = [&] {
        copy_selected();
        paste_clipboard();
    };
    auto hollow_selected = [&] {
        const auto selected_brush = [&](int index) {
            return index >= 0 && index < static_cast<int>(map.objects.size()) &&
                   map.objects[static_cast<std::size_t>(index)].kind == editor::ObjectKind::brush &&
                   std::find(selection.begin(), selection.end(), index) != selection.end();
        };
        if (std::none_of(selection.begin(), selection.end(), selected_brush)) {
            status = "Select at least one brush to hollow.";
            return;
        }
        push_undo("Hollow brushes");
        std::vector<editor::MapObject> result;
        std::vector<std::string> generated_ids;
        result.reserve(map.objects.size() + selection.size() * 6);
        for (int i = 0; i < static_cast<int>(map.objects.size()); ++i) {
            const editor::MapObject& object = map.objects[static_cast<std::size_t>(i)];
            if (selected_brush(i)) {
                const auto parts = editor::hollow_brush(object, std::max(1.0f, snap_size * 0.5f));
                for (const editor::MapObject& part : parts) {
                    generated_ids.push_back(part.id);
                    result.push_back(part);
                }
            } else {
                result.push_back(object);
            }
        }
        map.objects = std::move(result);
        selection.clear();
        selected = -1;
        for (const std::string& id : generated_ids) {
            const auto it =
                std::find_if(map.objects.begin(), map.objects.end(),
                             [&](const editor::MapObject& object) { return object.id == id; });
            if (it != map.objects.end()) {
                const int index = static_cast<int>(std::distance(map.objects.begin(), it));
                selection.push_back(index);
                selected = index;
            }
        }
        map_preview_dirty = true;
        status = "Hollowed selected brush(es).";
    };
    auto subtract_selected = [&] {
        if (selection.size() < 2) {
            status = "Select a target brush and at least one cutter.";
            return;
        }
        const int target_index = selection.front();
        if (target_index < 0 || target_index >= static_cast<int>(map.objects.size()) ||
            map.objects[static_cast<std::size_t>(target_index)].kind != editor::ObjectKind::brush) {
            status = "The first selected object must be a brush target.";
            return;
        }
        std::vector<editor::MapObject> cutters;
        for (std::size_t i = 1; i < selection.size(); ++i) {
            const int index = selection[i];
            if (index >= 0 && index < static_cast<int>(map.objects.size()) &&
                map.objects[static_cast<std::size_t>(index)].kind == editor::ObjectKind::brush) {
                cutters.push_back(map.objects[static_cast<std::size_t>(index)]);
            }
        }
        if (cutters.empty()) {
            status = "No brush cutters selected.";
            return;
        }
        push_undo("Subtract brushes");
        std::vector<editor::MapObject> pieces{map.objects[static_cast<std::size_t>(target_index)]};
        for (const editor::MapObject& cutter : cutters) {
            std::vector<editor::MapObject> next;
            for (const editor::MapObject& piece : pieces) {
                const auto split = editor::subtract_brush(piece, cutter);
                next.insert(next.end(), split.begin(), split.end());
            }
            pieces = std::move(next);
        }
        std::vector<int> erase_indices = selection;
        std::sort(erase_indices.begin(), erase_indices.end(), std::greater<int>());
        for (const int index : erase_indices) {
            if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                map.objects.erase(map.objects.begin() + index);
            }
        }
        const int first_new = static_cast<int>(map.objects.size());
        for (editor::MapObject& piece : pieces) {
            piece.id = editor::generate_id();
            map.objects.push_back(std::move(piece));
        }
        selection.clear();
        for (int i = first_new; i < static_cast<int>(map.objects.size()); ++i) {
            selection.push_back(i);
        }
        selected = selection.empty() ? -1 : selection.back();
        map_preview_dirty = true;
        status = "Subtracted cutters from target brush.";
    };
    auto create_prefab_from_selection = [&] {
        if (selection.empty()) {
            status = "Select objects before creating a prefab.";
            return;
        }
        editor::WrenchMap prefab;
        prefab.name = "wrench_prefab";
        prefab.author = map.author;
        prefab.layers = map.layers;
        for (const int index : selection) {
            if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                prefab.objects.push_back(map.objects[static_cast<std::size_t>(index)]);
            }
        }
        std::error_code ec;
        std::filesystem::create_directories("assets/prefabs", ec);
        int suffix = static_cast<int>(prefab.objects.size());
        std::string path;
        do {
            path = "assets/prefabs/prefab_" + std::to_string(suffix++) + ".wprefab";
        } while (std::filesystem::exists(path, ec));
        std::string save_error;
        if (!editor::save_map(path, prefab, save_error)) {
            status = "Prefab save failed: " + save_error;
            return;
        }
        asset_database.refresh();
        status = "Created " + path;
    };
    auto is_selected = [&](int index) {
        return std::find(selection.begin(), selection.end(), index) != selection.end();
    };
    auto clear_selection = [&] {
        selection.clear();
        selected = -1;
    };
    auto select_only = [&](int index) {
        selection.clear();
        if (index >= 0 && index < static_cast<int>(map.objects.size())) {
            selection.push_back(index);
            selected = index;
        } else {
            selected = -1;
        }
    };
    auto toggle_selection = [&](int index, bool additive, bool toggle) {
        if (index < 0 || index >= static_cast<int>(map.objects.size())) {
            return;
        }
        if (!additive) {
            select_only(index);
            return;
        }
        const auto it = std::find(selection.begin(), selection.end(), index);
        if (it != selection.end()) {
            if (toggle) {
                selection.erase(it);
                selected = selection.empty() ? -1 : selection.back();
            } else {
                selected = index;
            }
            return;
        }
        selection.push_back(index);
        selected = index;
    };
    auto snap_value = [&](float value) {
        return snap_enabled ? std::round(value / snap_size) * snap_size : value;
    };
    auto handle_asset = [&](const editor::AssetEntry& asset) {
        switch (asset.kind) {
        case editor::AssetKind::model: {
            editor::MapObject object =
                make_object(Tool::prop, snap_value(mouse_world_x), snap_value(mouse_world_y));
            object.layer = active_layer;
            object.model = asset.relative_path;
            object.name = std::filesystem::path(asset.relative_path).stem().string();
            push_undo("Place model asset");
            map.objects.push_back(std::move(object));
            select_only(static_cast<int>(map.objects.size()) - 1);
            map_preview_dirty = true;
            status = "Placed " + asset.relative_path;
            break;
        }
        case editor::AssetKind::texture:
        case editor::AssetKind::material:
            if (selection.empty()) {
                status = "Select a brush before applying a material.";
                break;
            }
            push_undo("Apply material asset");
            for (const int index : selection) {
                if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                    editor::MapObject& object = map.objects[static_cast<std::size_t>(index)];
                    if (is_volume(object.kind)) {
                        object.material = asset.relative_path;
                    }
                }
            }
            map_preview_dirty = true;
            status = "Applied " + asset.relative_path + " to selection.";
            break;
        case editor::AssetKind::map:
            load_from(asset.relative_path);
            break;
        case editor::AssetKind::weapon: {
            std::string load_error;
            if (editor::load_weapon(asset.relative_path, weapon, load_error)) {
                current_weapon_path = asset.relative_path;
                status = "Loaded " + asset.relative_path;
            } else {
                status = "Weapon load failed: " + load_error;
            }
            break;
        }
        case editor::AssetKind::audio:
            status = "Audio assets can be imported, but the audio backend is not connected yet.";
            break;
        case editor::AssetKind::prefab: {
            editor::WrenchMap prefab;
            std::string load_error;
            if (!editor::load_map(asset.relative_path, prefab, load_error)) {
                status = "Prefab load failed: " + load_error;
                break;
            }
            push_undo("Instantiate prefab");
            const int first = static_cast<int>(map.objects.size());
            for (editor::MapObject object : prefab.objects) {
                object.id = editor::generate_id();
                object.x += snap_value(mouse_world_x);
                object.y += snap_value(mouse_world_y);
                object.layer = active_layer;
                map.objects.push_back(std::move(object));
            }
            selection.clear();
            for (int i = first; i < static_cast<int>(map.objects.size()); ++i) {
                selection.push_back(i);
            }
            selected = selection.empty() ? -1 : selection.back();
            map_preview_dirty = true;
            status = "Instantiated prefab " + asset.relative_path;
            break;
        }
        case editor::AssetKind::other:
            status = "Asset has no editor handler yet.";
            break;
        }
    };
    auto validate_current = [&] {
        validation_issues = validate_map(map);
        show_validation = true;
        status = validation_issues.empty()
                     ? "Map validation passed."
                     : std::to_string(validation_issues.size()) + " validation issue(s).";
    };
    auto playtest_current = [&] {
        save_current();
        std::filesystem::path bsp_path{current_map_path};
        bsp_path.replace_extension(".bsp");
        std::string launch_error;
        if (!maps::compile_bsp_file(current_map_path, bsp_path.string(), launch_error)) {
            status = "BSP compile failed: " + launch_error;
            return;
        }
        if (launch_playtest(bsp_path.string(), launch_error)) {
            status = "Playtest launched from " + bsp_path.filename().string();
        } else {
            status = "Playtest failed: " + launch_error;
        }
    };

    const auto start_new_map = [&](bool template_map) {
        map = template_map ? make_blockout_template() : editor::WrenchMap{};
        editor::ensure_document_ids(map);
        current_map_path = template_map ? kMapPath : "assets/maps/untitled.wmap";
        selection.clear();
        selected = -1;
        dirty = true;
        center_pending = true;
        map_preview_dirty = true;
        fly_initialized = false;
        first_person_initialized = false;
        first_person_world_dirty = true;
        hub_state.open = false;
        status = template_map ? "Created blockout map." : "Created empty map.";
    };
    const auto handle_hub_result = [&](const editor::HubResult& result) {
        switch (result.action) {
        case editor::HubAction::none:
            break;
        case editor::HubAction::new_empty_map:
            start_new_map(false);
            break;
        case editor::HubAction::new_template_map:
            start_new_map(true);
            break;
        case editor::HubAction::open_map:
            if (result.path.empty()) {
                begin_file_dialog(FileAction::open_map);
            } else {
                load_from(result.path);
            }
            break;
        case editor::HubAction::new_weapon:
            weapon = make_default_rifle();
            current_weapon_path = kWeaponPath;
            show_weapon_editor = true;
            hub_state.open = false;
            status = "Created a new weapon.";
            break;
        case editor::HubAction::open_weapon:
            begin_file_dialog(FileAction::open_weapon);
            break;
        case editor::HubAction::import_asset:
            begin_file_dialog(FileAction::import_asset);
            break;
        case editor::HubAction::open_assets_folder: {
            std::string folder_error;
            if (editor::reveal_in_file_manager("assets", folder_error)) {
                status = "Opened assets folder.";
            } else {
                status = folder_error;
            }
            break;
        }
        case editor::HubAction::open_project_folder: {
            std::string folder_error;
            if (editor::reveal_in_file_manager(".", folder_error)) {
                status = "Opened project folder.";
            } else {
                status = folder_error;
            }
            break;
        }
        }
    };

    log::info("Wrench (Briscard editor) started. Map objects: {}", map.objects.size());

    // Automation port (docs/automation.md): localhost only, one command per line, JSON reply.
    net::ControlServer control;
    if (std::string control_error; !control.listen(27901, control_error)) {
        log::warn("Control server: {}", control_error);
    }
    const auto control_handler = [&](const std::string& line) -> std::string {
        const std::size_t space = line.find(' ');
        const std::string cmd = line.substr(0, space);
        const std::string arg = space == std::string::npos ? "" : line.substr(space + 1);
        const auto fail = [](const std::string& why) {
            return R"({"ok":false,"error":)" + net::json_quote(why) + "}";
        };
        if (cmd == "state") {
            std::string selected_ids;
            for (const int i : selection) {
                if (i >= 0 && static_cast<std::size_t>(i) < map.objects.size()) {
                    selected_ids += (selected_ids.empty() ? "" : ",") +
                                    net::json_quote(map.objects[static_cast<std::size_t>(i)].id);
                }
            }
            return std::format(
                R"({{"ok":true,"map":{},"dirty":{},"objects":{},"selection":[{}],"status":{},"inspector":{}}})",
                net::json_quote(current_map_path), dirty ? "true" : "false", map.objects.size(),
                selected_ids, net::json_quote(status), model_inspector.describe());
        }
        if (cmd == "objects") {
            std::string out = R"({"ok":true,"objects":[)";
            for (std::size_t i = 0; i < map.objects.size(); ++i) {
                const auto& o = map.objects[i];
                out += std::format(
                    R"({}{{"id":{},"kind":{},"name":{},"pos":[{:.1f},{:.1f},{:.1f}],"size":[{:.1f},{:.1f},{:.1f}],"material":{}}})",
                    i ? "," : "", net::json_quote(o.id),
                    net::json_quote(editor::object_kind_name(o.kind)), net::json_quote(o.name), o.x,
                    o.y, o.z, o.w, o.d, o.h, net::json_quote(o.material));
            }
            return out + "]}";
        }
        if (cmd == "inspect") {
            hub_state.open = false;
            std::string inspect_status;
            model_inspector.open(arg, renderer, inspect_status);
            return model_inspector.is_open()
                       ? R"({"ok":true,"inspector":)" + model_inspector.describe() + "}"
                       : fail(inspect_status);
        }
        if (cmd == "clip") {
            return model_inspector.select_clip(arg)
                       ? R"({"ok":true,"inspector":)" + model_inspector.describe() + "}"
                       : fail("no clip " + arg);
        }
        if (cmd == "time") {
            model_inspector.set_time(std::strtof(arg.c_str(), nullptr));
            return R"({"ok":true,"inspector":)" + model_inspector.describe() + "}";
        }
        if (cmd == "play" || cmd == "pause") {
            model_inspector.set_playing(cmd == "play");
            return R"({"ok":true})";
        }
        if (cmd == "select") {
            selection.clear();
            selected = -1;
            for (std::size_t i = 0; i < map.objects.size(); ++i) {
                if (map.objects[i].id == arg) {
                    selection.push_back(static_cast<int>(i));
                    selected = static_cast<int>(i);
                }
            }
            return selected >= 0 ? R"({"ok":true})" : fail("no object " + arg);
        }
        if (cmd == "open") {
            load_from(arg);
            return current_map_path == arg
                       ? R"({"ok":true,"status":)" + net::json_quote(status) + "}"
                       : fail(status);
        }
        if (cmd == "save") {
            save_current();
            return dirty ? fail(status) : R"({"ok":true,"status":)" + net::json_quote(status) + "}";
        }
        if (cmd == "show") { // show <movement_lab|weapon_maker>
            if (arg == "movement_lab") {
                show_movement_lab = true;
            } else if (arg == "weapon_maker") {
                show_weapon_editor = true;
            } else {
                return fail("panels: movement_lab weapon_maker");
            }
            return R"({"ok":true})";
        }
        if (cmd == "quit") {
            running = false;
            return R"({"ok":true})";
        }
        return fail(
            "commands: state objects inspect clip time play pause select open save show quit");
    };

    while (running) {
        control.poll(control_handler);
        InputFrame frame;
        if (!platform.poll(frame)) {
            break;
        }

        if (!renderer.begin_ui_frame()) {
            (void)renderer.draw(0.05f, 0.06f, 0.08f);
            continue;
        }

        ImGuiIO& io = ImGui::GetIO();
        if (file_dialog && file_dialog->complete.load(std::memory_order_acquire)) {
            std::string selected_path;
            bool canceled = false;
            bool failed = false;
            {
                std::lock_guard lock(file_dialog->mutex);
                selected_path = file_dialog->path;
                canceled = file_dialog->canceled;
                failed = file_dialog->failed;
            }
            if (!selected_path.empty()) {
                switch (pending_file_action) {
                case FileAction::open_map:
                    load_from(selected_path);
                    break;
                case FileAction::save_map_as:
                    save_to(selected_path);
                    break;
                case FileAction::open_weapon: {
                    std::string load_error;
                    if (editor::load_weapon(selected_path, weapon, load_error)) {
                        current_weapon_path = selected_path;
                        hub_state.open = false;
                        status = "Loaded " + selected_path;
                    } else {
                        status = "Weapon load failed: " + load_error;
                    }
                    break;
                }
                case FileAction::save_weapon_as: {
                    std::string save_error;
                    if (editor::save_weapon(selected_path, weapon, save_error)) {
                        current_weapon_path = selected_path;
                        status = "Saved " + selected_path;
                    } else {
                        status = "Weapon save failed: " + save_error;
                    }
                    break;
                }
                case FileAction::import_asset: {
                    std::string imported_path;
                    std::string import_error;
                    if (editor::import_asset(selected_path, "assets/imported", imported_path,
                                             import_error)) {
                        asset_database.refresh();
                        status = "Imported " + imported_path;
                        hub_state.open = false;
                    } else {
                        status = "Import failed: " + import_error;
                    }
                    break;
                }
                case FileAction::none:
                    break;
                }
            } else if (failed) {
                status = std::string{"File dialog failed: "} + SDL_GetError();
            } else if (canceled) {
                status = "File dialog canceled.";
            }
            file_dialog.reset();
            pending_file_action = FileAction::none;
        }

        const std::string window_title =
            std::string{"Wrench (Briscard) — "} + (dirty ? "*" : "") + current_map_path;
        if (window_title != last_window_title) {
            platform.set_title(window_title);
            last_window_title = window_title;
        }

        autosave_timer += static_cast<double>(io.DeltaTime);
        if (autosave_timer >= 60.0 && dirty && !map.objects.empty()) {
            std::string autosave_error;
            if (editor::save_map(kAutosavePath, map, autosave_error)) {
                log::info("Autosaved {}", kAutosavePath);
            } else {
                log::warn("Autosave failed: {}", autosave_error);
            }
            autosave_timer = 0.0;
        }
        if (!io.WantTextInput) {
            const bool ctrl = io.KeyCtrl;
            const bool shift = io.KeyShift;
            if (ImGui::IsKeyPressed(ImGuiKey_F3)) {
                show_3d_preview = !show_3d_preview;
                map_preview_dirty = true;
                gizmo_axis = 0;
                gizmo_dragging = false;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_F4)) {
                show_3d_preview = true;
                first_person_view = true;
                first_person_escape_released = false;
                map_preview_dirty = true;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_F5)) {
                show_3d_preview = true;
                first_person_view = false;
                first_person_mouse_captured = false;
                set_relative_mouse(false);
                map_preview_dirty = true;
            }
            if (ctrl && ImGui::IsKeyPressed(ImGuiKey_N)) {
                push_undo("New map");
                map = editor::WrenchMap{};
                editor::ensure_document_ids(map);
                current_map_path = "assets/maps/untitled.wmap";
                selection.clear();
                selected = -1;
                dirty = true;
                status = "New empty map.";
            }
            if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S)) {
                if (shift) {
                    begin_file_dialog(FileAction::save_map_as);
                } else {
                    save_current();
                }
            }
            if (ctrl && ImGui::IsKeyPressed(ImGuiKey_O)) {
                if (shift) {
                    begin_file_dialog(FileAction::open_map);
                } else {
                    load_current();
                }
            }
            if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z)) {
                if (shift) {
                    redo();
                } else {
                    undo();
                }
            }
            if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y)) {
                redo();
            }
            if (ctrl && ImGui::IsKeyPressed(ImGuiKey_C)) {
                copy_selected();
            }
            if (ctrl && ImGui::IsKeyPressed(ImGuiKey_V)) {
                paste_clipboard();
            }
            if (ctrl && ImGui::IsKeyPressed(ImGuiKey_D)) {
                duplicate_selected();
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Delete)) {
                delete_selected();
            }
            if (ImGui::IsKeyPressed(ImGuiKey_G)) {
                snap_enabled = !snap_enabled;
                status = snap_enabled ? "Grid snap on." : "Grid snap off.";
            }
            if (ImGui::IsKeyPressed(ImGuiKey_1)) {
                tool = Tool::select;
            }
            if (!ctrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_V)) {
                tool = Tool::vertex;
            }
            if (!ctrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_X)) {
                tool = Tool::clip;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_2)) {
                tool = Tool::brush;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_3)) {
                tool = Tool::terrorist_spawn;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_4)) {
                tool = Tool::counter_spawn;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_5)) {
                tool = Tool::bombsite_a;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_6)) {
                tool = Tool::bombsite_b;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_7)) {
                tool = Tool::buyzone;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_8)) {
                tool = Tool::light;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_9)) {
                tool = Tool::prop;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_0)) {
                tool = Tool::bot_spawn;
            }
        }

        const ImVec2 display = ImGui::GetIO().DisplaySize;
        if (hub_state.open) {
            first_person_mouse_captured = false;
            set_relative_mouse(false);
        }

        if (ImGui::BeginMainMenuBar()) {
            if (ImGui::BeginMenu("File")) {
                if (ImGui::MenuItem(ICON_NEW " New Map", "Ctrl+N")) {
                    push_undo("New map");
                    map = editor::WrenchMap{};
                    editor::ensure_document_ids(map);
                    current_map_path = "assets/maps/untitled.wmap";
                    selection.clear();
                    selected = -1;
                    dirty = true;
                    status = "New empty map.";
                    center_pending = true;
                }
                if (ImGui::MenuItem(ICON_OPEN " Open Map...", "Ctrl+Shift+O")) {
                    begin_file_dialog(FileAction::open_map);
                }
                if (ImGui::MenuItem("Open Map", "Ctrl+O")) {
                    load_current();
                }
                if (ImGui::MenuItem(ICON_SAVE " Save Map", "Ctrl+S")) {
                    save_current();
                }
                if (ImGui::MenuItem("Save Map As...", "Ctrl+Shift+S")) {
                    begin_file_dialog(FileAction::save_map_as);
                }
                if (ImGui::MenuItem(ICON_IMPORT " Import Asset...")) {
                    begin_file_dialog(FileAction::import_asset);
                }
                if (ImGui::MenuItem(ICON_HOME " Project Hub...")) {
                    hub_state.open = true;
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Exit")) {
                    running = false;
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Edit")) {
                if (ImGui::MenuItem(ICON_UNDO " Undo", "Ctrl+Z")) {
                    undo();
                }
                if (ImGui::MenuItem(ICON_REDO " Redo", "Ctrl+Y")) {
                    redo();
                }
                ImGui::Separator();
                if (ImGui::MenuItem(ICON_COPY " Copy", "Ctrl+C")) {
                    copy_selected();
                }
                if (ImGui::MenuItem(ICON_PASTE " Paste", "Ctrl+V")) {
                    paste_clipboard();
                }
                if (ImGui::MenuItem("Duplicate", "Ctrl+D")) {
                    duplicate_selected();
                }
                if (ImGui::MenuItem(ICON_DELETE " Delete", "Del")) {
                    delete_selected();
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("View")) {
                if (ImGui::MenuItem(ICON_FIRST_PERSON " First Person View", "F4",
                                    show_3d_preview && first_person_view)) {
                    show_3d_preview = true;
                    first_person_view = true;
                    map_preview_dirty = true;
                }
                if (ImGui::MenuItem(ICON_FLY " 3D Fly View", "F5",
                                    show_3d_preview && !first_person_view)) {
                    show_3d_preview = true;
                    first_person_view = false;
                    map_preview_dirty = true;
                }
                if (ImGui::MenuItem(ICON_TOP_VIEW " 2D Top View", "F3", !show_3d_preview)) {
                    show_3d_preview = false;
                    set_relative_mouse(false);
                }
                if (ImGui::MenuItem("Grid Snap", "G", snap_enabled)) {
                    snap_enabled = !snap_enabled;
                }
                if (ImGui::MenuItem(ICON_OUTLINER " Outliner", nullptr, show_outliner)) {
                    show_outliner = !show_outliner;
                }
                if (ImGui::MenuItem(ICON_LAYERS " Reset Layout")) {
                    reset_layout = true;
                }
                if (ImGui::MenuItem(ICON_IMAGE " Asset Browser", nullptr, show_asset_browser)) {
                    show_asset_browser = !show_asset_browser;
                }
                if (ImGui::MenuItem("Zoom In")) {
                    pixels_per_unit = std::clamp(pixels_per_unit * 1.2f, 0.15f, 4.0f);
                }
                if (ImGui::MenuItem("Zoom Out")) {
                    pixels_per_unit = std::clamp(pixels_per_unit * 0.8f, 0.15f, 4.0f);
                }
                if (ImGui::MenuItem("Center View")) {
                    center_pending = true;
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Map")) {
                if (ImGui::MenuItem("New Blockout Template")) {
                    push_undo("New blockout template");
                    map = make_blockout_template();
                    editor::ensure_document_ids(map);
                    current_map_path = kMapPath;
                    selection.clear();
                    selected = -1;
                    dirty = true;
                    status = "Created a two-bombsite blockout template.";
                    center_pending = true;
                }
                if (ImGui::MenuItem(ICON_OK " Validate Map")) {
                    validate_current();
                }
                if (ImGui::MenuItem(ICON_PLAY " Playtest Map")) {
                    playtest_current();
                }
                if (ImGui::MenuItem("Compile Map")) {
                    save_current();
                    std::filesystem::path compiled_path{current_map_path};
                    compiled_path.replace_extension(".osmap");
                    std::string compile_error;
                    if (editor::write_compiled_document(compiled_path.string(), map,
                                                        compile_error)) {
                        status = "Compiled " + compiled_path.string();
                    } else {
                        status = "Compile failed: " + compile_error;
                    }
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Hollow Selected Brushes")) {
                    hollow_selected();
                }
                if (ImGui::MenuItem("Subtract Selected Brushes")) {
                    subtract_selected();
                }
                if (ImGui::MenuItem("Create Prefab from Selection")) {
                    create_prefab_from_selection();
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Tools")) {
                if (ImGui::MenuItem("Movement Lab", nullptr, show_movement_lab)) {
                    show_movement_lab = !show_movement_lab;
                }
                if (ImGui::MenuItem(ICON_WRENCH " Weapon Maker", nullptr, show_weapon_editor)) {
                    show_weapon_editor = !show_weapon_editor;
                }
                if (ImGui::MenuItem("Save Weapon")) {
                    std::string save_error;
                    if (editor::save_weapon(current_weapon_path, weapon, save_error)) {
                        status = std::string{"Saved "} + current_weapon_path;
                    } else {
                        status = "Weapon save failed: " + save_error;
                    }
                }
                if (ImGui::MenuItem("Save Weapon As...")) {
                    begin_file_dialog(FileAction::save_weapon_as);
                }
                if (ImGui::MenuItem("Open Weapon...")) {
                    begin_file_dialog(FileAction::open_weapon);
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Help")) {
                if (ImGui::MenuItem("Shortcuts")) {
                    show_help = true;
                }
                ImGui::EndMenu();
            }
            ImGui::EndMainMenuBar();
        }

        const float status_height = ImGui::GetTextLineHeightWithSpacing() + 8.0f;
        const float right_width = 340.0f;
        toolbar.view_2d = !show_3d_preview;
        toolbar.view_3d = show_3d_preview && !first_person_view;
        toolbar.view_first_person = show_3d_preview && first_person_view;
        toolbar.snap = snap_enabled;
        editor::draw_toolbar(toolbar);
        if (toolbar.action != editor::ToolbarAction::none) {
            switch (toolbar.action) {
            case editor::ToolbarAction::save:
                save_current();
                break;
            case editor::ToolbarAction::open:
                load_current();
                break;
            case editor::ToolbarAction::undo:
                undo();
                break;
            case editor::ToolbarAction::redo:
                redo();
                break;
            case editor::ToolbarAction::view_2d:
                show_3d_preview = false;
                break;
            case editor::ToolbarAction::view_3d:
                show_3d_preview = true;
                first_person_view = false;
                map_preview_dirty = true;
                break;
            case editor::ToolbarAction::view_first_person:
                show_3d_preview = true;
                first_person_view = true;
                map_preview_dirty = true;
                break;
            case editor::ToolbarAction::snap:
                snap_enabled = !snap_enabled;
                break;
            case editor::ToolbarAction::validate:
                validate_current();
                break;
            case editor::ToolbarAction::playtest:
                playtest_current();
                break;
            case editor::ToolbarAction::none:
                break;
            }
        }
        // The dock host must stay transparent: the 3D scene is drawn behind all UI.
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4{0, 0, 0, 0});
        ImGui::PushStyleColor(ImGuiCol_DockingEmptyBg, ImVec4{0, 0, 0, 0});
        const ImGuiID dock_id =
            ImGui::DockSpaceOverViewport(ImGui::GetID("WrenchDock"), ImGui::GetMainViewport(),
                                         ImGuiDockNodeFlags_PassthruCentralNode);
        ImGui::PopStyleColor(2);
        editor::build_default_layout(dock_id, reset_layout);
        reset_layout = false;
        constexpr ImGuiWindowFlags kPanelFlags = ImGuiWindowFlags_NoCollapse;
        const bool ui_locked = show_3d_preview && first_person_view && first_person_mouse_captured;

        // Left tools.
        ImGui::Begin(ICON_SELECT " Tools###Tools", nullptr, kPanelFlags);
        ImGui::BeginDisabled(ui_locked);
        auto tool_button = [&](const char* icon, const char* label, Tool value,
                               const char* shortcut) {
            if (tool_row(icon, label, shortcut, tool == value)) {
                tool = value;
            }
        };

        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {editor::theme::space_s, 2.0f});
        panel_caption("SELECT");
        tool_button(ICON_SELECT, "Select", Tool::select, "1");

        panel_caption("BRUSH");
        tool_button(ICON_BLOCK, "Block", Tool::brush, "2");
        tool_button(ICON_VERTEX, "Vertex Edit", Tool::vertex, "Shift+V");
        tool_button(ICON_CLIP, "Clip", Tool::clip, "Shift+X");

        panel_caption("ENTITY");
        tool_button(ICON_ATTACKER, "Attacker Spawn", Tool::terrorist_spawn, "3");
        tool_button(ICON_DEFENDER, "Defender Spawn", Tool::counter_spawn, "4");
        tool_button(ICON_BOMBSITE, "Bombsite A", Tool::bombsite_a, "5");
        tool_button(ICON_BOMBSITE, "Bombsite B", Tool::bombsite_b, "6");
        tool_button(ICON_BUYZONE, "Buy Zone", Tool::buyzone, "7");
        tool_button(ICON_LIGHT, "Light", Tool::light, "8");
        tool_button(ICON_PROP, "Prop", Tool::prop, "9");
        tool_button(ICON_BOT, "Practice Bot", Tool::bot_spawn, "0");
        ImGui::PopStyleVar();

        panel_caption("VIEW");
        if (ImGui::Checkbox("3D view (F3)", &show_3d_preview)) {
            map_preview_dirty = true;
        }
        ImGui::Checkbox(ICON_SNAP " Snap to grid (G)", &snap_enabled);
        ImGui::DragFloat("Grid size", &snap_size, 1.0f, 1.0f, 256.0f);
        ImGui::SliderFloat("Zoom", &pixels_per_unit, 0.15f, 4.0f, "%.2f px/u");
        if (ImGui::Button(ICON_CENTER " Center View", {-1, 0})) {
            center_pending = true;
        }
        panel_caption("MAP");
        if (ImGui::Button(ICON_NEW " New Blockout Template", {-1, 0})) {
            push_undo();
            map = make_blockout_template();
            selection.clear();
            selected = -1;
            status = "Created a two-bombsite blockout template.";
            center_pending = true;
        }
        if (ImGui::Button(ICON_WRENCH " Weapon Maker", {-1, 0})) {
            show_weapon_editor = !show_weapon_editor;
        }
        ImGui::EndDisabled();
        ImGui::End();

        // Center canvas.
        ImGuiWindowFlags viewport_flags = ImGuiWindowFlags_NoCollapse |
                                          ImGuiWindowFlags_NoScrollbar |
                                          ImGuiWindowFlags_NoScrollWithMouse;
        if (show_3d_preview) {
            viewport_flags |= ImGuiWindowFlags_NoBackground;
        }
        const char* viewport_title =
            !show_3d_preview
                ? ICON_TOP_VIEW " Viewport — 2D Top (XY)###Viewport"
                : (first_person_view ? ICON_FIRST_PERSON " Viewport — First Person###Viewport"
                                     : ICON_FLY " Viewport — 3D Fly###Viewport");
        // Docked windows still paint WindowBg; make it clear so the 3D scene behind shows through.
        ImGui::PushStyleColor(ImGuiCol_WindowBg, show_3d_preview
                                                     ? ImVec4{0, 0, 0, 0}
                                                     : ImGui::GetStyleColorVec4(ImGuiCol_WindowBg));
        ImGui::PushStyleColor(ImGuiCol_DockingEmptyBg, ImVec4{0, 0, 0, 0});
        ImGui::Begin(viewport_title, nullptr, viewport_flags);
        ImGui::PopStyleColor(2);
        if (show_3d_preview) {
            const ImVec2 viewport_origin = ImGui::GetCursorScreenPos();
            const ImVec2 viewport_size = ImGui::GetContentRegionAvail();
            const bool viewport_hovered = ImGui::IsWindowHovered();
            if (gizmo_axis != 0 && (selection.size() != 1 || selected < 0 ||
                                    selected >= static_cast<int>(map.objects.size()))) {
                gizmo_axis = 0;
                gizmo_dragging = false;
            }
            Vec3 center{};
            float radius = 1024.0f;
            editor_map_bounds(map, center, radius);

            if (first_person_view && (map_preview_dirty || !first_person_initialized)) {
                const maps::RuntimeMap runtime = runtime_map_from_editor(map);
                first_person_world.clear_boxes();
                for (const maps::MapBrush& brush : runtime.brushes) {
                    maps::add_brush_to_collision(first_person_world, brush);
                }
                if (!first_person_initialized) {
                    const maps::MapSpawn* spawn = nullptr;
                    if (!runtime.terrorist_spawns.empty()) {
                        spawn = &runtime.terrorist_spawns.front();
                    } else if (!runtime.counter_terrorist_spawns.empty()) {
                        spawn = &runtime.counter_terrorist_spawns.front();
                    }
                    first_person_state = MovementState{};
                    if (spawn != nullptr) {
                        first_person_state.position = spawn->position;
                        first_person_yaw = spawn->angle;
                    } else {
                        first_person_state.position = {center.x, center.y, center.z + 64.0f};
                        first_person_yaw = 0.0f;
                    }
                    first_person_state.grounded = false;
                    first_person_pitch = 0.0f;
                    first_person_accumulator = 0.0;
                    first_person_initialized = true;
                    log::info("First-person spawn: ({:.1f}, {:.1f}, {:.1f}), yaw {:.1f}",
                              first_person_state.position.x, first_person_state.position.y,
                              first_person_state.position.z, first_person_yaw);
                }
                first_person_world_dirty = false;
            }

            if (map_preview_dirty) {
                std::size_t map_hash = editor_map_hash(map);
                for (std::size_t i = 0; i < kind_visible.size(); ++i) {
                    if (!kind_visible[i]) {
                        map_hash ^= 0x9e3779b97f4a7c15ull * (i + 1);
                    }
                }
                if (map_hash != uploaded_map_hash) {
                    editor::WrenchMap visible_map = map;
                    visible_map.objects.erase(std::remove_if(visible_map.objects.begin(),
                                                             visible_map.objects.end(),
                                                             [&](const editor::MapObject& object) {
                                                                 return !object_visible(object);
                                                             }),
                                              visible_map.objects.end());
                    upload_editor_map(renderer, visible_map);
                    uploaded_map_hash = map_hash;
                }
                map_preview_dirty = false;
            }

            Vec3 eye{};
            float camera_yaw = 0.0f;
            float camera_pitch = 0.0f;
            bool capture_started_this_frame = false;
            if (first_person_view) {
                if (hub_state.open || file_dialog) {
                    first_person_mouse_captured = false;
                } else if (!first_person_mouse_captured && !first_person_escape_released) {
                    first_person_mouse_captured = true;
                    status = "Mouse captured. Press Esc to release.";
                }
                if (first_person_mouse_captured && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                    first_person_mouse_captured = false;
                    first_person_escape_released = true;
                    status = "Mouse released. Right-click the viewport to capture again.";
                }
                if (!first_person_mouse_captured && viewport_hovered &&
                    ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    first_person_mouse_captured = true;
                    first_person_escape_released = false;
                    capture_started_this_frame = true;
                    status = "Mouse captured. Press Esc to release.";
                }
                if (first_person_mouse_captured && !relative_mouse_active) {
                    if (auto* window = static_cast<SDL_Window*>(platform.native_window())) {
                        int window_width = 0;
                        int window_height = 0;
                        SDL_GetWindowSize(window, &window_width, &window_height);
                        SDL_WarpMouseInWindow(window, static_cast<float>(window_width) * 0.5f,
                                              static_cast<float>(window_height) * 0.5f);
                    }
                }
                set_relative_mouse(first_person_mouse_captured);
                if (first_person_mouse_captured) {
                    constexpr float look_sensitivity = 0.14f;
                    first_person_yaw -= frame.mouse_dx * look_sensitivity;
                    first_person_pitch = std::clamp(
                        first_person_pitch - frame.mouse_dy * look_sensitivity, -89.0f, 89.0f);
                }
                const bool can_move = !hub_state.open && !io.WantTextInput &&
                                      (viewport_hovered || first_person_mouse_captured);
                first_person_accumulator += std::min(static_cast<double>(io.DeltaTime), 0.1);
                const float dt = first_person_movement.rules().fixed_dt;
                int steps = 0;
                while (first_person_accumulator >= dt && steps < 8) {
                    MovementInput input;
                    if (can_move) {
                        input.wish_dir = wish_dir_from_input(frame, first_person_yaw);
                        input.jump = frame.jump.down;
                        input.crouch = frame.crouch.down;
                        input.walk = frame.walk.down;
                    }
                    first_person_state =
                        first_person_movement.step(first_person_state, input, first_person_world)
                            .state;
                    first_person_accumulator -= dt;
                    ++steps;
                }
                eye = first_person_state.position;
                eye.z += first_person_movement.eye_height(first_person_state);
                camera_yaw = first_person_yaw;
                camera_pitch = first_person_pitch;
            } else {
                if (!fly_initialized) {
                    fly_position = center + Vec3{-radius * 0.85f, -radius * 1.05f, radius * 0.65f};
                    const Vec3 look = normalized(center - fly_position);
                    fly_yaw = std::atan2(look.y, look.x) * 180.0f / kPi;
                    fly_pitch = std::asin(std::clamp(look.z, -1.0f, 1.0f)) * 180.0f / kPi;
                    fly_initialized = true;
                }
                if (!hub_state.open && viewport_hovered &&
                    ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                    fly_navigating = true;
                }
                if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
                    fly_navigating = false;
                }
                set_relative_mouse(fly_navigating);
                if (fly_navigating) {
                    constexpr float look_sensitivity = 0.14f;
                    fly_yaw -= frame.mouse_dx * look_sensitivity;
                    fly_pitch =
                        std::clamp(fly_pitch - frame.mouse_dy * look_sensitivity, -89.0f, 89.0f);
                }
                if (viewport_hovered && io.MouseWheel != 0.0f) {
                    fly_speed = std::clamp(fly_speed * (io.MouseWheel > 0.0f ? 1.15f : 0.87f),
                                           50.0f, 20000.0f);
                }
                const float yaw = fly_yaw * kPi / 180.0f;
                const float pitch = fly_pitch * kPi / 180.0f;
                const Vec3 forward{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw),
                                   std::sin(pitch)};
                const Vec3 right = normalized(cross(forward, {0.0f, 0.0f, 1.0f}));
                if (ImGui::IsKeyPressed(ImGuiKey_F) && selected >= 0 &&
                    selected < static_cast<int>(map.objects.size())) {
                    const editor::MapObject& object =
                        map.objects[static_cast<std::size_t>(selected)];
                    const Aabb bounds = object_bounds(object);
                    const Vec3 target = (bounds.min + bounds.max) * 0.5f;
                    const float focus_radius = std::max(length(bounds.max - bounds.min), 128.0f);
                    fly_position = target - forward * focus_radius * 2.0f;
                }
                if (fly_navigating && !io.WantTextInput) {
                    const float boost = io.KeyShift ? 4.0f : (io.KeyCtrl ? 0.25f : 1.0f);
                    const float distance = fly_speed * boost * static_cast<float>(io.DeltaTime);
                    if (ImGui::IsKeyDown(ImGuiKey_W)) {
                        fly_position += forward * distance;
                    }
                    if (ImGui::IsKeyDown(ImGuiKey_S)) {
                        fly_position -= forward * distance;
                    }
                    if (ImGui::IsKeyDown(ImGuiKey_D)) {
                        fly_position += right * distance;
                    }
                    if (ImGui::IsKeyDown(ImGuiKey_A)) {
                        fly_position -= right * distance;
                    }
                    if (ImGui::IsKeyDown(ImGuiKey_E)) {
                        fly_position.z += distance;
                    }
                    if (ImGui::IsKeyDown(ImGuiKey_Q)) {
                        fly_position.z -= distance;
                    }
                }
                eye = fly_position;
                camera_yaw = fly_yaw;
                camera_pitch = fly_pitch;
            }

            const float yaw = camera_yaw * kPi / 180.0f;
            const float pitch = camera_pitch * kPi / 180.0f;
            const Vec3 direction{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw),
                                 std::sin(pitch)};
            const Vec3 right = normalized(cross(direction, {0.0f, 0.0f, 1.0f}));
            const Vec3 up = normalized(cross(right, direction));
            RenderCamera camera;
            camera.position = eye;
            camera.yaw_degrees = camera_yaw;
            camera.pitch_degrees = camera_pitch;
            camera.fov_degrees = 90.0f;
            renderer.set_camera(camera);
            renderer.set_scene_visible(true);
            renderer.set_viewmodel_visible(false);

            const float aspect = viewport_size.x / std::max(1.0f, viewport_size.y);
            const float tan_half = std::tan(45.0f * kPi / 180.0f);
            const auto project = [&](const Vec3& point) {
                const Vec3 rel = point - eye;
                const float depth = dot(rel, direction);
                if (depth <= 0.01f) {
                    return ImVec2{-10000.0f, -10000.0f};
                }
                const float ndc_x = dot(rel, right) / (depth * tan_half * aspect);
                const float ndc_y = dot(rel, up) / (depth * tan_half);
                return ImVec2{viewport_origin.x + (ndc_x * 0.5f + 0.5f) * viewport_size.x,
                              viewport_origin.y + (0.5f - ndc_y * 0.5f) * viewport_size.y};
            };
            const auto distance_to_segment = [](ImVec2 point, ImVec2 a, ImVec2 b) {
                const ImVec2 ab{b.x - a.x, b.y - a.y};
                const ImVec2 ap{point.x - a.x, point.y - a.y};
                const float length_sq = ab.x * ab.x + ab.y * ab.y;
                if (length_sq <= 0.0001f) {
                    return std::hypot(ap.x, ap.y);
                }
                const float t = std::clamp((ap.x * ab.x + ap.y * ab.y) / length_sq, 0.0f, 1.0f);
                return std::hypot(ap.x - ab.x * t, ap.y - ab.y * t);
            };

            const bool can_gizmo =
                selection.size() == 1 && selected >= 0 &&
                selected < static_cast<int>(map.objects.size()) &&
                object_visible(map.objects[static_cast<std::size_t>(selected)]) &&
                !object_locked(map.objects[static_cast<std::size_t>(selected)]);
            ImVec2 gizmo_origin_screen{};
            ImVec2 gizmo_axis_screen[3]{};
            if (can_gizmo) {
                const editor::MapObject& object = map.objects[static_cast<std::size_t>(selected)];
                const Vec3 origin{object.x, object.y, object.z};
                gizmo_origin_screen = project(origin);
                const Vec3 axes[3] = {
                    {64.0f, 0.0f, 0.0f}, {0.0f, 64.0f, 0.0f}, {0.0f, 0.0f, 64.0f}};
                const ImU32 colors[3] = {editor::theme::axis_x, editor::theme::axis_y,
                                         editor::theme::axis_z};
                ImDrawList* draw = ImGui::GetWindowDrawList();
                for (int axis = 0; axis < 3; ++axis) {
                    gizmo_axis_screen[axis] = project(origin + axes[axis]);
                    if (gizmo_axis_screen[axis].x < -9000.0f) {
                        continue;
                    }
                    draw->AddLine(gizmo_origin_screen, gizmo_axis_screen[axis], colors[axis], 3.0f);
                    draw->AddCircleFilled(gizmo_axis_screen[axis], 4.0f, colors[axis]);
                }
            }

            if (gizmo_dragging && gizmo_axis != 0) {
                const float axis_pixels =
                    std::hypot(gizmo_drag_axis_screen.x, gizmo_drag_axis_screen.y);
                if (axis_pixels > 0.5f) {
                    const ImVec2 mouse_delta{io.MousePos.x - gizmo_drag_mouse.x,
                                             io.MousePos.y - gizmo_drag_mouse.y};
                    const float along = (mouse_delta.x * gizmo_drag_axis_screen.x +
                                         mouse_delta.y * gizmo_drag_axis_screen.y) /
                                        axis_pixels;
                    const float world_delta = along * (64.0f / axis_pixels);
                    editor::MapObject& object = map.objects[static_cast<std::size_t>(selected)];
                    float x = gizmo_start_object[0];
                    float y = gizmo_start_object[1];
                    float z = gizmo_start_object[2];
                    if (gizmo_axis == 1) {
                        x += world_delta;
                    } else if (gizmo_axis == 2) {
                        y += world_delta;
                    } else {
                        z += world_delta;
                    }
                    object.x = snap_enabled ? snap_value(x) : x;
                    object.y = snap_enabled ? snap_value(y) : y;
                    object.z = snap_enabled ? snap_value(z) : z;
                    status = "Moved object on " +
                             std::string(gizmo_axis == 1   ? "X"
                                         : gizmo_axis == 2 ? "Y"
                                                           : "Z") +
                             " axis.";
                }
                if (!io.MouseDown[0]) {
                    gizmo_dragging = false;
                    gizmo_axis = 0;
                }
            } else if (!capture_started_this_frame &&
                       !(first_person_view && first_person_mouse_captured) && viewport_hovered &&
                       ImGui::IsMouseClicked(ImGuiMouseButton_Left) && viewport_size.x > 1.0f &&
                       viewport_size.y > 1.0f) {
                int hit_axis = 0;
                if (can_gizmo) {
                    float best_distance = 8.0f;
                    for (int axis = 0; axis < 3; ++axis) {
                        if (gizmo_axis_screen[axis].x < -9000.0f) {
                            continue;
                        }
                        const float distance = distance_to_segment(io.MousePos, gizmo_origin_screen,
                                                                   gizmo_axis_screen[axis]);
                        if (distance < best_distance) {
                            best_distance = distance;
                            hit_axis = axis + 1;
                        }
                    }
                }
                if (hit_axis != 0) {
                    const editor::MapObject& object =
                        map.objects[static_cast<std::size_t>(selected)];
                    push_undo();
                    gizmo_axis = hit_axis;
                    gizmo_dragging = true;
                    gizmo_start_object[0] = object.x;
                    gizmo_start_object[1] = object.y;
                    gizmo_start_object[2] = object.z;
                    gizmo_drag_mouse = io.MousePos;
                    gizmo_drag_axis_screen = {
                        gizmo_axis_screen[hit_axis - 1].x - gizmo_origin_screen.x,
                        gizmo_axis_screen[hit_axis - 1].y - gizmo_origin_screen.y};
                    status = "Dragging transform axis.";
                } else {
                    const float ndc_x =
                        ((io.MousePos.x - viewport_origin.x) / viewport_size.x) * 2.0f - 1.0f;
                    const float ndc_y =
                        1.0f - ((io.MousePos.y - viewport_origin.y) / viewport_size.y) * 2.0f;
                    const Vec3 ray_direction = normalized(
                        direction + right * (ndc_x * tan_half * aspect) + up * (ndc_y * tan_half));
                    const int hit =
                        pick_object(map, eye, ray_direction, [&](const editor::MapObject& object) {
                            return object_visible(object) && !object_locked(object);
                        });
                    const bool additive = io.KeyShift || io.KeyCtrl;
                    if (hit >= 0) {
                        toggle_selection(hit, additive, io.KeyCtrl);
                    } else if (!additive) {
                        clear_selection();
                    }
                    status = selection.empty()
                                 ? "3D selection cleared."
                                 : std::to_string(selection.size()) + " object(s) selected in 3D.";
                }
            }

            ImGui::SetCursorPos({12.0f, 28.0f});
            if (first_person_view) {
                ImGui::TextColored(editor::theme::vec(editor::theme::text_muted),
                                   first_person_mouse_captured
                                       ? "First Person — mouse captured, Esc releases; WASD move, "
                                         "Space jump, Ctrl crouch, Shift walk"
                                       : "First Person — left-click viewport to capture mouse; "
                                         "Esc releases");
                ImGui::Text("Objects: %d | Spawn X %.0f Y %.0f Z %.0f",
                            static_cast<int>(map.objects.size()), first_person_state.position.x,
                            first_person_state.position.y, first_person_state.position.z);
                if (!hub_state.open) {
                    ImDrawList* draw = ImGui::GetWindowDrawList();
                    const ImVec2 crosshair{viewport_origin.x + viewport_size.x * 0.5f,
                                           viewport_origin.y + viewport_size.y * 0.5f};
                    draw->AddLine({crosshair.x - 7.0f, crosshair.y},
                                  {crosshair.x + 7.0f, crosshair.y},
                                  editor::theme::rgb(0xFFFFFF, 200), 1.5f);
                    draw->AddLine({crosshair.x, crosshair.y - 7.0f},
                                  {crosshair.x, crosshair.y + 7.0f},
                                  editor::theme::rgb(0xFFFFFF, 200), 1.5f);
                }
            } else {
                ImGui::TextColored(editor::theme::vec(editor::theme::text_muted),
                                   "3D Fly — RMB look + WASD, Q/E down/up, Shift boost, wheel "
                                   "speed, F focus");
                ImGui::Text("Objects: %d | Speed: %.0f | LMB select / gizmo",
                            static_cast<int>(map.objects.size()), fly_speed);
            }
        } else {
            first_person_mouse_captured = false;
            set_relative_mouse(false);
            renderer.set_scene_visible(false);
            const ImVec2 canvas_origin = ImGui::GetCursorScreenPos();

            const ImVec2 canvas_size = ImGui::GetContentRegionAvail();
            if (center_pending && canvas_size.x > 64.0f &&
                canvas_size.y > 64.0f) { // docked panels get their size a frame late
                pan = {canvas_size.x * 0.5f, canvas_size.y * 0.5f};
                pixels_per_unit = std::min(canvas_size.x / 2300.0f, canvas_size.y / 1800.0f);
                center_pending = false;
            }
            ImDrawList* draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(canvas_origin,
                                {canvas_origin.x + canvas_size.x, canvas_origin.y + canvas_size.y},
                                editor::theme::bg0);
            draw->PushClipRect(canvas_origin,
                               {canvas_origin.x + canvas_size.x, canvas_origin.y + canvas_size.y},
                               true);

            const bool canvas_hovered = ImGui::IsWindowHovered();
            if (canvas_hovered &&
                (io.MouseDown[2] || (ImGui::IsKeyDown(ImGuiKey_Space) && io.MouseDown[0]))) {
                pan.x += io.MouseDelta.x;
                pan.y += io.MouseDelta.y;
            }
            // Smooth zoom: the wheel sets a target; each frame eases toward it around the
            // point under the cursor (that world point stays fixed on screen).
            static float zoom_target = 0.0f;
            static ImVec2 zoom_anchor{};
            static float zoom_applied = 0.0f;
            if (zoom_target <= 0.0f || pixels_per_unit != zoom_applied) {
                zoom_target = pixels_per_unit; // changed elsewhere (slider, menu, centre view)
            }
            if (canvas_hovered && io.MouseWheel != 0.0f) {
                zoom_target =
                    std::clamp(zoom_target * (io.MouseWheel > 0.0f ? 1.2f : 0.83f), 0.15f, 4.0f);
                zoom_anchor = {io.MousePos.x - canvas_origin.x, io.MousePos.y - canvas_origin.y};
            }
            if (std::abs(zoom_target - pixels_per_unit) > 0.0005f) {
                const float old_scale = pixels_per_unit;
                pixels_per_unit +=
                    (zoom_target - pixels_per_unit) * std::min(1.0f, io.DeltaTime * 16.0f);
                const float world_x = (zoom_anchor.x - pan.x) / old_scale;
                const float world_y = (zoom_anchor.y - pan.y) / old_scale;
                pan.x = zoom_anchor.x - world_x * pixels_per_unit;
                pan.y = zoom_anchor.y - world_y * pixels_per_unit;
            }
            zoom_applied = pixels_per_unit;

            const auto world_to_screen = [&](float x, float y) {
                return ImVec2{canvas_origin.x + pan.x + x * pixels_per_unit,
                              canvas_origin.y + pan.y + y * pixels_per_unit};
            };
            const auto screen_to_world = [&](ImVec2 p) {
                return ImVec2{(p.x - canvas_origin.x - pan.x) / pixels_per_unit,
                              (p.y - canvas_origin.y - pan.y) / pixels_per_unit};
            };

            const ImVec2 mouse_world = screen_to_world(io.MousePos);
            mouse_world_x = mouse_world.x;
            mouse_world_y = mouse_world.y;

            if (ImGui::BeginDragDropTargetCustom(
                    ImRect(canvas_origin, ImVec2{canvas_origin.x + canvas_size.x,
                                                 canvas_origin.y + canvas_size.y}),
                    ImGui::GetID("wrench_2d_canvas"))) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("OS_ASSET_PATH")) {
                    const std::string dropped_path(static_cast<const char*>(payload->Data));
                    const auto it = std::find_if(asset_database.entries().begin(),
                                                 asset_database.entries().end(),
                                                 [&](const editor::AssetEntry& asset) {
                                                     return asset.relative_path == dropped_path;
                                                 });
                    if (it != asset_database.entries().end()) {
                        handle_asset(*it);
                    } else {
                        editor::AssetEntry asset;
                        asset.relative_path = dropped_path;
                        asset.path = dropped_path;
                        asset.kind = editor::AssetDatabase::classify(dropped_path);
                        handle_asset(asset);
                    }
                }
                ImGui::EndDragDropTarget();
            }

            // Grid.
            const float grid = snap_size > 0.0f ? snap_size : 64.0f;
            const ImVec2 world_tl = screen_to_world(canvas_origin);
            const ImVec2 world_br =
                screen_to_world({canvas_origin.x + canvas_size.x, canvas_origin.y + canvas_size.y});
            const int min_x = static_cast<int>(std::floor(world_tl.x / grid));
            const int max_x = static_cast<int>(std::ceil(world_br.x / grid));
            const int min_y = static_cast<int>(std::floor(world_tl.y / grid));
            const int max_y = static_cast<int>(std::ceil(world_br.y / grid));
            for (int i = min_x; i <= max_x; ++i) {
                const ImVec2 a = world_to_screen(i * grid, min_y * grid);
                const ImVec2 b = world_to_screen(i * grid, max_y * grid);
                draw->AddLine(a, b, editor::theme::grid_minor);
            }
            for (int i = min_y; i <= max_y; ++i) {
                const ImVec2 a = world_to_screen(min_x * grid, i * grid);
                const ImVec2 b = world_to_screen(max_x * grid, i * grid);
                draw->AddLine(a, b, editor::theme::grid_minor);
            }
            draw->AddLine(world_to_screen(0, min_y * grid), world_to_screen(0, max_y * grid),
                          editor::theme::axis_y, 1.5f);
            draw->AddLine(world_to_screen(min_x * grid, 0), world_to_screen(max_x * grid, 0),
                          editor::theme::axis_x, 1.5f);

            // Objects.
            for (int i = 0; i < static_cast<int>(map.objects.size()); ++i) {
                const editor::MapObject& object = map.objects[static_cast<std::size_t>(i)];
                if (!object_visible(object)) {
                    continue;
                }
                const bool selected_now = is_selected(i);
                const ImU32 color = kind_color(object.kind, selected_now);
                if (object.kind == editor::ObjectKind::brush && !object.planes.empty()) {
                    std::vector<ImVec2> outline;
                    for (const Vec3& v : top_outline(editor::world_planes(object))) {
                        outline.push_back(world_to_screen(v.x, v.y));
                    }
                    if (outline.size() >= 3) {
                        draw->AddConvexPolyFilled(outline.data(), static_cast<int>(outline.size()),
                                                  color);
                        draw->AddPolyline(outline.data(), static_cast<int>(outline.size()),
                                          selected_now ? editor::theme::selection
                                                       : editor::theme::rgb(0xC9CDD3, 170),
                                          ImDrawFlags_Closed, selected_now ? 2.5f : 1.0f);
                    }
                } else if (is_volume(object.kind)) {
                    const ImVec2 a = world_to_screen(object.x, object.y);
                    const ImVec2 b = world_to_screen(object.x + object.w, object.y + object.d);
                    draw->AddRectFilled(a, b, color);
                    draw->AddRect(a, b,
                                  selected_now ? editor::theme::selection
                                               : editor::theme::rgb(0xC9CDD3, 170),
                                  0.0f, 0, selected_now ? 2.5f : 1.0f);
                } else {
                    const ImVec2 p = world_to_screen(object.x, object.y);
                    const float radius = (object.kind == editor::ObjectKind::light) ? 6.0f : 10.0f;
                    draw->AddCircleFilled(p, radius, color);
                    draw->AddCircle(p, radius,
                                    selected_now ? editor::theme::selection : editor::theme::bg0, 0,
                                    2.0f);
                }
                const ImVec2 label_pos = is_volume(object.kind)
                                             ? ImVec2{world_to_screen(object.x, object.y).x + 4.0f,
                                                      world_to_screen(object.x, object.y).y + 4.0f}
                                             : ImVec2{world_to_screen(object.x, object.y).x + 12.0f,
                                                      world_to_screen(object.x, object.y).y - 7.0f};
                // Brushes are unlabelled (shape says enough); entity labels appear when zoomed in.
                if (object.kind != editor::ObjectKind::brush &&
                    (selected_now || pixels_per_unit >= 0.6f)) {
                    draw->AddText(label_pos, editor::theme::text_muted, kind_label(object.kind));
                }
            }

            // Drag preview.
            if (dragging) {
                const ImVec2 a = world_to_screen(std::min(drag_start_x, drag_end_x),
                                                 std::min(drag_start_y, drag_end_y));
                const ImVec2 b = world_to_screen(std::max(drag_start_x, drag_end_x),
                                                 std::max(drag_start_y, drag_end_y));
                draw->AddRect(a, b, editor::theme::accent, 0.0f, 0, 2.0f);
            }

            if (canvas_hovered && !io.WantTextInput) {
                if (tool == Tool::brush) {
                    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        dragging = true;
                        drag_start_x = snap_value(mouse_world.x);
                        drag_start_y = snap_value(mouse_world.y);
                        drag_end_x = drag_start_x;
                        drag_end_y = drag_start_y;
                    }
                    if (dragging) {
                        drag_end_x = snap_value(mouse_world.x);
                        drag_end_y = snap_value(mouse_world.y);
                    }
                    if (dragging && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                        editor::MapObject object = make_object(Tool::brush, 0.0f, 0.0f);
                        object.layer = active_layer;
                        object.x = std::min(drag_start_x, drag_end_x);
                        object.y = std::min(drag_start_y, drag_end_y);
                        object.w = std::abs(drag_end_x - drag_start_x);
                        object.d = std::abs(drag_end_y - drag_start_y);
                        if (object.w >= std::max(8.0f, snap_size * 0.5f) &&
                            object.d >= std::max(8.0f, snap_size * 0.5f)) {
                            push_undo("Create brush");
                            object.name = "brush_" + std::to_string(map.objects.size());
                            map.objects.push_back(std::move(object));
                            select_only(static_cast<int>(map.objects.size()) - 1);
                            status = "Created block.";
                        }
                        dragging = false;
                    }
                } else if (tool == Tool::clip) {
                    // Drag a line; selected brushes are split by the vertical plane through it.
                    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        dragging = true;
                        drag_start_x = snap_value(mouse_world.x);
                        drag_start_y = snap_value(mouse_world.y);
                    }
                    if (dragging) {
                        drag_end_x = snap_value(mouse_world.x);
                        drag_end_y = snap_value(mouse_world.y);
                        draw->AddLine(world_to_screen(drag_start_x, drag_start_y),
                                      world_to_screen(drag_end_x, drag_end_y), editor::theme::error,
                                      2.0f);
                    }
                    if (dragging && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                        dragging = false;
                        const Vec3 dir{drag_end_x - drag_start_x, drag_end_y - drag_start_y, 0.0f};
                        if (length(dir) < 1.0f || selection.empty()) {
                            status = "Clip: select brushes, then drag a line across them.";
                        } else {
                            const Vec3 normal = normalized(Vec3{dir.y, -dir.x, 0.0f});
                            const Plane cut{normal,
                                            dot(normal, Vec3{drag_start_x, drag_start_y, 0})};
                            push_undo("Clip brushes");
                            int clipped = 0;
                            std::vector<editor::MapObject> added;
                            for (const int index : selection) {
                                editor::MapObject& object =
                                    map.objects[static_cast<std::size_t>(index)];
                                if (object.kind != editor::ObjectKind::brush ||
                                    object_locked(object)) {
                                    continue;
                                }
                                const auto parts =
                                    editor::split_convex(brush_world_planes(object), cut);
                                if (parts.back.empty() || parts.front.empty()) {
                                    continue;
                                }
                                editor::MapObject other = object;
                                other.id = editor::generate_id();
                                other.name = object.name + "_clip";
                                if (editor::set_world_planes(object, parts.back) &&
                                    editor::set_world_planes(other, parts.front)) {
                                    added.push_back(std::move(other));
                                    ++clipped;
                                }
                            }
                            for (editor::MapObject& object : added) {
                                map.objects.push_back(std::move(object));
                            }
                            map_preview_dirty = true;
                            status = std::to_string(clipped) + " brush(es) clipped.";
                        }
                    }
                } else if (tool == Tool::vertex) {
                    // Drag a corner handle of the selected brush in the top view (moves X/Y).
                    const int target = selection.empty() ? -1 : selection.back();
                    if (target >= 0 && map.objects[static_cast<std::size_t>(target)].kind ==
                                           editor::ObjectKind::brush) {
                        editor::MapObject& object = map.objects[static_cast<std::size_t>(target)];
                        const std::vector<Vec3> verts =
                            editor::convex_vertices(brush_world_planes(object));
                        int hovered = -1;
                        for (int v = 0; v < static_cast<int>(verts.size()); ++v) {
                            const ImVec2 sp = world_to_screen(verts[v].x, verts[v].y);
                            const bool close_to_mouse =
                                std::hypot(sp.x - io.MousePos.x, sp.y - io.MousePos.y) < 7.0f;
                            hovered = (close_to_mouse && hovered < 0) ? v : hovered;
                            draw->AddRectFilled({sp.x - 4, sp.y - 4}, {sp.x + 4, sp.y + 4},
                                                close_to_mouse ? editor::theme::selection
                                                               : editor::theme::text);
                        }
                        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && hovered >= 0 &&
                            !object_locked(object)) {
                            push_undo("Move vertex");
                            vertex_drag_points = verts;
                            vertex_drag_xy = {verts[static_cast<std::size_t>(hovered)].x,
                                              verts[static_cast<std::size_t>(hovered)].y};
                            vertex_dragging = true;
                        }
                        if (vertex_dragging) {
                            const float nx = snap_value(mouse_world.x);
                            const float ny = snap_value(mouse_world.y);
                            std::vector<Vec3> moved = vertex_drag_points;
                            for (Vec3& p : moved) {
                                if (std::abs(p.x - vertex_drag_xy.x) < 0.01f &&
                                    std::abs(p.y - vertex_drag_xy.y) < 0.01f) {
                                    p.x = nx;
                                    p.y = ny;
                                }
                            }
                            // Invalid (flat/inverted) shapes are ignored; the last valid one stays.
                            if (editor::set_world_planes(object, editor::hull_planes(moved))) {
                                map_preview_dirty = true;
                            }
                        }
                    } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        status =
                            "Vertex: select a brush first (Select tool), then drag its corners.";
                    }
                    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                        vertex_dragging = false;
                    }
                } else if (tool == Tool::select) {
                    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        const bool additive = io.KeyShift || io.KeyCtrl;
                        const bool toggle = io.KeyCtrl;
                        int hit = -1;
                        for (int i = static_cast<int>(map.objects.size()) - 1; i >= 0; --i) {
                            const editor::MapObject& object =
                                map.objects[static_cast<std::size_t>(i)];
                            if (!object_visible(object) || object_locked(object)) {
                                continue;
                            }
                            if (hit_test(object, mouse_world.x, mouse_world.y)) {
                                hit = i;
                                break;
                            }
                        }
                        if (hit >= 0) {
                            toggle_selection(hit, additive, toggle);
                            if (!selection.empty()) {
                                move_dragging = true;
                                move_undo_pushed = false;
                                move_start_mouse_x = mouse_world.x;
                                move_start_mouse_y = mouse_world.y;
                                move_start_x.clear();
                                move_start_y.clear();
                                for (const int index : selection) {
                                    if (index >= 0 &&
                                        index < static_cast<int>(map.objects.size())) {
                                        move_start_x.push_back(
                                            map.objects[static_cast<std::size_t>(index)].x);
                                        move_start_y.push_back(
                                            map.objects[static_cast<std::size_t>(index)].y);
                                    }
                                }
                                status = std::to_string(selection.size()) + " object(s) selected.";
                            }
                        } else {
                            dragging = true;
                            drag_select_additive = additive;
                            drag_start_x = mouse_world.x;
                            drag_start_y = mouse_world.y;
                            drag_end_x = drag_start_x;
                            drag_end_y = drag_start_y;
                        }
                    }
                    if (dragging && io.MouseDown[0]) {
                        drag_end_x = mouse_world.x;
                        drag_end_y = mouse_world.y;
                    }
                    if (dragging && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                        const float box_x0 = std::min(drag_start_x, drag_end_x);
                        const float box_y0 = std::min(drag_start_y, drag_end_y);
                        const float box_x1 = std::max(drag_start_x, drag_end_x);
                        const float box_y1 = std::max(drag_start_y, drag_end_y);
                        if (std::abs(drag_end_x - drag_start_x) < 1.0f &&
                            std::abs(drag_end_y - drag_start_y) < 1.0f) {
                            if (!drag_select_additive) {
                                clear_selection();
                                status = "Selection cleared.";
                            }
                        } else {
                            if (!drag_select_additive) {
                                clear_selection();
                            }
                            for (int i = 0; i < static_cast<int>(map.objects.size()); ++i) {
                                const editor::MapObject& object =
                                    map.objects[static_cast<std::size_t>(i)];
                                if (!object_visible(object) || object_locked(object)) {
                                    continue;
                                }
                                const float x0 = object.x;
                                const float y0 = object.y;
                                const float x1 =
                                    is_volume(object.kind) ? object.x + object.w : object.x;
                                const float y1 =
                                    is_volume(object.kind) ? object.y + object.d : object.y;
                                if (x1 >= box_x0 && x0 <= box_x1 && y1 >= box_y0 && y0 <= box_y1 &&
                                    !is_selected(i)) {
                                    selection.push_back(i);
                                    selected = i;
                                }
                            }
                            status = std::to_string(selection.size()) + " object(s) selected.";
                        }
                        dragging = false;
                    }
                    if (move_dragging && io.MouseDown[0] && !selection.empty()) {
                        const float delta_x = mouse_world.x - move_start_mouse_x;
                        const float delta_y = mouse_world.y - move_start_mouse_y;
                        bool changed = false;
                        if (!move_undo_pushed &&
                            (std::abs(delta_x) > 0.01f || std::abs(delta_y) > 0.01f)) {
                            push_undo();
                            move_undo_pushed = true;
                        }
                        for (std::size_t i = 0; i < selection.size() && i < move_start_x.size() &&
                                                i < move_start_y.size();
                             ++i) {
                            const int index = selection[i];
                            if (index < 0 || index >= static_cast<int>(map.objects.size())) {
                                continue;
                            }
                            editor::MapObject& object =
                                map.objects[static_cast<std::size_t>(index)];
                            if (object_locked(object)) {
                                continue;
                            }
                            object.x = snap_value(move_start_x[i] + delta_x);
                            object.y = snap_value(move_start_y[i] + delta_y);
                            changed = true;
                            map_preview_dirty = true;
                        }
                        if (changed) {
                            status = std::to_string(selection.size()) + " object(s) moved.";
                        }
                    }
                    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                        move_dragging = false;
                    }
                } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    editor::MapObject object =
                        make_object(tool, snap_value(mouse_world.x), snap_value(mouse_world.y));
                    object.layer = active_layer;
                    push_undo("Place object");
                    object.name = std::string{kind_label(object.kind)} + "_" +
                                  std::to_string(map.objects.size());
                    map.objects.push_back(std::move(object));
                    select_only(static_cast<int>(map.objects.size()) - 1);
                    status = std::string{"Placed "} + kind_label(map.objects.back().kind);
                }
            }

            draw->PopClipRect();
        }
        ImGui::End();

        // Right inspector.
        InspectorContext inspector_context{map,
                                           selected,
                                           selection,
                                           selection_offset,
                                           bulk_material,
                                           outliner_filter,
                                           new_layer_name,
                                           layer_rename,
                                           active_layer,
                                           kind_visible,
                                           show_outliner,
                                           dirty,
                                           map_preview_dirty,
                                           snap_enabled,
                                           snap_size,
                                           status,
                                           io,
                                           ui_locked,
                                           kPanelFlags,
                                           push_undo_state,
                                           [&](std::string label) { push_undo(std::move(label)); },
                                           delete_selected,
                                           duplicate_selected,
                                           validate_current,
                                           find_layer,
                                           is_selected,
                                           toggle_selection,
                                           object_locked,
                                           snap_value};
        draw_inspector(inspector_context);

        AssetPanelContext asset_panel_context{
            renderer,
            asset_database,
            asset_thumbnails,
            selected_asset_path,
            asset_filter,
            asset_category_filter,
            show_asset_browser,
            status,
            ui_locked,
            kPanelFlags,
            begin_file_dialog,
            handle_asset,
            [&](const std::string& path) { model_inspector.open(path, renderer, status); }};
        draw_asset_panel(asset_panel_context);
        model_inspector.draw(renderer, ImGui::GetIO().DeltaTime);
        movement_lab.draw(show_movement_lab, ImGui::GetIO().DeltaTime);

        // Weapon maker window.
        WeaponMakerContext weapon_maker_context{weapon, show_weapon_editor, status, kWeaponPath};
        draw_weapon_maker(weapon_maker_context);

        if (show_validation) {
            ImGui::SetNextWindowSize({460.0f, 320.0f}, ImGuiCond_FirstUseEver);
            ImGui::Begin("Map Validation", &show_validation, ImGuiWindowFlags_NoCollapse);
            if (validation_issues.empty()) {
                ImGui::TextColored(editor::theme::vec(editor::theme::success),
                                   "Map validation passed.");
            } else {
                for (const std::string& issue : validation_issues) {
                    ImGui::BulletText("%s", issue.c_str());
                }
            }
            ImGui::End();
        }

        if (show_help) {
            ImGui::SetNextWindowSize({520.0f, 420.0f}, ImGuiCond_FirstUseEver);
            ImGui::Begin("Wrench Shortcuts", &show_help, ImGuiWindowFlags_NoCollapse);
            ImGui::TextUnformatted("Tools");
            ImGui::BulletText("1 Select, 2 Block, 3-8 entity classes");
            ImGui::TextUnformatted("Editing");
            ImGui::BulletText("Left drag: create Block / move selected object");
            ImGui::BulletText("Middle drag or Space+Left: pan");
            ImGui::BulletText("Wheel: zoom; G: toggle grid snap");
            ImGui::BulletText("Ctrl+C / V / D: copy, paste, duplicate");
            ImGui::BulletText("Delete: delete selection");
            ImGui::BulletText("Ctrl+Z / Ctrl+Y: undo / redo");
            ImGui::BulletText("Ctrl+S / Ctrl+O: save / open map");
            ImGui::TextUnformatted("Workflow");
            ImGui::BulletText("Map > New Blockout Template for a two-site base");
            ImGui::BulletText("Map > Validate Map before saving");
            ImGui::End();
        }

        const editor::HubResult hub_result =
            editor::draw_project_hub(hub_state, recent_files, current_map_path);
        handle_hub_result(hub_result);

        // Status bar.
        ImGui::BeginViewportSideBar(
            "##status", ImGui::GetMainViewport(), ImGuiDir_Down, status_height,
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        {
            namespace t = editor::theme;
            const char* tool_name = tool == Tool::brush    ? "Block"
                                    : tool == Tool::select ? "Select"
                                    : tool == Tool::vertex ? "Vertex Edit"
                                    : tool == Tool::clip   ? "Clip"
                                                         : kind_label(make_object(tool, 0, 0).kind);
            const auto segment = [&](const char* icon, const std::string& value) {
                ImGui::TextColored(t::vec(t::text_disabled), "%s", icon);
                ImGui::SameLine(0.0f, 6.0f);
                ImGui::TextColored(t::vec(t::text_muted), "%s", value.c_str());
                ImGui::SameLine(0.0f, 20.0f);
            };
            segment(ICON_SELECT, tool_name);
            segment(ICON_LAYERS, std::format("{} objects", map.objects.size()));
            segment(ICON_CROSSHAIR, selection.empty()
                                        ? std::string{"Nothing selected"}
                                        : std::format("{} selected", selection.size()));
            segment(ICON_MOVE, std::format("{:.0f}, {:.0f}", mouse_world_x, mouse_world_y));
            segment(ICON_SEARCH, std::format("{:.2f} px/u", pixels_per_unit));
            segment(ICON_SNAP,
                    snap_enabled ? std::format("Snap {:.0f}", snap_size) : std::string{"Snap off"});
            ImGui::TextColored(t::vec(t::text_muted), "%s", status.c_str());
        }
        ImGui::End();

        if (status != toast_status) {
            toast_status = status;
            toasts.push_back(make_toast(status));
            if (toasts.size() > 4) {
                toasts.erase(toasts.begin());
            }
        }
        draw_toasts(toasts, {display.x - right_width - 24.0f, display.y - status_height - 16.0f});

        (void)renderer.draw(0.05f, 0.06f, 0.08f);
    }

    ImGui::SaveIniSettingsToDisk("wrench_layout.ini");
    renderer.shutdown();
    platform.destroy();
    return 0;
}
