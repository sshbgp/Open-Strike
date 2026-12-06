#include "editor/wrench/compiler.h"

#include <nlohmann/json.hpp>

#include "game/maps/wmap_loader.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>

namespace ose::editor {
namespace {

using json = nlohmann::json;

[[nodiscard]] bool point_inside_brush(const MapObject& point, const MapObject& brush) {
    if (brush.kind != ObjectKind::brush) {
        return false;
    }
    const float x0 = std::min(brush.x, brush.x + brush.w);
    const float y0 = std::min(brush.y, brush.y + brush.d);
    const float z0 = std::min(brush.z, brush.z + brush.h);
    const float x1 = std::max(brush.x, brush.x + brush.w);
    const float y1 = std::max(brush.y, brush.y + brush.d);
    const float z1 = std::max(brush.z, brush.z + brush.h);
    return point.x > x0 && point.x < x1 && point.y > y0 && point.y < y1 && point.z > z0 &&
           point.z < z1;
}

[[nodiscard]] std::uint64_t fnv1a(const std::string& text) {
    std::uint64_t hash = 1469598103934665603ull;
    for (const unsigned char value : text) {
        hash ^= value;
        hash *= 1099511628211ull;
    }
    return hash;
}

[[nodiscard]] bool write_atomic(const std::string& path, const std::string& text,
                                std::string& error) {
    try {
        const std::filesystem::path target{path};
        if (!target.parent_path().empty()) {
            std::filesystem::create_directories(target.parent_path());
        }
        const std::filesystem::path temporary = target.string() + ".tmp";
        {
            std::ofstream out{temporary, std::ios::binary | std::ios::trunc};
            if (!out) {
                error = "cannot open compiled map temp file: " + temporary.string();
                return false;
            }
            out << text;
            if (!out) {
                error = "failed while writing compiled map temp file";
                return false;
            }
        }
        std::error_code ec;
        std::filesystem::rename(temporary, target, ec);
        if (ec) {
            std::filesystem::remove(target, ec);
            ec.clear();
            std::filesystem::rename(temporary, target, ec);
        }
        if (ec) {
            error = "cannot commit compiled map: " + ec.message();
            return false;
        }
        return true;
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

} // namespace

CompileResult compile_document(const WrenchMap& source) {
    CompileResult result;
    WrenchMap map = source;
    ensure_document_ids(map);

    const auto issue = [&](std::string text) { result.issues.push_back(std::move(text)); };
    std::size_t terrorist_spawns = 0;
    std::size_t counter_spawns = 0;
    std::size_t bombsite_a = 0;
    std::size_t bombsite_b = 0;
    std::size_t buyzones = 0;
    std::size_t bot_spawns = 0;
    for (const MapObject& object : map.objects) {
        switch (object.kind) {
        case ObjectKind::brush:
            ++result.stats.brushes;
            if (object.w <= 0.0f || object.d <= 0.0f || object.h <= 0.0f) {
                issue(std::format("Brush '{}' has a non-positive dimension.", object.name));
            }
            break;
        case ObjectKind::terrorist_spawn:
            ++terrorist_spawns;
            ++result.stats.spawns;
            break;
        case ObjectKind::counter_terrorist_spawn:
            ++counter_spawns;
            ++result.stats.spawns;
            break;
        case ObjectKind::bombsite_a:
            ++bombsite_a;
            ++result.stats.zones;
            break;
        case ObjectKind::bombsite_b:
            ++bombsite_b;
            ++result.stats.zones;
            break;
        case ObjectKind::buyzone:
            ++buyzones;
            ++result.stats.zones;
            break;
        case ObjectKind::light:
            ++result.stats.lights;
            break;
        case ObjectKind::bot_spawn:
            ++bot_spawns;
            ++result.stats.spawns;
            break;
        case ObjectKind::prop_static:
            ++result.stats.props;
            if (object.model.empty()) {
                issue(std::format("Prop '{}' has no model path.", object.name));
            }
            break;
        }
    }
    if (terrorist_spawns == 0) {
        issue("Map has no terrorist spawn.");
    }
    if (counter_spawns == 0) {
        issue("Map has no counter-terrorist spawn.");
    }
    // Practice/aim maps don't need bombsites or buy zones; competitive maps do.
    const bool defuse = !maps::is_practice_map(map.name, bot_spawns > 0);
    if (defuse && (bombsite_a == 0 || bombsite_b == 0)) {
        issue("Map must define bombsite A and bombsite B.");
    }
    if (defuse && buyzones == 0) {
        issue("Map has no buy zone.");
    }
    for (const MapObject& object : map.objects) {
        if (object.kind != ObjectKind::terrorist_spawn &&
            object.kind != ObjectKind::counter_terrorist_spawn &&
            object.kind != ObjectKind::bot_spawn) {
            continue;
        }
        for (const MapObject& brush : map.objects) {
            if (point_inside_brush(object, brush)) {
                issue(std::format("Spawn '{}' is inside brush '{}'.", object.name, brush.name));
                break;
            }
        }
    }

    json root;
    root["format"] = "openstrike-compiled-map";
    root["version"] = 1;
    root["source_name"] = map.name;
    root["source_author"] = map.author;
    root["stats"] = {{"brushes", result.stats.brushes},
                     {"spawns", result.stats.spawns},
                     {"zones", result.stats.zones},
                     {"lights", result.stats.lights},
                     {"props", result.stats.props}};
    root["layers"] = json::array();
    for (const MapLayer& layer : map.layers) {
        root["layers"].push_back({{"id", layer.id},
                                  {"name", layer.name},
                                  {"visible", layer.visible},
                                  {"locked", layer.locked}});
    }
    root["objects"] = json::array();
    for (const MapObject& object : map.objects) {
        root["objects"].push_back({{"id", object.id},
                                   {"kind", object_kind_name(object.kind)},
                                   {"name", object.name},
                                   {"layer", object.layer},
                                   {"group", object.group},
                                   {"hidden", object.hidden},
                                   {"locked", object.locked},
                                   {"x", object.x},
                                   {"y", object.y},
                                   {"z", object.z},
                                   {"w", object.w},
                                   {"d", object.d},
                                   {"h", object.h},
                                   {"slope_height", object.slope_height},
                                   {"planes",
                                    [&] {
                                        json values = json::array();
                                        for (const Plane& plane : world_planes(object)) {
                                            values.push_back({{"nx", plane.normal.x},
                                                              {"ny", plane.normal.y},
                                                              {"nz", plane.normal.z},
                                                              {"distance", plane.distance}});
                                        }
                                        return values;
                                    }()},
                                   {"faces", faces_json(object.faces)},
                                   {"angle", object.angle},
                                   {"material", object.material},
                                   {"property", object.property},
                                   {"properties",
                                    [&] {
                                        json values = json::array();
                                        for (const MapProperty& property : object.properties) {
                                            values.push_back(
                                                {{"key", property.key}, {"value", property.value}});
                                        }
                                        return values;
                                    }()},
                                   {"model", object.model},
                                   {"scale", object.scale}});
    }
    const std::string body = root.dump(2);
    result.checksum = fnv1a(body);
    root["checksum"] = std::format("{:016x}", result.checksum);
    result.document = root.dump(2) + "\n";
    result.ok = result.issues.empty();
    return result;
}

bool write_compiled_document(const std::string& path, const WrenchMap& map, std::string& error) {
    const CompileResult compiled = compile_document(map);
    if (!compiled.ok) {
        if (compiled.issues.empty()) {
            error = "map compilation failed";
        } else {
            error = compiled.issues.front();
        }
        return false;
    }
    return write_atomic(path, compiled.document, error);
}

} // namespace ose::editor
