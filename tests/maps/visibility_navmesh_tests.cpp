#include "game/maps/gltf_loader.h"
#include "engine/movement/movement.h"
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
constexpr const char* kShipped[] = {"default", "de_small", "masilia", "aim_trainer", "render_bench"};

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

#ifdef OS_SOURCE_DIR
TEST(Navmesh, MasiliaBothTeamsCanReachBothSites) {
    const auto compiled = load_shipped("masilia");
    const auto& map = compiled.map;
    NavGraph graph;
    ASSERT_TRUE(graph.assign(compiled.baked.navmesh));
    ASSERT_EQ(map.bombsites.size(), 2u);
    const auto inside = [](Vec3 p, const Aabb& b) {
        return p.x >= b.min.x && p.x <= b.max.x && p.y >= b.min.y && p.y <= b.max.y &&
               p.z >= b.min.z && p.z <= b.max.z;
    };
    const auto check_team = [&](const auto& spawns, const char* team) {
        ASSERT_EQ(spawns.size(), 5u);
        for (const auto& spawn : spawns) {
            bool can_buy = false;
            for (const auto& zone : map.buyzones) {
                can_buy |= zone.property == team && inside(spawn.position, zone.box);
            }
            EXPECT_TRUE(can_buy) << team;
            const int start = graph.nearest(spawn.position);
            ASSERT_GE(start, 0);
            for (const auto& site : map.bombsites) {
                bool reachable = false;
                for (int i = 0; i < static_cast<int>(graph.nodes().size()); ++i) {
                    if (inside(graph.nodes()[i].position, site.box) &&
                        !graph.find_path(start, i).empty()) {
                        reachable = true;
                        break;
                    }
                }
                EXPECT_TRUE(reachable) << team << " to " << site.property;
            }
        }
    };
    check_team(map.terrorist_spawns, "t");
    check_team(map.counter_terrorist_spawns, "ct");
}
#endif

#ifdef OS_SOURCE_DIR
TEST(Movement, MasiliaTunnelWalksBothWaysWithoutJumping) {
    auto compiled = load_shipped("masilia");
    CollisionWorld world;
    std::string error;
    ASSERT_TRUE(ose::maps::build_compiled_collision(compiled, world, error)) << error;
    ose::MovementRules rules;
    rules.fixed_dt = 1.0f / 128.0f;
    ose::Movement movement{rules};
    for (float direction : {-1.0f, 1.0f}) {
        ose::MovementState state;
        state.position = {-850.0f * direction, -270.0f, 144.0f};
        ose::MovementInput input;
        input.wish_dir = {direction, 0.0f, 0.0f};
        bool under_street = false;
        for (int tick = 0; tick < 128 * 15 && state.position.x * direction < 840; ++tick) {
            state = movement.step(state, input, world).state;
            under_street |= state.position.z < 34 && state.position.x > -50 && state.position.x < 50;
        }
        EXPECT_TRUE(under_street);
        EXPECT_GE(state.position.x * direction, 840);
        EXPECT_NEAR(state.position.z, 144, 1);
    }
}
#endif

#ifdef OS_SOURCE_DIR
TEST(Visibility, MasiliaSceneryHasSeparateBoundsAndPreservesTriangles) {
    const auto compiled = load_shipped("masilia");
    ASSERT_EQ(compiled.map.props.size(), 1u);
    const auto& prop = compiled.map.props.front();
    const auto path = std::string{OS_SOURCE_DIR} + "/" + prop.model;
    ose::maps::GeometryMesh combined;
    std::string error;
    ASSERT_TRUE(ose::maps::load_gltf_mesh(path, combined, error)) << error;
    ose::maps::RuntimeMap scenery;
    scenery.props.push_back(prop);
    scenery.props.back().model = path;
    const auto chunks = ose::maps::build_map_chunks(scenery);
    ASSERT_GT(chunks.size(), 20u);
    ASSERT_GE(compiled.chunks.size(), chunks.size());
    std::size_t count = 0;
    for (std::size_t i = 0; i < chunks.size(); ++i) {
        const auto& chunk = compiled.chunks[compiled.chunks.size() - chunks.size() + i];
        EXPECT_EQ(chunk.mesh.indices.size(), chunks[i].mesh.indices.size());
        EXPECT_LT(chunk.mesh.indices.size(), combined.indices.size() / 2);
        count += chunk.mesh.indices.size();
        for (const auto& v : chunk.mesh.vertices) {
            const auto& p = v.position;
            const auto& b = chunk.bounds;
            ASSERT_TRUE(p.x >= b.min.x && p.x <= b.max.x && p.y >= b.min.y &&
                        p.y <= b.max.y && p.z >= b.min.z && p.z <= b.max.z);
        }
    }
    EXPECT_EQ(count, combined.indices.size());
}
#endif
