#pragma once

#include "engine/collision/collision.h"
#include "engine/core/math.h"

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <vector>

namespace ose::maps {

// Texture of one convex-brush face. Empty material = the brush's material.
// UVs are world-aligned (planar projection on the dominant axis), in 64-unit texture tiles.
struct FaceTexture {
    std::string material;
    float offset_u = 0.0f;
    float offset_v = 0.0f;
    float scale_u = 1.0f;
    float scale_v = 1.0f;
    float rotation = 0.0f; // degrees
};

// Parses an object's optional "faces" array (scales clamped so bad files cannot divide by zero).
[[nodiscard]] std::vector<FaceTexture> parse_faces(const nlohmann::json& item);

struct MapBrush {
    Aabb box;
    float slope_height = 0.0f;      // rise along +X across the brush width
    std::vector<Plane> planes;      // arbitrary convex brush (empty for box/slope brushes)
    std::vector<FaceTexture> faces; // parallel to planes; may be empty
    std::string material = "default";
    std::string name;
};

struct MapSpawn {
    Vec3 position{};
    float angle = 0.0f;
    bool terrorist = false;
};

// Practice-target spawn (aim training maps). `motion` is "static" or "strafe".
struct MapBotSpawn {
    Vec3 position{};
    float angle = 0.0f;
    std::string motion = "static";
};

struct MapZone {
    Aabb box;
    std::string property;
    std::string name;
};

struct MapLight {
    Vec3 position{};
    Vec3 color{1.0f, 0.95f, 0.85f};
    float intensity = 1.0f;
    float radius = 512.0f;
};

struct MapProp {
    std::string model;
    Vec3 position{};
    float angle = 0.0f;
    float scale = 1.0f;
    std::string name;
};

struct RuntimeMap {
    std::string name;
    std::string author;
    std::vector<MapBrush> brushes;
    std::vector<MapSpawn> terrorist_spawns;
    std::vector<MapSpawn> counter_terrorist_spawns;
    std::vector<MapBotSpawn> bot_spawns;
    std::vector<MapZone> bombsites;
    std::vector<MapZone> buyzones;
    // Movement-mode triggers (surf/kz): property "start", "end", "reset" or "checkpoint".
    std::vector<MapZone> timer_zones;
    std::vector<MapLight> lights;
    std::vector<MapProp> props;

    [[nodiscard]] bool empty() const {
        return brushes.empty() && props.empty();
    }
};

// Practice/aim maps ("aim_", "training_" or any map with practice-bot spawns) do not
// need bombsites or buy zones; every other map is validated as a competitive map.
[[nodiscard]] inline bool is_practice_map(const std::string& name, bool has_bot_spawns) {
    return has_bot_spawns || name.starts_with("aim_") || name.starts_with("training_") ||
           name.starts_with("surf_") || name.starts_with("kz_");
}

inline void add_brush_to_collision(CollisionWorld& world, const MapBrush& brush) {
    if (brush.planes.size() >= 4) {
        world.add_convex(brush.box, brush.planes);
    } else if (brush.slope_height != 0.0f) {
        world.add_slope(brush.box, brush.slope_height);
    } else {
        world.add_box(brush.box);
    }
}

// Loads the Wrench `.wmap` JSON format into runtime/collision data.
[[nodiscard]] bool load_runtime_map(const std::string& path, RuntimeMap& map, std::string& error);

// Returns human-readable gameplay/geometry issues for a runtime map.
[[nodiscard]] std::vector<std::string> validate_runtime_map(const RuntimeMap& map);

} // namespace ose::maps
