#include "game/maps/trenchbroom_import.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace ose::maps {
namespace {

struct Face {
    Vec3 normal{};
    float distance = 0.0f;
    std::string texture;
};

struct Brush {
    std::vector<Face> faces;
    Aabb bounds{};
    bool valid = false;
};

struct Entity {
    std::string classname;
    Vec3 origin{};
    float angle = 0.0f;
    std::string model;
    std::string property;
    float intensity = 1.0f;
    std::vector<Brush> brushes;
};

using json = nlohmann::json;

[[nodiscard]] std::vector<std::string> tokenize(std::string_view text) {
    std::vector<std::string> tokens;
    std::size_t i = 0;
    while (i < text.size()) {
        const char c = text[i];
        if (std::isspace(static_cast<unsigned char>(c)) != 0) {
            ++i;
            continue;
        }
        if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') {
            while (i < text.size() && text[i] != '\n') {
                ++i;
            }
            continue;
        }
        if (c == '{' || c == '}' || c == '(' || c == ')') {
            tokens.emplace_back(1, c);
            ++i;
            continue;
        }
        if (c == '"') {
            ++i;
            std::string value;
            while (i < text.size() && text[i] != '"') {
                value.push_back(text[i++]);
            }
            if (i < text.size()) {
                ++i;
            }
            tokens.push_back(std::move(value));
            continue;
        }
        const std::size_t start = i;
        while (i < text.size()) {
            const char current = text[i];
            if (std::isspace(static_cast<unsigned char>(current)) != 0 || current == '{' ||
                current == '}' || current == '(' || current == ')') {
                break;
            }
            ++i;
        }
        tokens.emplace_back(text.substr(start, i - start));
    }
    return tokens;
}

[[nodiscard]] bool parse_float(const std::string& text, float& value) {
    try {
        value = std::stof(text);
        return std::isfinite(value);
    } catch (...) {
        return false;
    }
}

[[nodiscard]] bool intersect_planes(const Face& a, const Face& b, const Face& c, Vec3& point) {
    const float determinant = dot(a.normal, cross(b.normal, c.normal));
    if (std::abs(determinant) < 1.0e-5f) {
        return false;
    }
    point = (cross(b.normal, c.normal) * a.distance + cross(c.normal, a.normal) * b.distance +
             cross(a.normal, b.normal) * c.distance) /
            determinant;
    return true;
}

[[nodiscard]] bool inside_all(const std::vector<Face>& faces, const Vec3& point, float sign) {
    for (const Face& face : faces) {
        const float value = (dot(face.normal, point) - face.distance) * sign;
        if (value > 0.01f) {
            return false;
        }
    }
    return true;
}

void finish_brush(Brush& brush) {
    if (brush.faces.size() < 4) {
        return;
    }
    bool found = false;
    Vec3 min{};
    Vec3 max{};
    for (float sign : {1.0f, -1.0f}) {
        std::vector<Vec3> points;
        for (std::size_t i = 0; i < brush.faces.size(); ++i) {
            for (std::size_t j = i + 1; j < brush.faces.size(); ++j) {
                for (std::size_t k = j + 1; k < brush.faces.size(); ++k) {
                    Vec3 point;
                    if (!intersect_planes(brush.faces[i], brush.faces[j], brush.faces[k], point)) {
                        continue;
                    }
                    if (inside_all(brush.faces, point, sign)) {
                        points.push_back(point);
                    }
                }
            }
        }
        if (points.size() < 4) {
            continue;
        }
        min = points.front();
        max = points.front();
        for (const Vec3& point : points) {
            min = {std::min(min.x, point.x), std::min(min.y, point.y), std::min(min.z, point.z)};
            max = {std::max(max.x, point.x), std::max(max.y, point.y), std::max(max.z, point.z)};
        }
        if (max.x - min.x > 0.1f && max.y - min.y > 0.1f && max.z - min.z > 0.1f) {
            found = true;
            break;
        }
    }
    brush.bounds = {min, max};
    brush.valid = found;
    if (!found) {
        return;
    }

    // TrenchBroom winding can define either side of the solid consistently.
    // Make every plane outward-facing so the runtime convention is always
    // dot(normal, point) <= distance inside the brush.
    const Vec3 center = (min + max) * 0.5f;
    std::size_t outside = 0;
    for (const Face& face : brush.faces) {
        if (dot(face.normal, center) - face.distance > 0.0f) {
            ++outside;
        }
    }
    if (outside * 2 > brush.faces.size()) {
        for (Face& face : brush.faces) {
            face.normal = -face.normal;
            face.distance = -face.distance;
        }
    }
}

