#include "editor/wrench/compiler.h"

#include "game/maps/map_geometry.h"
#include "game/maps/omap.h"
#include "game/maps/wmap_loader.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>

namespace ose::editor {
namespace {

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

[[nodiscard]] maps::RuntimeMap runtime_map_from_editor(const editor::WrenchMap& source) {
    maps::RuntimeMap map;
    map.name = source.name;
    map.author = source.author;
    for (const editor::MapObject& object : source.objects) {
        switch (object.kind) {
        case editor::ObjectKind::brush: {
            maps::MapBrush brush;
            brush.box = {{object.x, object.y, object.z},
                         {object.x + object.w, object.y + object.d, object.z + object.h}};
            brush.slope_height = object.slope_height;
            brush.planes = editor::world_planes(object);
            brush.faces = object.faces;
            brush.material = object.material;
            brush.name = object.name;
            map.brushes.push_back(std::move(brush));
            break;
        }
        case editor::ObjectKind::terrorist_spawn:
        case editor::ObjectKind::counter_terrorist_spawn: {
            maps::MapSpawn spawn;
            spawn.position = {object.x, object.y, object.z};
            spawn.angle = object.angle;
            spawn.terrorist = object.kind == editor::ObjectKind::terrorist_spawn;
            if (spawn.terrorist) {
                map.terrorist_spawns.push_back(spawn);
            } else {
                map.counter_terrorist_spawns.push_back(spawn);
            }
            break;
        }
        case editor::ObjectKind::bombsite_a:
        case editor::ObjectKind::bombsite_b:
        case editor::ObjectKind::buyzone: {
            maps::MapZone zone;
            zone.box = {{object.x, object.y, object.z},
                        {object.x + object.w, object.y + object.d, object.z + object.h}};
            zone.property =
                object.property.empty()
                    ? (object.kind == editor::ObjectKind::buyzone
                           ? "both"
                           : (object.kind == editor::ObjectKind::bombsite_a ? "A" : "B"))
                    : object.property;
            zone.name = object.name;
            if (object.kind == editor::ObjectKind::buyzone) {
                map.buyzones.push_back(std::move(zone));
            } else {
                map.bombsites.push_back(std::move(zone));
            }
            break;
        }
        case editor::ObjectKind::light: {
            maps::MapLight light;
            light.position = {object.x, object.y, object.z};
            light.color = object.light_color;
            light.intensity = object.light_intensity;
            light.radius = object.light_radius;
            light.spot = object.light_spot;
            light.dynamic = object.light_dynamic;
            light.direction = maps::aim_direction(object.light_yaw, object.light_pitch);
            light.cone_degrees = object.light_cone;
            map.lights.push_back(light);
            break;
        }
        case editor::ObjectKind::bot_spawn: {
            maps::MapBotSpawn bot;
            bot.position = {object.x, object.y, object.z};
            bot.angle = object.angle;
            bot.motion = object.property == "strafe" ? "strafe" : "static";
            map.bot_spawns.push_back(std::move(bot));
            break;
        }
        case editor::ObjectKind::prop_static: {
            maps::MapProp prop;
            prop.model = object.model;
            prop.position = {object.x, object.y, object.z};
            prop.angle = object.angle;
            prop.scale = object.scale;
            prop.name = object.name;
            map.props.push_back(std::move(prop));
            break;
        }
        }
    }
    return map;
}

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

    const maps::RuntimeMap runtime = runtime_map_from_editor(map);
    std::vector<maps::GeometryChunk> chunks = maps::build_map_chunks(runtime);
    maps::BakedData baked;
    std::string bake_error;
    if (!maps::bake_map(runtime, chunks, baked, bake_error)) {
        issue(bake_error);
    }
    result.stats.chunks = chunks.size();
    for (const auto& chunk : chunks) {
        result.stats.triangles += chunk.mesh.indices.size() / 3;
    }
    result.document = maps::encode_omap(runtime, chunks, baked);
    result.checksum = fnv1a(result.document);
    result.ok = result.issues.empty();
    return result;
}

bool write_compiled_document(const std::string& path, const WrenchMap& map, std::string& error) {
    return write_compiled_document(path, compile_document(map), error);
}

bool write_compiled_document(const std::string& path, const CompileResult& compiled, std::string& error) {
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
