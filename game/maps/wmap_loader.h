#pragma once

#include "engine/collision/collision.h"
#include "engine/core/math.h"

#include <nlohmann/json_fwd.hpp>

#include <cmath>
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
    bool spot = false;                 // lit only inside a cone around `direction`
    bool dynamic = false;              // not baked: evaluated per pixel on every surface
    Vec3 direction{0.0f, 0.0f, -1.0f}; // spot aim, unit length
    float cone_degrees = 45.0f;        // spot outer half-angle
};

// Unit direction for a yaw (around Z, 0 = +X) and pitch (0 = level, -90 = straight down).
[[nodiscard]] inline Vec3 aim_direction(float yaw_degrees, float pitch_degrees) {
    constexpr float kDegrees = 3.14159265358979323846f / 180.0f;
    const float yaw = yaw_degrees * kDegrees;
    const float pitch = pitch_degrees * kDegrees;
    return {std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
}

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
    // Legacy metadata only; the client no longer runs surf/KZ timers.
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
    return has_bot_spawns || name.starts_with("aim_") || name.starts_with("training_");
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

// Solids that block sight and light (the bake's occluders): every brush except collision-only
// ones (clip, nodraw, playerclip), which the baker must see through.
inline void add_visual_occluders(CollisionWorld& world, const RuntimeMap& map) {
    for (const MapBrush& brush : map.brushes) {
        if (brush.material == "clip" || brush.material == "nodraw" ||
            brush.material == "playerclip") {
            continue;
        }
        add_brush_to_collision(world, brush);
    }
}

// Loads the Wrench `.wmap` JSON format into runtime/collision data.
[[nodiscard]] bool load_runtime_map(const std::string& path, RuntimeMap& map, std::string& error);

// Returns human-readable gameplay/geometry issues for a runtime map.
[[nodiscard]] std::vector<std::string> validate_runtime_map(const RuntimeMap& map);

} // namespace ose::maps
