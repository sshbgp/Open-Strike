#pragma once

#include "engine/collision/collision.h"
#include "game/maps/map_bake.h"
#include "game/maps/map_geometry.h"
#include "game/maps/wmap_loader.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ose::maps {

// Compiled runtime map (.omap). Wrench compiles a validated .wmap source into this binary.
//
// Layout (little-endian): a 32-byte header { magic "OSOMAP01", u32 version, u32 section count,
// u64 file size, u64 FNV-1a checksum of every byte after the header }, then a table of
// { u32 type, u32 flags, u64 offset, u64 size } entries, then the section bodies.
//
// Sections: META (name, author), MATERIALS (name table), BRUSHES (collision and combat shapes),
// GEOMETRY (render chunks, built at compile time), ENTITIES (spawns, bot spawns, zones, lights,
// props), BVH (the three static collision trees, built at compile time), PVS (cell visibility),
// LIGHTMAPS (baked RGB8 atlas) and NAVMESH (bot graph). Empty PVS, LIGHTMAPS or NAVMESH bodies
// mean "none baked"; every other body is validated.
inline constexpr std::uint32_t kOmapVersion = 3;

struct CompiledMap {
    RuntimeMap map;
    std::vector<GeometryChunk> chunks;
    StaticBvhs bvh;  // over the brushes, in the order add_brush_to_collision adds them
    BakedData baked; // lightmap, PVS and navmesh as decoded
};

[[nodiscard]] std::string encode_omap(const RuntimeMap& map,
                                      const std::vector<GeometryChunk>& chunks,
                                      const BakedData& baked);
// Verifies magic, version, checksum, section bounds and every count before decoding.
[[nodiscard]] bool decode_omap(std::string_view bytes, CompiledMap& out, std::string& error);
[[nodiscard]] bool load_compiled_map(const std::string& path, CompiledMap& out, std::string& error);
// Fills `world` from the compiled brushes and installs the stored BVH (no rebuild). Fails if the
// stored trees do not match the brush lists.
[[nodiscard]] bool build_compiled_collision(CompiledMap& map, CollisionWorld& world,
                                            std::string& error);

} // namespace ose::maps
