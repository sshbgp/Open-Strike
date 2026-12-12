#pragma once

#include "game/maps/map_geometry.h"

#include <string>

namespace ose::maps {

// Loads triangle geometry from a .gltf or .glb file. Images/textures are not
// decoded yet; PBR base-colour factors are applied as vertex colours.
[[nodiscard]] bool load_gltf_mesh(const std::string& path, GeometryMesh& mesh, std::string& error);

// Retain mesh nodes as independent culling units for static map scenery.
[[nodiscard]] bool load_gltf_parts(const std::string& path, std::vector<GeometryMesh>& parts,
                                   std::string& error);

} // namespace ose::maps
