#pragma once

#include "game/bots/bots.h"
#include "game/maps/lightmap_bake.h"
#include "game/maps/map_geometry.h"
#include "game/maps/pvs.h"
#include "game/maps/wmap_loader.h"

#include <string>
#include <vector>

namespace ose::maps {

// Everything Wrench bakes at compile time and the .omap stores (LIGHTMAPS, PVS, NAVMESH).
struct BakedData {
    LightmapImage lightmap;
    Pvs pvs;
    std::vector<bots::NavNode> navmesh; // bot navigation graph, built with make_movement_rules()
};

// Runs every bake. `chunks` gets its per-vertex lightmap UVs written.
[[nodiscard]] bool bake_map(const RuntimeMap& map, std::vector<GeometryChunk>& chunks,
                            BakedData& out, std::string& error);

} // namespace ose::maps