[[nodiscard]] Brush parse_brush(const std::vector<std::string>& tokens, std::size_t& index) {
    Brush brush;
    if (index >= tokens.size() || tokens[index] != "{") {
        return brush;
    }
    ++index;
    while (index < tokens.size() && tokens[index] != "}") {
        if (tokens[index] != "(") {
            ++index;
            continue;
        }
        std::array<Vec3, 3> points{};
        bool parsed = true;
        for (Vec3& point : points) {
            if (index >= tokens.size() || tokens[index] != "(") {
                parsed = false;
                break;
            }
            ++index;
            if (index + 2 >= tokens.size() || !parse_float(tokens[index], point.x) ||
                !parse_float(tokens[index + 1], point.y) ||
                !parse_float(tokens[index + 2], point.z)) {
                parsed = false;
                break;
            }
            index += 3;
            if (index >= tokens.size() || tokens[index] != ")") {
                parsed = false;
                break;
            }
            ++index;
        }
        if (!parsed || index >= tokens.size()) {
            break;
        }
        Face face;
        face.texture = tokens[index++];
        face.normal = normalized(cross(points[1] - points[0], points[2] - points[0]));
        face.distance = dot(face.normal, points[0]);
        brush.faces.push_back(std::move(face));
        while (index < tokens.size() && tokens[index] != "(" && tokens[index] != "}") {
            ++index;
        }
    }
    if (index < tokens.size() && tokens[index] == "}") {
        ++index;
    }
    finish_brush(brush);
    return brush;
}

[[nodiscard]] Vec3 parse_origin(const std::string& text) {
    std::istringstream stream{text};
    Vec3 origin{};
    stream >> origin.x >> origin.y >> origin.z;
    return origin;
}

[[nodiscard]] std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

[[nodiscard]] bool parse_map(const std::vector<std::string>& tokens, std::vector<Entity>& entities,
                             std::string& error) {
    std::size_t index = 0;
    while (index < tokens.size()) {
        if (tokens[index] != "{") {
            ++index;
            continue;
        }
        ++index;
        Entity entity;
        while (index < tokens.size() && tokens[index] != "}") {
            if (tokens[index] == "{") {
                Brush brush = parse_brush(tokens, index);
                if (brush.valid) {
                    entity.brushes.push_back(std::move(brush));
                }
                continue;
            }
            const std::string key = tokens[index++];
            if (index >= tokens.size()) {
                break;
            }
            const std::string value = tokens[index++];
            if (key == "classname") {
                entity.classname = value;
            } else if (key == "origin") {
                entity.origin = parse_origin(value);
            } else if (key == "angle" || key == "_angle") {
                (void)parse_float(value, entity.angle);
            } else if (key == "model") {
                entity.model = value;
            } else if (key == "site" || key == "targetname" || key == "message") {
                entity.property = value;
            } else if (key == "light" || key == "_light") {
                (void)parse_float(value, entity.intensity);
            }
        }
        if (index < tokens.size() && tokens[index] == "}") {
            ++index;
        }
        entities.push_back(std::move(entity));
    }
    if (entities.empty()) {
        error = "no entities found in .map";
        return false;
    }
    return true;
}

void append_brushes(RuntimeMap& map, const Entity& entity) {
    for (const Brush& brush : entity.brushes) {
        MapBrush output;
        output.box = brush.bounds;
        output.name = entity.classname;
        if (!brush.faces.empty() && !brush.faces.front().texture.empty()) {
            output.material = brush.faces.front().texture;
        }
        output.planes.reserve(brush.faces.size());
        for (const Face& face : brush.faces) {
            if (is_finite(face.normal) && std::isfinite(face.distance)) {
                output.planes.push_back({face.normal, face.distance});
            }
        }
        map.brushes.push_back(std::move(output));
    }
}

[[nodiscard]] std::string site_name(const Entity& entity) {
    const std::string value = lower(entity.property);
    return value.find('b') != std::string::npos ? "B" : "A";
}

} // namespace

