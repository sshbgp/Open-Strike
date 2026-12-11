#pragma once

#include "game/maps/map_geometry.h"
#include "game/maps/wmap_loader.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ose::maps {

// Baked lightmap atlas (RGB8). A stored byte b is irradiance b / 255 * kLightmapRange, so the
// bright end of a sun-lit floor next to a lamp still fits in 8 bits.
inline constexpr float kLightmapRange = 4.0f;
inline constexpr std::uint32_t kMaxLightmapSize = 4096;

struct LightmapImage {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgb; // width * height * 3, row-major, row 0 at the top

    [[nodiscard]] bool empty() const {
        return width == 0 || height == 0;
    }
};

// Packs every face patch in `chunks` into one atlas, writes each vertex's atlas UV, and bakes
// every light that is not `dynamic` into the texels: Lambert, distance falloff, spot cone and
// shadows from the map's brushes. Sky light and the sun are not baked; the shader adds them.
// Fails (and leaves `out` empty) if the atlas would exceed kMaxLightmapSize.
[[nodiscard]] bool bake_lightmaps(const RuntimeMap& map, std::vector<GeometryChunk>& chunks,
                                  LightmapImage& out, std::string& error);

} // namespace ose::maps
