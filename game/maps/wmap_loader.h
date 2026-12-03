#pragma once

#include "engine/collision/collision.h"
#include "engine/core/math.h"

#include <string>
#include <vector>

namespace ose::maps {

struct MapBrush {
    Aabb box;
    float slope_height = 0.0f; // rise along +X across the brush width
    std::vector<Plane> planes; // arbitrary convex brush (empty for box/slope brushes)
    std::string material = "default";
    std::string name;
};

struct MapSpawn {
    Vec3 position{};
    float angle = 0.0f;
    bool terrorist = false;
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
    std::vector<MapZone> bombsites;
    std::vector<MapZone> buyzones;
    std::vector<MapLight> lights;
    std::vector<MapProp> props;

    [[nodiscard]] bool empty() const {
        return brushes.empty() && props.empty();
    }
};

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
