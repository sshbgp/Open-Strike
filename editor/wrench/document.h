#pragma once

#include "engine/core/math.h"
#include "engine/weapons/weapon_def.h"

#include <string>
#include <vector>

namespace ose::editor {

enum class ObjectKind {
    brush = 0,
    terrorist_spawn,
    counter_terrorist_spawn,
    bombsite_a,
    bombsite_b,
    buyzone,
    light,
    prop_static,
};

[[nodiscard]] const char* object_kind_name(ObjectKind kind);
[[nodiscard]] bool object_kind_from_name(const std::string& name, ObjectKind& out);

struct MapLayer {
    std::string id = "default";
    std::string name = "Default";
    bool visible = true;
    bool locked = false;
};

struct MapProperty {
    std::string key;
    std::string value;
};

struct MapObject {
    std::string id;
    ObjectKind kind = ObjectKind::brush;
    std::string name;
    std::string layer = "default";
    std::string group;
    bool hidden = false;
    bool locked = false;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
    float d = 0.0f;
    float h = 0.0f;
    float slope_height = 0.0f;
    std::vector<Plane> planes;
    float angle = 0.0f;
    std::string material = "dev_grey";
    std::string property;
    std::vector<MapProperty> properties;
    std::string model = "assets/props/crate.gltf";
    float scale = 1.0f;
};

struct WrenchMap {
    std::string name = "wrench_map";
    std::string author;
    std::vector<MapLayer> layers;
    std::vector<MapObject> objects;
};

// Version 2 JSON formats ("openstrike-wmap" / "openstrike-weapon"). Version 1
// documents are migrated on load by assigning stable IDs and a default layer.
[[nodiscard]] std::string generate_id();
void ensure_document_ids(WrenchMap& map);
[[nodiscard]] bool save_map(const std::string& path, const WrenchMap& map, std::string& error);
[[nodiscard]] bool load_map(const std::string& path, WrenchMap& map, std::string& error);

// Axis-aligned blockout CSG. These are intentionally conservative operations for
// the current AABB brush model; they always produce valid positive-size volumes.
[[nodiscard]] std::vector<MapObject> hollow_brush(const MapObject& brush, float thickness);
[[nodiscard]] std::vector<MapObject> subtract_brush(const MapObject& target,
                                                    const MapObject& cutter);

[[nodiscard]] bool save_weapon(const std::string& path, const WeaponDef& weapon,
                               std::string& error);
[[nodiscard]] bool load_weapon(const std::string& path, WeaponDef& weapon, std::string& error);

} // namespace ose::editor
