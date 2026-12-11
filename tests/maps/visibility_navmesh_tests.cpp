#include "engine/collision/collision.h"
#include "game/bots/bots.h"
#include "game/maps/omap.h"
#include "game/maps/pvs.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

namespace {

using ose::Aabb;
using ose::CollisionWorld;
using ose::Vec3;
using ose::bots::NavGraph;
using ose::bots::NavNode;
using ose::maps::CompiledMap;
using ose::maps::Pvs;

#ifdef OS_SOURCE_DIR
constexpr const char* kShipped[] = {"default", "de_small", "aim_trainer", "render_bench"};

CompiledMap load_shipped(const char* name) {
    CompiledMap compiled;
    std::string error;
    EXPECT_TRUE(ose::maps::load_compiled_map(
        std::string{OS_SOURCE_DIR} + "/assets/maps/" + name + ".omap", compiled, error))
        << name << ": " << error;
    return compiled;
}

Aabb map_bounds(const ose::maps::RuntimeMap& map) {
    Aabb bounds = map.brushes.front().box;
    for (const ose::maps::MapBrush& brush : map.brushes) {
        bounds.min = {std::min(bounds.min.x, brush.box.min.x),
                      std::min(bounds.min.y, brush.box.min.y),
                      std::min(bounds.min.z, brush.box.min.z)};
        bounds.max = {std::max(bounds.max.x, brush.box.max.x),
                      std::max(bounds.max.y, brush.box.max.y),
                      std::max(bounds.max.z, brush.box.max.z)};
    }
    return bounds;
}
#endif

// Deterministic generator so failures reproduce.
struct Lcg {
    std::uint64_t state = 0x9E3779B97F4A7C15ull;
    float next(float lo, float hi) {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        const auto unit = static_cast<float>((state >> 40) & 0xFFFFFFu) / 16777216.0f;
        return lo + (hi - lo) * unit;
    }
    std::size_t index(std::size_t count) {
        return static_cast<std::size_t>(next(0.0f, static_cast<float>(count) - 0.001f));
    }
};

} // namespace

TEST(Visibility, PvsAndNavmeshArePresentForShippedMaps) {
#ifdef OS_SOURCE_DIR
    for (const char* name : kShipped) {
        SCOPED_TRACE(name);
        const CompiledMap compiled = load_shipped(name);
        const Pvs& pvs = compiled.baked.pvs;
        ASSERT_FALSE(pvs.empty());
        EXPECT_EQ(pvs.rows.size(), pvs.cell_count() * pvs.words_per_row());
        for (std::size_t cell = 0; cell < pvs.cell_count(); ++cell) {
            EXPECT_TRUE(pvs.sees(static_cast<int>(cell), static_cast<int>(cell)));
        }
        EXPECT_FALSE(compiled.baked.navmesh.empty());
    }
#endif
}

TEST(Visibility, NoFalseNegativesOnShippedMaps) {
#ifdef OS_SOURCE_DIR
    for (const char* name : kShipped) {
        SCOPED_TRACE(name);
        const CompiledMap compiled = load_shipped(name);
        const Pvs& pvs = compiled.baked.pvs;
        CollisionWorld occluders;
        ose::maps::add_visual_occluders(occluders, compiled.map);
        const Aabb bounds = map_bounds(compiled.map);
        std::vector<Aabb> boxes;
        for (const auto& chunk : compiled.chunks) {
            boxes.push_back(chunk.bounds);
        }

        // Any chunk vertex the camera can see through open space must keep its chunk drawn.
        Lcg rng;
        int tested = 0;
        for (int trial = 0; trial < 800; ++trial) {
            const Vec3 camera{rng.next(bounds.min.x, bounds.max.x),
                              rng.next(bounds.min.y, bounds.max.y),
                              rng.next(bounds.min.z, bounds.max.z)};
            if (occluders.segment_blocked(camera, camera) || compiled.chunks.empty()) {
                continue;
            }
            const std::size_t chunk = rng.index(compiled.chunks.size());
            const auto& vertices = compiled.chunks[chunk].mesh.vertices;
            if (vertices.empty()) {
                continue;
            }
            // Nudged 2% toward the camera so the surface itself is not counted as a blocker.
            const Vec3 target = vertices[rng.index(vertices.size())].position;
            const Vec3 probe = target + (camera - target) * 0.02f;
            if (occluders.segment_blocked(camera, probe)) {
                continue;
            }
            ++tested;
            const auto visible = ose::maps::pvs_chunk_visibility(pvs, camera, boxes);
            EXPECT_EQ(visible[chunk], 1) << "trial " << trial << " chunk " << chunk;
        }
        EXPECT_GT(tested, 50);
    }
#endif
}

TEST(Visibility, CullsChunksInCellsTheCameraCannotSee) {
    Pvs pvs;
    pvs.origin = {0.0f, 0.0f, 0.0f};
    pvs.cell_size = 256.0f;
    pvs.nx = 4;
    pvs.ny = 1;
    pvs.nz = 1;
    pvs.rows = {std::uint64_t{1}, std::uint64_t{2}, std::uint64_t{4},
                std::uint64_t{8}}; // self only
    // Chunk 0 is in the camera's cell, chunk 1 is two cells away (beyond the one-cell margin).
    const std::vector<Aabb> boxes{{{10.0f, 10.0f, 10.0f}, {20.0f, 20.0f, 20.0f}},
                                  {{800.0f, 10.0f, 10.0f}, {810.0f, 20.0f, 20.0f}}};
    const auto visible = ose::maps::pvs_chunk_visibility(pvs, {10.0f, 10.0f, 10.0f}, boxes);
    EXPECT_EQ(visible[0], 1);
    EXPECT_EQ(visible[1], 0);
    // A camera outside the grid sees everything.
    const auto outside = ose::maps::pvs_chunk_visibility(pvs, {-500.0f, 0.0f, 0.0f}, boxes);
    EXPECT_EQ(outside[0], 1);
    EXPECT_EQ(outside[1], 1);
}

TEST(Navmesh, AssignRejectsOutOfRangeLinks) {
    NavGraph graph;
    std::vector<NavNode> nodes(2);
    nodes[0].links = {5};
    EXPECT_FALSE(graph.assign(nodes));
    EXPECT_TRUE(graph.empty());
}

TEST(Navmesh, BotsCanPathBetweenSpawnsOnShippedMaps) {
#ifdef OS_SOURCE_DIR
    for (const char* name : kShipped) {
        SCOPED_TRACE(name);
        const CompiledMap compiled = load_shipped(name);
        NavGraph graph;
        ASSERT_TRUE(graph.assign(compiled.baked.navmesh));
        ASSERT_FALSE(compiled.map.terrorist_spawns.empty());
        ASSERT_FALSE(compiled.map.counter_terrorist_spawns.empty());
        const int from = graph.nearest(compiled.map.terrorist_spawns.front().position);
        const int to = graph.nearest(compiled.map.counter_terrorist_spawns.front().position);
        ASSERT_GE(from, 0);
        ASSERT_GE(to, 0);
        const std::vector<int> path = graph.find_path(from, to);
        ASSERT_FALSE(path.empty());
        EXPECT_EQ(path.front(), from);
        EXPECT_EQ(path.back(), to);
    }
#endif
}
