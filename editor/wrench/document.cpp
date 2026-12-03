#include "editor/wrench/document.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <random>
#include <unordered_set>

namespace ose::editor {
namespace {

using json = nlohmann::json;

[[nodiscard]] bool ensure_parent(const std::string& path, std::string& error) {
    try {
        const std::filesystem::path parent = std::filesystem::path(path).parent_path();
        if (!parent.empty()) {
            std::filesystem::create_directories(parent);
        }
        return true;
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

[[nodiscard]] float number_or(const json& object, const char* key, float fallback) {
    const auto it = object.find(key);
    return it != object.end() && it->is_number() ? it->get<float>() : fallback;
}

[[nodiscard]] bool write_text_atomic(const std::string& path, const std::string& text,
                                     std::string& error) {
    try {
        if (!ensure_parent(path, error)) {
            return false;
        }
        const std::filesystem::path target{path};
        const std::filesystem::path temporary = target.string() + ".tmp";
        const std::filesystem::path backup = target.string() + ".bak";
        {
            std::ofstream out{temporary, std::ios::binary | std::ios::trunc};
            if (!out) {
                error = "cannot open temporary file for writing: " + temporary.string();
                return false;
            }
            out << text;
            if (!out) {
                error = "failed while writing temporary file: " + temporary.string();
                return false;
            }
        }
        std::error_code ec;
        if (std::filesystem::exists(target, ec)) {
            std::filesystem::remove(backup, ec);
            std::filesystem::rename(target, backup, ec);
            if (ec) {
                std::filesystem::remove(temporary, ec);
                error = "cannot replace existing document: " + ec.message();
                return false;
            }
        }
        std::filesystem::rename(temporary, target, ec);
        if (ec) {
            std::error_code restore_ec;
            if (std::filesystem::exists(backup, restore_ec)) {
                std::filesystem::rename(backup, target, restore_ec);
            }
            error = "cannot commit document: " + ec.message();
            return false;
        }
        std::filesystem::remove(backup, ec);
        return true;
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

[[nodiscard]] std::uint64_t legacy_hash(std::size_t index, const MapObject& object,
                                        std::uint64_t seed = 1469598103934665603ull) {
    const auto mix = [&](std::uint64_t value) {
        seed ^= value + 0x9e3779b97f4a7c15ull + (seed << 6) + (seed >> 2);
    };
    mix(index);
    mix(static_cast<std::uint64_t>(object.kind));
    for (const char value : object.name) {
        mix(static_cast<unsigned char>(value));
    }
    const float values[] = {object.x, object.y, object.z,     object.w,
                            object.d, object.h, object.angle, object.scale};
    for (const float value : values) {
        mix(static_cast<std::uint64_t>(std::hash<float>{}(value)));
    }
    return seed;
}

[[nodiscard]] std::string legacy_id(std::size_t index, std::uint64_t hash) {
    char buffer[64]{};
    std::snprintf(buffer, sizeof(buffer), "legacy_%zu_%016llx", index,
                  static_cast<unsigned long long>(hash));
    return buffer;
}

} // namespace

std::string generate_id() {
    static std::atomic<uint64_t> counter{0};
    static std::mt19937_64 random{
        std::random_device{}() ^
        static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count())};
    const uint64_t high = random();
    const uint64_t low = random() ^ counter.fetch_add(1, std::memory_order_relaxed);
    char buffer[33]{};
    std::snprintf(buffer, sizeof(buffer), "%016llx%016llx", static_cast<unsigned long long>(high),
                  static_cast<unsigned long long>(low));
    return buffer;
}

void ensure_document_ids(WrenchMap& map) {
    if (map.layers.empty()) {
        map.layers.push_back(MapLayer{});
    }
    std::unordered_set<std::string> layer_ids;
    for (std::size_t index = 0; index < map.layers.size(); ++index) {
        MapLayer& layer = map.layers[index];
        if (layer.id.empty()) {
            layer.id = "layer_" + std::to_string(index);
        }
        while (!layer_ids.insert(layer.id).second) {
            layer.id = "layer_" + std::to_string(index) + "_" + std::to_string(layer_ids.size());
        }
        if (layer.name.empty()) {
            layer.name = layer.id;
        }
    }
    const auto has_layer = [&](const std::string& id) {
        return layer_ids.find(id) != layer_ids.end();
    };
    if (!has_layer("default")) {
        map.layers.insert(map.layers.begin(), MapLayer{});
        layer_ids.insert("default");
    }
    std::unordered_set<std::string> object_ids;
    for (std::size_t index = 0; index < map.objects.size(); ++index) {
        MapObject& object = map.objects[index];
        if (object.id.empty() || !object_ids.insert(object.id).second) {
            object.id = legacy_id(index, legacy_hash(index, object));
            std::size_t suffix = 1;
            while (!object_ids.insert(object.id).second) {
                object.id = legacy_id(index, legacy_hash(index, object, suffix++));
            }
        }
        if (object.layer.empty()) {
            object.layer = "default";
        }
        if (!has_layer(object.layer)) {
            MapLayer layer;
            layer.id = object.layer;
            layer.name = object.layer;
            map.layers.push_back(std::move(layer));
            layer_ids.insert(map.layers.back().id);
        }
    }
}

const char* object_kind_name(ObjectKind kind) {
    switch (kind) {
    case ObjectKind::brush:
        return "brush";
    case ObjectKind::terrorist_spawn:
        return "terrorist_spawn";
    case ObjectKind::counter_terrorist_spawn:
        return "counter_terrorist_spawn";
    case ObjectKind::bombsite_a:
        return "bombsite_a";
    case ObjectKind::bombsite_b:
        return "bombsite_b";
    case ObjectKind::buyzone:
        return "buyzone";
    case ObjectKind::light:
        return "light";
    case ObjectKind::prop_static:
        return "prop_static";
    }
    return "brush";
}

bool object_kind_from_name(const std::string& name, ObjectKind& out) {
    if (name == "brush") {
        out = ObjectKind::brush;
        return true;
    }
    if (name == "terrorist_spawn") {
        out = ObjectKind::terrorist_spawn;
        return true;
    }
    if (name == "counter_terrorist_spawn") {
        out = ObjectKind::counter_terrorist_spawn;
        return true;
    }
    if (name == "bombsite_a") {
        out = ObjectKind::bombsite_a;
        return true;
    }
    if (name == "bombsite_b") {
        out = ObjectKind::bombsite_b;
        return true;
    }
    if (name == "buyzone") {
        out = ObjectKind::buyzone;
        return true;
    }
    if (name == "light") {
        out = ObjectKind::light;
        return true;
    }
    if (name == "prop_static") {
        out = ObjectKind::prop_static;
        return true;
    }
    return false;
}

bool save_map(const std::string& path, const WrenchMap& map, std::string& error) {
    try {
        WrenchMap normalized = map;
        ensure_document_ids(normalized);

        json root;
        root["format"] = "openstrike-wmap";
        root["version"] = 2;
        root["name"] = normalized.name;
        root["author"] = normalized.author;
        root["layers"] = json::array();
        for (const MapLayer& layer : normalized.layers) {
            root["layers"].push_back({{"id", layer.id},
                                      {"name", layer.name},
                                      {"visible", layer.visible},
                                      {"locked", layer.locked}});
        }
        root["objects"] = json::array();

        for (const MapObject& object : normalized.objects) {
            json item;
            item["id"] = object.id;
            item["kind"] = object_kind_name(object.kind);
            item["name"] = object.name;
            item["layer"] = object.layer;
            item["group"] = object.group;
            item["hidden"] = object.hidden;
            item["locked"] = object.locked;
            item["x"] = object.x;
            item["y"] = object.y;
            item["z"] = object.z;
            item["w"] = object.w;
            item["d"] = object.d;
            item["h"] = object.h;
            item["slope_height"] = object.slope_height;
            item["planes"] = json::array();
            for (const Plane& plane : object.planes) {
                item["planes"].push_back({{"nx", plane.normal.x},
                                          {"ny", plane.normal.y},
                                          {"nz", plane.normal.z},
                                          {"distance", plane.distance}});
            }
            item["angle"] = object.angle;
            item["material"] = object.material;
            item["property"] = object.property;
            item["properties"] = json::array();
            for (const MapProperty& property : object.properties) {
                item["properties"].push_back({{"key", property.key}, {"value", property.value}});
            }
            item["model"] = object.model;
            item["scale"] = object.scale;
            root["objects"].push_back(std::move(item));
        }

        return write_text_atomic(path, root.dump(2) + "\n", error);
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

bool load_map(const std::string& path, WrenchMap& map, std::string& error) {
    try {
        std::ifstream in{path, std::ios::binary};
        if (!in) {
            error = "cannot open map for reading: " + path;
            return false;
        }
        json root;
        in >> root;
        if (root.value("format", "") != "openstrike-wmap") {
            error = "not an Open-Strike Wrench map";
            return false;
        }
        const int version = root.value("version", 1);
        if (version < 1 || version > 2) {
            error = "unsupported Wrench map version";
            return false;
        }

        WrenchMap parsed;
        parsed.name = root.value("name", "wrench_map");
        parsed.author = root.value("author", "");
        if (version >= 2) {
            for (const json& item : root.value("layers", json::array())) {
                MapLayer layer;
                layer.id = item.value("id", "");
                layer.name = item.value("name", "");
                layer.visible = item.value("visible", true);
                layer.locked = item.value("locked", false);
                parsed.layers.push_back(std::move(layer));
            }
        }
        for (const json& item : root.value("objects", json::array())) {
            MapObject object;
            object.id = item.value("id", "");
            if (!object_kind_from_name(item.value("kind", "brush"), object.kind)) {
                error = "unknown object kind";
                return false;
            }
            object.name = item.value("name", "");
            object.layer = item.value("layer", "default");
            object.group = item.value("group", "");
            object.hidden = item.value("hidden", false);
            object.locked = item.value("locked", false);
            object.x = number_or(item, "x", 0.0f);
            object.y = number_or(item, "y", 0.0f);
            object.z = number_or(item, "z", 0.0f);
            object.w = number_or(item, "w", 0.0f);
            object.d = number_or(item, "d", 0.0f);
            object.h = number_or(item, "h", 0.0f);
            object.slope_height = number_or(item, "slope_height", 0.0f);
            for (const json& plane_value : item.value("planes", json::array())) {
                if (!plane_value.is_object()) {
                    continue;
                }
                Plane plane;
                plane.normal = {number_or(plane_value, "nx", 0.0f),
                                number_or(plane_value, "ny", 0.0f),
                                number_or(plane_value, "nz", 0.0f)};
                plane.distance = number_or(plane_value, "distance", 0.0f);
                if (is_finite(plane.normal) && std::isfinite(plane.distance) &&
                    length_squared(plane.normal) > 0.5f) {
                    plane.normal = normalized(plane.normal);
                    object.planes.push_back(plane);
                }
            }
            if (object.planes.size() < 4) {
                object.planes.clear();
            }
            object.angle = number_or(item, "angle", 0.0f);
            object.material = item.value("material", "default");
            object.property = item.value("property", "");
            for (const json& property : item.value("properties", json::array())) {
                MapProperty parsed_property;
                parsed_property.key = property.value("key", "");
                parsed_property.value = property.value("value", "");
                if (!parsed_property.key.empty()) {
                    object.properties.push_back(std::move(parsed_property));
                }
            }
            object.model = item.value("model", object.model);
            object.scale = number_or(item, "scale", object.scale);
            parsed.objects.push_back(std::move(object));
        }
        ensure_document_ids(parsed);
        map = std::move(parsed);
        return true;
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

std::vector<MapObject> hollow_brush(const MapObject& brush, float thickness) {
    if (brush.kind != ObjectKind::brush || brush.w <= 0.0f || brush.d <= 0.0f || brush.h <= 0.0f ||
        thickness <= 0.0f) {
        return {brush};
    }
    const float limit = std::min({brush.w, brush.d, brush.h}) * 0.5f;
    if (thickness >= limit) {
        return {brush};
    }
    const auto part = [&](const char* suffix, float x, float y, float z, float w, float d,
                          float h) {
        MapObject object = brush;
        object.id = generate_id();
        object.name = brush.name + "_" + suffix;
        object.planes.clear();
        object.x = x;
        object.y = y;
        object.z = z;
        object.w = w;
        object.d = d;
        object.h = h;
        return object;
    };
    const float inner_w = brush.w - thickness * 2.0f;
    const float inner_d = brush.d - thickness * 2.0f;
    const float inner_h = brush.h - thickness * 2.0f;
    std::vector<MapObject> parts;
    parts.push_back(part("floor", brush.x, brush.y, brush.z, brush.w, brush.d, thickness));
    parts.push_back(part("ceiling", brush.x, brush.y, brush.z + brush.h - thickness, brush.w,
                         brush.d, thickness));
    parts.push_back(part("west", brush.x, brush.y + thickness, brush.z + thickness, thickness,
                         inner_d, inner_h));
    parts.push_back(part("east", brush.x + brush.w - thickness, brush.y + thickness,
                         brush.z + thickness, thickness, inner_d, inner_h));
    parts.push_back(part("north", brush.x + thickness, brush.y, brush.z + thickness, inner_w,
                         thickness, inner_h));
    parts.push_back(part("south", brush.x + thickness, brush.y + brush.d - thickness,
                         brush.z + thickness, inner_w, thickness, inner_h));
    return parts;
}

std::vector<MapObject> subtract_brush(const MapObject& target, const MapObject& cutter) {
    if (target.kind != ObjectKind::brush || cutter.kind != ObjectKind::brush) {
        return {target};
    }
    const float tx0 = std::min(target.x, target.x + target.w);
    const float ty0 = std::min(target.y, target.y + target.d);
    const float tz0 = std::min(target.z, target.z + target.h);
    const float tx1 = std::max(target.x, target.x + target.w);
    const float ty1 = std::max(target.y, target.y + target.d);
    const float tz1 = std::max(target.z, target.z + target.h);
    const float cx0 = std::min(cutter.x, cutter.x + cutter.w);
    const float cy0 = std::min(cutter.y, cutter.y + cutter.d);
    const float cz0 = std::min(cutter.z, cutter.z + cutter.h);
    const float cx1 = std::max(cutter.x, cutter.x + cutter.w);
    const float cy1 = std::max(cutter.y, cutter.y + cutter.d);
    const float cz1 = std::max(cutter.z, cutter.z + cutter.h);
    const float ix0 = std::max(tx0, cx0);
    const float iy0 = std::max(ty0, cy0);
    const float iz0 = std::max(tz0, cz0);
    const float ix1 = std::min(tx1, cx1);
    const float iy1 = std::min(ty1, cy1);
    const float iz1 = std::min(tz1, cz1);
    if (ix0 >= ix1 || iy0 >= iy1 || iz0 >= iz1) {
        return {target};
    }
    const auto part = [&](const char* suffix, float x, float y, float z, float w, float d,
                          float h) {
        MapObject object = target;
        object.id = generate_id();
        object.name = target.name + "_" + suffix;
        object.planes.clear();
        object.x = x;
        object.y = y;
        object.z = z;
        object.w = w;
        object.d = d;
        object.h = h;
        return object;
    };
    std::vector<MapObject> parts;
    if (ix0 > tx0) {
        parts.push_back(part("left", tx0, ty0, tz0, ix0 - tx0, ty1 - ty0, tz1 - tz0));
    }
    if (ix1 < tx1) {
        parts.push_back(part("right", ix1, ty0, tz0, tx1 - ix1, ty1 - ty0, tz1 - tz0));
    }
    if (iy0 > ty0) {
        parts.push_back(part("front", ix0, ty0, tz0, ix1 - ix0, iy0 - ty0, tz1 - tz0));
    }
    if (iy1 < ty1) {
        parts.push_back(part("back", ix0, iy1, tz0, ix1 - ix0, ty1 - iy1, tz1 - tz0));
    }
    if (iz0 > tz0) {
        parts.push_back(part("bottom", ix0, iy0, tz0, ix1 - ix0, iy1 - iy0, iz0 - tz0));
    }
    if (iz1 < tz1) {
        parts.push_back(part("top", ix0, iy0, iz1, ix1 - ix0, iy1 - iy0, tz1 - iz1));
    }
    if (parts.empty()) {
        return {};
    }
    return parts;
}

bool save_weapon(const std::string& path, const WeaponDef& weapon, std::string& error) {
    try {
        json root;
        root["format"] = "openstrike-weapon";
        root["version"] = 1;
        root["id"] = weapon.id;
        root["damage"] = weapon.damage;
        root["rpm"] = weapon.rpm;
        root["magazine"] = weapon.magazine;
        root["reserve"] = weapon.reserve;
        root["reload_seconds"] = weapon.reload_seconds;
        root["range"] = weapon.range;
        root["armor_penetration"] = weapon.armor_penetration;
        root["first_shot_spread"] = weapon.first_shot_spread;
        root["spread_per_shot"] = weapon.spread_per_shot;
        root["max_spread"] = weapon.max_spread;
        root["spread_recovery_per_second"] = weapon.spread_recovery_per_second;
        root["moving_inaccuracy"] = weapon.moving_inaccuracy;
        root["jumping_inaccuracy"] = weapon.jumping_inaccuracy;
        root["crouch_accuracy_multiplier"] = weapon.crouch_accuracy_multiplier;
        root["recoil_recovery_per_second"] = weapon.recoil_recovery_per_second;
        root["penetration_power"] = weapon.penetration_power;
        root["pellets"] = weapon.pellets;
        root["viewmodel"] = weapon.viewmodel;
        root["skin_name"] = weapon.skin_name;
        root["skin_texture"] = weapon.skin_texture;
        root["hit_multipliers"] = json::array();
        for (const float multiplier : weapon.hit_multipliers) {
            root["hit_multipliers"].push_back(multiplier);
        }
        root["recoil_pattern"] = json::array();
        for (const RecoilSample& sample : weapon.recoil_pattern) {
            root["recoil_pattern"].push_back(
                {{"yaw", sample.yaw_degrees}, {"pitch", sample.pitch_degrees}});
        }

        if (!ensure_parent(path, error)) {
            return false;
        }
        std::ofstream out{path, std::ios::binary | std::ios::trunc};
        if (!out) {
            error = "cannot open weapon for writing: " + path;
            return false;
        }
        out << root.dump(2) << '\n';
        return true;
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

bool load_weapon(const std::string& path, WeaponDef& weapon, std::string& error) {
    try {
        std::ifstream in{path, std::ios::binary};
        if (!in) {
            error = "cannot open weapon for reading: " + path;
            return false;
        }
        json root;
        in >> root;
        if (root.value("format", "") != "openstrike-weapon") {
            error = "not an Open-Strike Wrench weapon";
            return false;
        }
        if (root.value("version", 0) != 1) {
            error = "unsupported Wrench weapon version";
            return false;
        }

        WeaponDef parsed;
        parsed.id = root.value("id", "custom_weapon");
        parsed.damage = root.value("damage", parsed.damage);
        parsed.rpm = root.value("rpm", parsed.rpm);
        parsed.magazine = root.value("magazine", parsed.magazine);
        parsed.reserve = root.value("reserve", parsed.reserve);
        parsed.reload_seconds = root.value("reload_seconds", parsed.reload_seconds);
        parsed.range = root.value("range", parsed.range);
        parsed.armor_penetration = root.value("armor_penetration", parsed.armor_penetration);
        parsed.first_shot_spread = root.value("first_shot_spread", parsed.first_shot_spread);
        parsed.spread_per_shot = root.value("spread_per_shot", parsed.spread_per_shot);
        parsed.max_spread = root.value("max_spread", parsed.max_spread);
        parsed.spread_recovery_per_second =
            root.value("spread_recovery_per_second", parsed.spread_recovery_per_second);
        parsed.moving_inaccuracy = root.value("moving_inaccuracy", parsed.moving_inaccuracy);
        parsed.jumping_inaccuracy = root.value("jumping_inaccuracy", parsed.jumping_inaccuracy);
        parsed.crouch_accuracy_multiplier =
            root.value("crouch_accuracy_multiplier", parsed.crouch_accuracy_multiplier);
        parsed.recoil_recovery_per_second =
            root.value("recoil_recovery_per_second", parsed.recoil_recovery_per_second);
        parsed.penetration_power = root.value("penetration_power", parsed.penetration_power);
        parsed.pellets = root.value("pellets", parsed.pellets);
        parsed.viewmodel = root.value("viewmodel", parsed.viewmodel);
        parsed.skin_name = root.value("skin_name", parsed.skin_name);
        parsed.skin_texture = root.value("skin_texture", parsed.skin_texture);

        if (const auto it = root.find("hit_multipliers"); it != root.end() && it->is_array()) {
            for (std::size_t i = 0; i < parsed.hit_multipliers.size() && i < it->size(); ++i) {
                parsed.hit_multipliers[i] = (*it)[i].get<float>();
            }
        }
        if (const auto it = root.find("recoil_pattern"); it != root.end() && it->is_array()) {
            parsed.recoil_pattern.clear();
            for (const json& sample : *it) {
                parsed.recoil_pattern.push_back(
                    {sample.value("yaw", 0.0f), sample.value("pitch", 0.0f)});
            }
        }

        weapon = std::move(parsed);
        return true;
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

} // namespace ose::editor
