#pragma once

#include "game/maps/wmap_loader.h"

#include <string>

namespace ose::maps {

// Imports a Quake/Valve-220 TrenchBroom .map into runtime map data. Arbitrary
// convex brushes are currently reduced to their world-space AABB for collision
// and blockout rendering; entity origins, spawns, zones, lights and props are
// preserved.
[[nodiscard]] bool load_trenchbroom_map(const std::string& path, RuntimeMap& map,
                                        std::string& error);

[[nodiscard]] bool save_runtime_map(const std::string& path, const RuntimeMap& map,
                                    std::string& error);

} // namespace ose::maps
