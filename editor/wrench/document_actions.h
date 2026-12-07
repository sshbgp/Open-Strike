#pragma once

#include "editor/wrench/assets.h"
#include "editor/wrench/document.h"
#include "editor/wrench/hub.h"
#include "editor/wrench/recent.h"
#include "engine/weapons/weapon_def.h"

#include <string>
#include <vector>

namespace ose::editor {

struct DocumentActionContext {
    WrenchMap& map;
    WeaponDef& weapon;
    std::string& current_map_path;
    std::string& current_weapon_path;
    std::vector<int>& selection;
    int& selected;
    std::string& active_layer;
    std::string& status;
    bool& dirty;
    bool& center_pending;
    bool& map_preview_dirty;
    bool& fly_initialized;
    bool& first_person_initialized;
    bool& first_person_world_dirty;
    HubState& hub_state;
    AssetDatabase& asset_database;
    RecentFiles& recent_files;
    std::vector<std::string>& validation_issues;
    bool& show_validation;
    float& mouse_world_x;
    float& mouse_world_y;
    bool& snap_enabled;
    float& snap_size;
};

class DocumentActions {
  public:
    explicit DocumentActions(DocumentActionContext context);

    void push_undo_state(const WrenchMap& state, std::string label);
    void push_undo(std::string label = "Edit");
    void undo();
    void redo();
    void save_to(const std::string& path);
    void save_current();
    void load_from(const std::string& path);
    void load_current();
    void delete_selected();
    void copy_selected();
    void paste_clipboard();
    void duplicate_selected();
    void hollow_selected();
    void subtract_selected();
    void create_prefab_from_selection();
    [[nodiscard]] bool is_selected(int index) const;
    void clear_selection();
    void select_only(int index);
    void toggle_selection(int index, bool additive, bool toggle);
    [[nodiscard]] float snap_value(float value) const;
    void handle_asset(const AssetEntry& asset);
    void validate_current();
    [[nodiscard]] bool object_locked(const MapObject& object) const;

  private:
    struct UndoEntry {
        WrenchMap map;
        std::vector<std::string> selection;
        std::string label;
    };

    [[nodiscard]] std::vector<std::string> capture_selection() const;
    void restore_selection(const std::vector<std::string>& ids);
    [[nodiscard]] const MapLayer* find_layer(const std::string& id) const;

    DocumentActionContext context_;
    std::vector<UndoEntry> undo_stack_;
    std::vector<UndoEntry> redo_stack_;
    std::vector<MapObject> clipboard_;
    bool has_clipboard_ = false;
};

} // namespace ose::editor
