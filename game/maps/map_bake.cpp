#include "game/maps/map_bake.h"

#include "engine/collision/collision.h"
#include "engine/movement/movement.h"

namespace ose::maps {

bool bake_map(const RuntimeMap& map, std::vector<GeometryChunk>& chunks, BakedData& out,
              std::string& error) {
    out = {};
    if (!bake_lightmaps(map, chunks, out.lightmap, error)) {
        return false;
    }
    if (!bake_pvs(map, out.pvs, error)) {
        return false;
    }

    // Navigation: the same solids and bounds the client gives its runtime bot graph.
    if (map.brushes.empty()) {
        return true;
    }
    CollisionWorld world;
    Aabb bounds = map.brushes.front().box;
    for (const MapBrush& brush : map.brushes) {
        add_brush_to_collision(world, brush);
        bounds.min = {std::min(bounds.min.x, brush.box.min.x),
                      std::min(bounds.min.y, brush.box.min.y),
                      std::min(bounds.min.z, brush.box.min.z)};
        bounds.max = {std::max(bounds.max.x, brush.box.max.x),
                      std::max(bounds.max.y, brush.box.max.y),
                      std::max(bounds.max.z, brush.box.max.z)};
    }
    const Movement movement{make_movement_rules()};
    bots::NavGraph graph;
    graph.build(world, movement, bounds);
    out.navmesh = graph.nodes();
    return true;
}

} // namespace ose::maps
