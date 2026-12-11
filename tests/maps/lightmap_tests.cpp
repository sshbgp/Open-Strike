#include "game/maps/lightmap_bake.h"
#include "game/maps/map_geometry.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace {

using ose::maps::GeometryChunk;
using ose::maps::LightmapImage;
using ose::maps::MapBrush;
using ose::maps::MapLight;
using ose::maps::RuntimeMap;

MapBrush brush_at(const char* name, ose::Aabb box) {
    MapBrush brush;
    brush.name = name;
    brush.material = "concrete";
    brush.box = box;
    return brush;
}

// A 256 x 256 floor (top face at z = 0), optionally with a block hanging over its centre.
RuntimeMap floor_map(bool with_blocker) {
    RuntimeMap map;
    map.name = "bake_test";
    map.brushes.push_back(brush_at("floor", {{0.0f, 0.0f, -16.0f}, {256.0f, 256.0f, 0.0f}}));
    if (with_blocker) {
        map.brushes.push_back(
            brush_at("blocker", {{100.0f, 100.0f, 40.0f}, {156.0f, 156.0f, 60.0f}}));
    }
    return map;
}

MapLight overhead_light() {
    MapLight light;
    light.position = {128.0f, 128.0f, 200.0f};
    light.radius = 1000.0f;
    light.intensity = 1.0f;
    return light;
}

// Lightmap texel at the centre of the floor's top face (chunk 0, patch 0 is its +Z face).
std::array<std::uint8_t, 3> floor_centre(const std::vector<GeometryChunk>& chunks,
                                         const LightmapImage& lightmap) {
    const ose::maps::LightPatch& patch = chunks.at(0).mesh.patches.at(0);
    float u = 0.0f;
    float v = 0.0f;
    for (uint32_t i = 0; i < patch.vertex_count; ++i) {
        u += chunks[0].mesh.vertices[patch.first_vertex + i].lightmap_u;
        v += chunks[0].mesh.vertices[patch.first_vertex + i].lightmap_v;
    }
    u /= static_cast<float>(patch.vertex_count);
    v /= static_cast<float>(patch.vertex_count);
    const auto x = static_cast<std::size_t>(u * static_cast<float>(lightmap.width));
    const auto y = static_cast<std::size_t>(v * static_cast<float>(lightmap.height));
    const std::size_t index = (y * lightmap.width + x) * 3;
    return {lightmap.rgb.at(index), lightmap.rgb.at(index + 1), lightmap.rgb.at(index + 2)};
}

bool bake(const RuntimeMap& map, std::vector<GeometryChunk>& chunks, LightmapImage& lightmap) {
    chunks = ose::maps::build_map_chunks(map);
    std::string error;
    const bool ok = ose::maps::bake_lightmaps(map, chunks, lightmap, error);
    EXPECT_TRUE(ok) << error;
    return ok;
}

} // namespace

TEST(LightmapBake, EmptyMapBakesNoAtlas) {
    RuntimeMap map;
    std::vector<GeometryChunk> chunks;
    LightmapImage lightmap;
    std::string error;
    EXPECT_TRUE(ose::maps::bake_lightmaps(map, chunks, lightmap, error)) << error;
    EXPECT_TRUE(lightmap.empty());
}

TEST(LightmapBake, OverheadLightLightsTheUnblockedFloor) {
    RuntimeMap map = floor_map(false);
    map.lights.push_back(overhead_light());
    std::vector<GeometryChunk> chunks;
    LightmapImage lightmap;
    ASSERT_TRUE(bake(map, chunks, lightmap));
    const auto centre = floor_centre(chunks, lightmap);
    EXPECT_GT(centre[0], 0);
    EXPECT_GT(centre[1], 0);
    EXPECT_GT(centre[2], 0);
}

TEST(LightmapBake, BlockerCastsAShadowOnTheFloorBelowIt) {
    RuntimeMap map = floor_map(true);
    map.lights.push_back(overhead_light());
    std::vector<GeometryChunk> chunks;
    LightmapImage lightmap;
    ASSERT_TRUE(bake(map, chunks, lightmap));
    const auto centre = floor_centre(chunks, lightmap);
    EXPECT_EQ(centre[0], 0);
    EXPECT_EQ(centre[1], 0);
    EXPECT_EQ(centre[2], 0);
}

TEST(LightmapBake, DynamicLightsAreLeftOutOfTheLightmap) {
    RuntimeMap map = floor_map(false);
    MapLight light = overhead_light();
    light.dynamic = true;
    map.lights.push_back(light);
    std::vector<GeometryChunk> chunks;
    LightmapImage lightmap;
    ASSERT_TRUE(bake(map, chunks, lightmap));
    EXPECT_EQ(floor_centre(chunks, lightmap)[0], 0);
}

TEST(LightmapBake, SpotLightOnlyLightsInsideItsCone) {
    // Straight down onto the floor centre: inside a 30 degree cone.
    RuntimeMap down = floor_map(false);
    MapLight spot = overhead_light();
    spot.spot = true;
    spot.direction = ose::maps::aim_direction(0.0f, -90.0f);
    spot.cone_degrees = 30.0f;
    down.lights.push_back(spot);
    std::vector<GeometryChunk> chunks;
    LightmapImage lightmap;
    ASSERT_TRUE(bake(down, chunks, lightmap));
    EXPECT_GT(floor_centre(chunks, lightmap)[0], 0);

    // Aimed level: the floor centre is 90 degrees off-axis, outside the cone.
    RuntimeMap level = floor_map(false);
    spot.direction = ose::maps::aim_direction(0.0f, 0.0f);
    level.lights.push_back(spot);
    ASSERT_TRUE(bake(level, chunks, lightmap));
    EXPECT_EQ(floor_centre(chunks, lightmap)[0], 0);
}

TEST(LightmapBake, LightmapTexelsStayInsideTheAtlas) {
    RuntimeMap map = floor_map(true);
    map.lights.push_back(overhead_light());
    std::vector<GeometryChunk> chunks;
    LightmapImage lightmap;
    ASSERT_TRUE(bake(map, chunks, lightmap));
    EXPECT_EQ(lightmap.rgb.size(), std::size_t{lightmap.width} * lightmap.height * 3);
    for (const GeometryChunk& chunk : chunks) {
        for (const ose::maps::LightPatch& patch : chunk.mesh.patches) {
            EXPECT_GT(patch.size_u, 0.0f);
            EXPECT_GT(patch.size_v, 0.0f);
        }
    }
}
