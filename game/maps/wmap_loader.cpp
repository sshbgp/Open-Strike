#include "game/maps/wmap_loader.h"

#include "game/maps/bsp.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

namespace ose::maps {
namespace {

[[nodiscard]] float finite_or(const nlohmann::json& item, const char* key, float fallback) {
    const auto it = item.find(key);
    if (it == item.end() || !it->is_number()) {
        return fallback;
    }
    const float value = it->get<float>();
    return std::isfinite(value) ? value : fallback;
}

} // namespace

std::vector<FaceTexture> parse_faces(const nlohmann::json& item) {
    std::vector<FaceTexture> faces;
    const auto it = item.find("faces");
    if (it == item.end() || !it->is_array()) {
        return faces;
    }
    for (const nlohmann::json& value : *it) {
        FaceTexture face;
        if (value.is_object()) {
            face.material = value.value("material", std::string{});
            face.offset_u = finite_or(value, "offset_u", 0.0f);
            face.offset_v = finite_or(value, "offset_v", 0.0f);
            face.scale_u = std::clamp(finite_or(value, "scale_u", 1.0f), 0.01f, 100.0f);
            face.scale_v = std::clamp(finite_or(value, "scale_v", 1.0f), 0.01f, 100.0f);
            face.rotation = finite_or(value, "rotation", 0.0f);
        }
        faces.push_back(std::move(face));
    }
    return faces;
}

namespace {

using json = nlohmann::json;

[[nodiscard]] float number_or(const json& object, const char* key, float fallback) {
    const auto it = object.find(key);
    return it != object.end() && it->is_number() ? it->get<float>() : fallback;
}

[[nodiscard]] Vec3 color_or(const json& object, const char* key, Vec3 fallback) {
    const auto it = object.find(key);
    if (it == object.end() || !it->is_array() || it->size() < 3) {
        return fallback;
    }
    return {(*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>()};
}

[[nodiscard]] Aabb make_box(float x, float y, float z, float w, float d, float h) {
    return {{x, y, z}, {x + w, y + d, z + h}};
}

} // namespace

namespace {

bool parse_runtime_map(const json& root, RuntimeMap& map, std::string& error) {
    if (root.value("format", "") != "openstrike-wmap") {
        error = "not an Open-Strike Wrench map";
        return false;
    }
    const int version = root.value("version", 0);
    if (version < 1 || version > 2) {
        error = "unsupported map version";
        return false;
    }

    RuntimeMap parsed;
    parsed.name = root.value("name", "map");
    parsed.author = root.value("author", "");

    for (const json& item : root.value("objects", json::array())) {
        const std::string kind = item.value("kind", "brush");
        const float x = number_or(item, "x", 0.0f);
        const float y = number_or(item, "y", 0.0f);
        const float z = number_or(item, "z", 0.0f);
        const float w = number_or(item, "w", 0.0f);
        const float d = number_or(item, "d", 0.0f);
        const float h = number_or(item, "h", 0.0f);

        if (kind == "brush") {
            if (w > 0.0f && d > 0.0f && h > 0.0f) {
                MapBrush brush;
                brush.box = make_box(x, y, z, w, d, h);
                brush.slope_height = number_or(item, "slope_height", 0.0f);
                brush.material = item.value("material", "default");
                brush.name = item.value("name", "");
                brush.faces = parse_faces(item);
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
                        brush.planes.push_back(plane);
                    }
                }
                if (brush.planes.size() < 4) {
                    brush.planes.clear();
                    brush.faces.clear();
                }
                parsed.brushes.push_back(std::move(brush));
            }
        } else if (kind == "terrorist_spawn" || kind == "counter_terrorist_spawn") {
            MapSpawn spawn;
            spawn.position = {x, y, z};
            spawn.angle = number_or(item, "angle", 0.0f);
            spawn.terrorist = kind == "terrorist_spawn";
            if (spawn.terrorist) {
                parsed.terrorist_spawns.push_back(spawn);
            } else {
                parsed.counter_terrorist_spawns.push_back(spawn);
            }
        } else if (kind == "bot_spawn") {
            MapBotSpawn bot;
            bot.position = {x, y, z};
            bot.angle = number_or(item, "angle", 0.0f);
            const std::string motion = item.value("property", "static");
            bot.motion = motion == "strafe" ? "strafe" : "static";
            parsed.bot_spawns.push_back(std::move(bot));
        } else if (kind == "bombsite_a" || kind == "bombsite_b") {
            MapZone zone;
            zone.box = make_box(x, y, z, w, d, h);
            zone.property = item.value("property", kind == "bombsite_a" ? "A" : "B");
            zone.name = item.value("name", "");
            parsed.bombsites.push_back(std::move(zone));
        } else if (kind == "buyzone") {
            MapZone zone;
            zone.box = make_box(x, y, z, w, d, h);
            zone.property = item.value("property", "both");
            zone.name = item.value("name", "");
            parsed.buyzones.push_back(std::move(zone));
        } else if (kind == "timer_zone") {
            MapZone zone;
            zone.box = make_box(x, y, z, w, d, h);
            zone.property = item.value("property", "start");
            zone.name = item.value("name", "");
            parsed.timer_zones.push_back(std::move(zone));
        } else if (kind == "light") {
            MapLight light;
            light.position = {x, y, z};
            light.color = color_or(item, "color", light.color);
            light.intensity = number_or(item, "intensity", light.intensity);
            light.radius = number_or(item, "radius", light.radius);
            parsed.lights.push_back(light);
        } else if (kind == "prop_static" || kind == "prop") {
            MapProp prop;
            prop.model = item.value("model", "");
            prop.position = {x, y, z};
            prop.angle = number_or(item, "angle", 0.0f);
            prop.scale = number_or(item, "scale", 1.0f);
            prop.name = item.value("name", "");
            if (!prop.model.empty()) {
                parsed.props.push_back(std::move(prop));
            }
        }
    }
    map = std::move(parsed);
    return true;
}

} // namespace