bool load_trenchbroom_map(const std::string& path, RuntimeMap& map, std::string& error) {
    std::ifstream in{path, std::ios::binary};
    if (!in) {
        error = "cannot open .map: " + path;
        return false;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    const std::vector<std::string> tokens = tokenize(buffer.str());
    std::vector<Entity> entities;
    if (!parse_map(tokens, entities, error)) {
        return false;
    }

    RuntimeMap parsed;
    parsed.name = std::filesystem::path(path).stem().string();
    parsed.author = "TrenchBroom import";
    for (const Entity& entity : entities) {
        const std::string kind = lower(entity.classname);
        if (kind == "worldspawn" || kind == "func_detail" || kind == "func_brush") {
            append_brushes(parsed, entity);
        } else if (kind == "info_player_terrorist" || kind == "info_player_counterterrorist") {
            MapSpawn spawn;
            spawn.position = entity.origin;
            spawn.angle = entity.angle;
            spawn.terrorist = kind == "info_player_terrorist";
            if (spawn.terrorist) {
                parsed.terrorist_spawns.push_back(spawn);
            } else {
                parsed.counter_terrorist_spawns.push_back(spawn);
            }
        } else if (kind == "func_bomb_target") {
            if (!entity.brushes.empty()) {
                MapZone zone;
                zone.box = entity.brushes.front().bounds;
                zone.property = site_name(entity);
                zone.name = "bombsite_" + lower(zone.property);
                parsed.bombsites.push_back(std::move(zone));
            }
        } else if (kind == "func_buyzone") {
            if (!entity.brushes.empty()) {
                MapZone zone;
                zone.box = entity.brushes.front().bounds;
                zone.property = entity.property.empty() ? "both" : entity.property;
                zone.name = "buyzone";
                parsed.buyzones.push_back(std::move(zone));
            }
        } else if (kind == "light" || kind == "light_spot") {
            MapLight light;
            light.position = entity.origin;
            light.intensity = std::max(entity.intensity, 0.1f);
            parsed.lights.push_back(light);
        } else if (kind == "prop_static" || kind == "prop_dynamic" || kind == "prop") {
            MapProp prop;
            prop.model = entity.model;
            prop.position = entity.origin;
            prop.angle = entity.angle;
            prop.name = entity.classname;
            if (!prop.model.empty()) {
                parsed.props.push_back(std::move(prop));
            }
        } else if (!entity.brushes.empty()) {
            append_brushes(parsed, entity);
        }
    }

    if (parsed.brushes.empty() && parsed.props.empty()) {
        error = "no brushes or props found in .map";
        return false;
    }
    map = std::move(parsed);
    return true;
}

bool save_runtime_map(const std::string& path, const RuntimeMap& map, std::string& error) {
    try {
        json root;
        root["format"] = "openstrike-wmap";
        root["version"] = 2;
        root["name"] = map.name;
        root["author"] = map.author;
        root["objects"] = json::array();

        const auto push_box = [&](const char* kind, const Aabb& box, const std::string& name,
                                  const std::string& material, const std::string& property) {
            root["objects"].push_back({{"kind", kind},
                                       {"name", name},
                                       {"x", box.min.x},
                                       {"y", box.min.y},
                                       {"z", box.min.z},
                                       {"w", box.max.x - box.min.x},
                                       {"d", box.max.y - box.min.y},
                                       {"h", box.max.z - box.min.z},
                                       {"angle", 0.0f},
                                       {"material", material},
                                       {"property", property}});
        };
        for (const MapBrush& brush : map.brushes) {
            json item = {{"kind", "brush"},
                         {"name", brush.name},
                         {"x", brush.box.min.x},
                         {"y", brush.box.min.y},
                         {"z", brush.box.min.z},
                         {"w", brush.box.max.x - brush.box.min.x},
                         {"d", brush.box.max.y - brush.box.min.y},
                         {"h", brush.box.max.z - brush.box.min.z},
                         {"angle", 0.0f},
                         {"material", brush.material},
                         {"property", ""},
                         {"slope_height", brush.slope_height}};
            if (!brush.planes.empty()) {
                item["planes"] = json::array();
                for (const Plane& plane : brush.planes) {
                    item["planes"].push_back({{"nx", plane.normal.x},
                                              {"ny", plane.normal.y},
                                              {"nz", plane.normal.z},
                                              {"distance", plane.distance}});
                }
            }
            root["objects"].push_back(std::move(item));
        }
        for (const MapSpawn& spawn : map.terrorist_spawns) {
            root["objects"].push_back({{"kind", "terrorist_spawn"},
                                       {"x", spawn.position.x},
                                       {"y", spawn.position.y},
                                       {"z", spawn.position.z},
                                       {"angle", spawn.angle}});
        }
        for (const MapSpawn& spawn : map.counter_terrorist_spawns) {
            root["objects"].push_back({{"kind", "counter_terrorist_spawn"},
                                       {"x", spawn.position.x},
                                       {"y", spawn.position.y},
                                       {"z", spawn.position.z},
                                       {"angle", spawn.angle}});
        }
        for (const MapZone& zone : map.bombsites) {
            push_box(lower(zone.property) == "b" ? "bombsite_b" : "bombsite_a", zone.box, zone.name,
                     "default", zone.property);
        }
        for (const MapZone& zone : map.buyzones) {
            push_box("buyzone", zone.box, zone.name, "default", zone.property);
        }
        for (const MapLight& light : map.lights) {
            root["objects"].push_back({{"kind", "light"},
                                       {"x", light.position.x},
                                       {"y", light.position.y},
                                       {"z", light.position.z},
                                       {"color", {light.color.x, light.color.y, light.color.z}},
                                       {"intensity", light.intensity},
                                       {"radius", light.radius},
                                       {"property", std::to_string(light.radius)}});
        }
        for (const MapProp& prop : map.props) {
            root["objects"].push_back({{"kind", "prop_static"},
                                       {"name", prop.name},
                                       {"model", prop.model},
                                       {"x", prop.position.x},
                                       {"y", prop.position.y},
                                       {"z", prop.position.z},
                                       {"angle", prop.angle},
                                       {"scale", prop.scale}});
        }

        const std::filesystem::path parent = std::filesystem::path(path).parent_path();
        if (!parent.empty()) {
            std::filesystem::create_directories(parent);
        }
        std::ofstream out{path, std::ios::binary | std::ios::trunc};
        if (!out) {
            error = "cannot write .wmap: " + path;
            return false;
        }
        out << root.dump(2) << '\n';
        return true;
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

} // namespace ose::maps
