#include "editor/wrench/document_actions.h"

#include "editor/wrench/map_tools.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>

namespace ose::editor {

DocumentActions::DocumentActions(DocumentActionContext context) : context_(context) {}

std::vector<std::string> DocumentActions::capture_selection() const {
    std::vector<std::string> ids;
    ids.reserve(context_.selection.size());
    for (const int index : context_.selection) {
        if (index >= 0 && index < static_cast<int>(context_.map.objects.size())) {
            ids.push_back(context_.map.objects[static_cast<std::size_t>(index)].id);
        }
    }
    return ids;
}

void DocumentActions::restore_selection(const std::vector<std::string>& ids) {
    context_.selection.clear();
    context_.selected = -1;
    for (const std::string& id : ids) {
        const auto it = std::find_if(context_.map.objects.begin(), context_.map.objects.end(),
                                     [&](const MapObject& object) { return object.id == id; });
        if (it != context_.map.objects.end()) {
            const int index = static_cast<int>(std::distance(context_.map.objects.begin(), it));
            context_.selection.push_back(index);
            context_.selected = index;
        }
    }
}

const MapLayer* DocumentActions::find_layer(const std::string& id) const {
    const auto it = std::find_if(context_.map.layers.begin(), context_.map.layers.end(),
                                 [&](const MapLayer& layer) { return layer.id == id; });
    return it == context_.map.layers.end() ? nullptr : &*it;
}

bool DocumentActions::object_locked(const MapObject& object) const {
    if (object.locked) {
        return true;
    }
    const MapLayer* layer = find_layer(object.layer);
    return layer != nullptr && layer->locked;
}

void DocumentActions::push_undo_state(const WrenchMap& state, std::string label) {
    undo_stack_.push_back(UndoEntry{state, capture_selection(), std::move(label)});
    if (undo_stack_.size() > 128) {
        undo_stack_.erase(undo_stack_.begin());
    }
    redo_stack_.clear();
    context_.dirty = true;
    context_.map_preview_dirty = true;
    context_.first_person_world_dirty = true;
}

void DocumentActions::push_undo(std::string label) {
    push_undo_state(context_.map, std::move(label));
}

void DocumentActions::undo() {
    if (undo_stack_.empty()) {
        return;
    }
    const UndoEntry entry = std::move(undo_stack_.back());
    undo_stack_.pop_back();
    redo_stack_.push_back(UndoEntry{context_.map, capture_selection(), entry.label});
    context_.map = entry.map;
    restore_selection(entry.selection);
    context_.dirty = true;
    context_.map_preview_dirty = true;
    context_.first_person_world_dirty = true;
    context_.status = "Undo: " + entry.label;
}

void DocumentActions::redo() {
    if (redo_stack_.empty()) {
        return;
    }
    const UndoEntry entry = std::move(redo_stack_.back());
    redo_stack_.pop_back();
    undo_stack_.push_back(UndoEntry{context_.map, capture_selection(), entry.label});
    context_.map = entry.map;
    restore_selection(entry.selection);
    context_.dirty = true;
    context_.map_preview_dirty = true;
    context_.first_person_world_dirty = true;
    context_.status = "Redo: " + entry.label;
}

void DocumentActions::save_to(const std::string& path) {
    std::string save_error;
    if (save_map(path, context_.map, save_error)) {
        context_.current_map_path = path;
        context_.recent_files.add(path);
        context_.dirty = false;
        context_.status = std::string{"Saved "} + path;
    } else {
        context_.status = "Save failed: " + save_error;
    }
}

void DocumentActions::save_current() {
    save_to(context_.current_map_path);
}

void DocumentActions::load_from(const std::string& path) {
    std::string load_error;
    if (load_map(path, context_.map, load_error)) {
        context_.current_map_path = path;
        context_.recent_files.add(path);
        context_.dirty = false;
        context_.hub_state.open = false;
        context_.selection.clear();
        context_.selected = -1;
        context_.status = std::string{"Loaded "} + path;
        context_.center_pending = true;
        context_.map_preview_dirty = true;
        context_.fly_initialized = false;
        context_.first_person_initialized = false;
        context_.first_person_world_dirty = true;
    } else {
        context_.status = "Load failed: " + load_error;
    }
}

void DocumentActions::load_current() {
    load_from(context_.current_map_path);
}

void DocumentActions::delete_selected() {
    if (context_.selection.empty()) {
        return;
    }
    push_undo("Delete");
    std::sort(context_.selection.begin(), context_.selection.end(), std::greater<int>());
    std::size_t count = 0;
    for (const int index : context_.selection) {
        if (index >= 0 && index < static_cast<int>(context_.map.objects.size()) &&
            !object_locked(context_.map.objects[static_cast<std::size_t>(index)])) {
            context_.map.objects.erase(context_.map.objects.begin() + index);
            ++count;
        }
    }
    context_.selection.clear();
    context_.selected = -1;
    context_.status = count > 0 ? "Deleted " + std::to_string(count) + " object(s)."
                                : "No unlocked objects to delete.";
}

void DocumentActions::copy_selected() {
    clipboard_.clear();
    for (const int index : context_.selection) {
        if (index >= 0 && index < static_cast<int>(context_.map.objects.size())) {
            clipboard_.push_back(context_.map.objects[static_cast<std::size_t>(index)]);
        }
    }
    has_clipboard_ = !clipboard_.empty();
    context_.status = has_clipboard_ ? std::to_string(clipboard_.size()) + " object(s) copied."
                                     : "Nothing to copy.";
}

void DocumentActions::paste_clipboard() {
    if (!has_clipboard_) {
        return;
    }
    push_undo();
    const int first = static_cast<int>(context_.map.objects.size());
    for (MapObject copy : clipboard_) {
        copy.id = generate_id();
        copy.x += context_.snap_size;
        copy.y += context_.snap_size;
        context_.map.objects.push_back(std::move(copy));
    }
    context_.selection.clear();
    for (int i = first; i < static_cast<int>(context_.map.objects.size()); ++i) {
        context_.selection.push_back(i);
    }
    context_.selected = context_.selection.empty() ? -1 : context_.selection.back();
    context_.status = std::to_string(clipboard_.size()) + " object(s) pasted.";
}

void DocumentActions::duplicate_selected() {
    copy_selected();
    paste_clipboard();
}

void DocumentActions::hollow_selected() {
    const auto selected_brush = [&](int index) {
        return index >= 0 && index < static_cast<int>(context_.map.objects.size()) &&
               context_.map.objects[static_cast<std::size_t>(index)].kind == ObjectKind::brush &&
               std::find(context_.selection.begin(), context_.selection.end(), index) !=
                   context_.selection.end();
    };
    if (std::none_of(context_.selection.begin(), context_.selection.end(), selected_brush)) {
        context_.status = "Select at least one brush to hollow.";
        return;
    }
    push_undo("Hollow brushes");
    std::vector<MapObject> result;
    std::vector<std::string> generated_ids;
    result.reserve(context_.map.objects.size() + context_.selection.size() * 6);
    for (int i = 0; i < static_cast<int>(context_.map.objects.size()); ++i) {
        const MapObject& object = context_.map.objects[static_cast<std::size_t>(i)];
        if (selected_brush(i)) {
            const auto parts = hollow_brush(object, std::max(1.0f, context_.snap_size * 0.5f));
            for (const MapObject& part : parts) {
                generated_ids.push_back(part.id);
                result.push_back(part);
            }
        } else {
            result.push_back(object);
        }
    }
    context_.map.objects = std::move(result);
    context_.selection.clear();
    context_.selected = -1;
    for (const std::string& id : generated_ids) {
        const auto it = std::find_if(context_.map.objects.begin(), context_.map.objects.end(),
                                     [&](const MapObject& object) { return object.id == id; });
        if (it != context_.map.objects.end()) {
            const int index = static_cast<int>(std::distance(context_.map.objects.begin(), it));
            context_.selection.push_back(index);
            context_.selected = index;
        }
    }
    context_.map_preview_dirty = true;
    context_.status = "Hollowed selected brush(es).";
}

void DocumentActions::subtract_selected() {
    if (context_.selection.size() < 2) {
        context_.status = "Select a target brush and at least one cutter.";
        return;
    }
    const int target_index = context_.selection.front();
    if (target_index < 0 || target_index >= static_cast<int>(context_.map.objects.size()) ||
        context_.map.objects[static_cast<std::size_t>(target_index)].kind != ObjectKind::brush) {
        context_.status = "The first selected object must be a brush target.";
        return;
    }
    std::vector<MapObject> cutters;
    for (std::size_t i = 1; i < context_.selection.size(); ++i) {
        const int index = context_.selection[i];
        if (index >= 0 && index < static_cast<int>(context_.map.objects.size()) &&
            context_.map.objects[static_cast<std::size_t>(index)].kind == ObjectKind::brush) {
            cutters.push_back(context_.map.objects[static_cast<std::size_t>(index)]);
        }
    }
    if (cutters.empty()) {
        context_.status = "No brush cutters selected.";
        return;
    }
    push_undo("Subtract brushes");
    std::vector<MapObject> pieces{context_.map.objects[static_cast<std::size_t>(target_index)]};
    for (const MapObject& cutter : cutters) {
        std::vector<MapObject> next;
        for (const MapObject& piece : pieces) {
            const auto split = subtract_brush(piece, cutter);
            next.insert(next.end(), split.begin(), split.end());
        }
        pieces = std::move(next);
    }
    std::vector<int> erase_indices = context_.selection;
    std::sort(erase_indices.begin(), erase_indices.end(), std::greater<int>());
    for (const int index : erase_indices) {
        if (index >= 0 && index < static_cast<int>(context_.map.objects.size())) {
            context_.map.objects.erase(context_.map.objects.begin() + index);
        }
    }
    const int first_new = static_cast<int>(context_.map.objects.size());
    for (MapObject& piece : pieces) {
        piece.id = generate_id();
        context_.map.objects.push_back(std::move(piece));
    }
    context_.selection.clear();
    for (int i = first_new; i < static_cast<int>(context_.map.objects.size()); ++i) {
        context_.selection.push_back(i);
    }
    context_.selected = context_.selection.empty() ? -1 : context_.selection.back();
    context_.map_preview_dirty = true;
    context_.status = "Subtracted cutters from target brush.";
}

void DocumentActions::create_prefab_from_selection() {
    if (context_.selection.empty()) {
        context_.status = "Select objects before creating a prefab.";
        return;
    }
    WrenchMap prefab;
    prefab.name = "wrench_prefab";
    prefab.author = context_.map.author;
    prefab.layers = context_.map.layers;
    for (const int index : context_.selection) {
        if (index >= 0 && index < static_cast<int>(context_.map.objects.size())) {
            prefab.objects.push_back(context_.map.objects[static_cast<std::size_t>(index)]);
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
    if (!save_map(path, prefab, save_error)) {
        context_.status = "Prefab save failed: " + save_error;
        return;
    }
    context_.asset_database.refresh();
    context_.status = "Created " + path;
}

bool DocumentActions::is_selected(int index) const {
    return std::find(context_.selection.begin(), context_.selection.end(), index) !=
           context_.selection.end();
}

void DocumentActions::clear_selection() {
    context_.selection.clear();
    context_.selected = -1;
}

void DocumentActions::select_only(int index) {
    context_.selection.clear();
    if (index >= 0 && index < static_cast<int>(context_.map.objects.size())) {
        context_.selection.push_back(index);
        context_.selected = index;
    } else {
        context_.selected = -1;
    }
}

void DocumentActions::toggle_selection(int index, bool additive, bool toggle) {
    if (index < 0 || index >= static_cast<int>(context_.map.objects.size())) {
        return;
    }
    if (!additive) {
        select_only(index);
        return;
    }
    const auto it = std::find(context_.selection.begin(), context_.selection.end(), index);
    if (it != context_.selection.end()) {
        if (toggle) {
            context_.selection.erase(it);
            context_.selected = context_.selection.empty() ? -1 : context_.selection.back();
        } else {
            context_.selected = index;
        }
        return;
    }
    context_.selection.push_back(index);
    context_.selected = index;
}

float DocumentActions::snap_value(float value) const {
    return context_.snap_enabled ? std::round(value / context_.snap_size) * context_.snap_size
                                 : value;
}

void DocumentActions::handle_asset(const AssetEntry& asset) {
    switch (asset.kind) {
    case AssetKind::model: {
        MapObject object = make_object(Tool::prop, snap_value(context_.mouse_world_x),
                                       snap_value(context_.mouse_world_y));
        object.layer = context_.active_layer;
        object.model = asset.relative_path;
        object.name = std::filesystem::path(asset.relative_path).stem().string();
        push_undo("Place model asset");
        context_.map.objects.push_back(std::move(object));
        select_only(static_cast<int>(context_.map.objects.size()) - 1);
        context_.map_preview_dirty = true;
        context_.status = "Placed " + asset.relative_path;
        break;
    }
    case AssetKind::texture:
    case AssetKind::material:
        if (context_.selection.empty()) {
            context_.status = "Select a brush before applying a material.";
            break;
        }
        push_undo("Apply material asset");
        for (const int index : context_.selection) {
            if (index >= 0 && index < static_cast<int>(context_.map.objects.size())) {
                MapObject& object = context_.map.objects[static_cast<std::size_t>(index)];
                if (is_volume(object.kind)) {
                    object.material = asset.relative_path;
                }
            }
        }
        context_.map_preview_dirty = true;
        context_.status = "Applied " + asset.relative_path + " to selection.";
        break;
    case AssetKind::map:
        load_from(asset.relative_path);
        break;
    case AssetKind::weapon: {
        std::string load_error;
        if (load_weapon(asset.relative_path, context_.weapon, load_error)) {
            context_.current_weapon_path = asset.relative_path;
            context_.status = "Loaded " + asset.relative_path;
        } else {
            context_.status = "Weapon load failed: " + load_error;
        }
        break;
    }
    case AssetKind::audio:
        context_.status =
            "Audio assets can be imported, but the audio backend is not connected yet.";
        break;
    case AssetKind::prefab: {
        WrenchMap prefab;
        std::string load_error;
        if (!load_map(asset.relative_path, prefab, load_error)) {
            context_.status = "Prefab load failed: " + load_error;
            break;
        }
        push_undo("Instantiate prefab");
        const int first = static_cast<int>(context_.map.objects.size());
        for (MapObject object : prefab.objects) {
            object.id = generate_id();
            object.x += snap_value(context_.mouse_world_x);
            object.y += snap_value(context_.mouse_world_y);
            object.layer = context_.active_layer;
            context_.map.objects.push_back(std::move(object));
        }
        context_.selection.clear();
        for (int i = first; i < static_cast<int>(context_.map.objects.size()); ++i) {
            context_.selection.push_back(i);
        }
        context_.selected = context_.selection.empty() ? -1 : context_.selection.back();
        context_.map_preview_dirty = true;
        context_.status = "Instantiated prefab " + asset.relative_path;
        break;
    }
    case AssetKind::other:
        context_.status = "Asset has no editor handler yet.";
        break;
    }
}

void DocumentActions::validate_current() {
    context_.validation_issues = validate_map(context_.map);
    context_.show_validation = true;
    context_.status =
        context_.validation_issues.empty()
            ? "Map validation passed."
            : std::to_string(context_.validation_issues.size()) + " validation issue(s).";
}

} // namespace ose::editor