bool load_runtime_map(const std::string& path, RuntimeMap& map, std::string& error) {
    try {
        if (std::filesystem::path{path}.extension() == ".bsp") {
            std::string payload;
            BspInfo info;
            if (!load_bsp_payload(path, payload, info, error)) {
                return false;
            }
            const json root = json::parse(payload);
            return parse_runtime_map(root, map, error);
        }

        std::ifstream in{path, std::ios::binary};
        if (!in) {
            error = "cannot open map: " + path;
            return false;
        }
        json root;
        in >> root;
        return parse_runtime_map(root, map, error);
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

namespace {

void check_box(const Aabb& box, const char* label, std::vector<std::string>& issues) {
    if (!is_finite(box.min) || !is_finite(box.max)) {
        issues.push_back(std::string{label} + " has non-finite bounds.");
        return;
    }
    if (box.max.x <= box.min.x || box.max.y <= box.min.y || box.max.z <= box.min.z) {
        issues.push_back(std::string{label} + " has zero or inverted size.");
    }
}

} // namespace

std::vector<std::string> validate_runtime_map(const RuntimeMap& map) {
    std::vector<std::string> issues;
    if (map.brushes.empty() && map.props.empty()) {
        issues.push_back("Map has no brushes or props.");
    }
    if (map.terrorist_spawns.empty()) {
        issues.push_back("Map has no terrorist spawns.");
    }
    if (map.counter_terrorist_spawns.empty()) {
        issues.push_back("Map has no counter-terrorist spawns.");
    }
    if (map.bombsites.empty() && !is_practice_map(map.name, !map.bot_spawns.empty())) {
        issues.push_back("Map has no bombsites.");
    }
    for (const MapBrush& brush : map.brushes) {
        check_box(brush.box, "Brush", issues);
    }
    for (const MapZone& site : map.bombsites) {
        check_box(site.box, "Bombsite", issues);
    }
    for (const MapSpawn& spawn : map.terrorist_spawns) {
        if (!is_finite(spawn.position)) {
            issues.push_back("Terrorist spawn has a non-finite origin.");
        }
    }
    for (const MapSpawn& spawn : map.counter_terrorist_spawns) {
        if (!is_finite(spawn.position)) {
            issues.push_back("Counter-terrorist spawn has a non-finite origin.");
        }
    }
    return issues;
}

} // namespace ose::maps
