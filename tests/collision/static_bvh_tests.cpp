#include "engine/collision/collision.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

namespace {

using ose::Aabb;
using ose::AabbBvh;
using ose::CollisionWorld;
using ose::Plane;
using ose::StaticBvhs;
using ose::Vec3;

// Deterministic, so a failure reproduces exactly.
class Lcg {
  public:
    float next(float lo, float hi) {
        state_ = state_ * 1664525u + 1013904223u;
        const float unit = static_cast<float>(state_ >> 8) / static_cast<float>(1u << 24);
        return lo + (hi - lo) * unit;
    }

  private:
    std::uint32_t state_ = 12345u;
};

Aabb random_box(Lcg& rng) {
    const float x = rng.next(-400.0f, 400.0f);
    const float y = rng.next(-400.0f, 400.0f);
    const float z = rng.next(-16.0f, 200.0f);
    return {{x, y, z},
            {x + rng.next(8.0f, 160.0f), y + rng.next(8.0f, 160.0f), z + rng.next(8.0f, 96.0f)}};
}

// Fills a world with boxes, slopes and convex prisms, in the same order every time.
void fill(CollisionWorld& world, std::size_t boxes, std::size_t slopes, std::size_t convex,
          std::uint32_t seed) {
    Lcg rng;
    for (std::uint32_t i = 0; i < seed; ++i) {
        (void)rng.next(0.0f, 1.0f);
    }
    for (std::size_t i = 0; i < boxes; ++i) {
        world.add_box(random_box(rng));
    }
    for (std::size_t i = 0; i < slopes; ++i) {
        world.add_slope(random_box(rng), rng.next(4.0f, 64.0f));
    }
    for (std::size_t i = 0; i < convex; ++i) {
        const Aabb box = random_box(rng);
        const std::vector<Plane> planes{
            {{1.0f, 0.0f, 0.0f}, box.max.x}, {{-1.0f, 0.0f, 0.0f}, -box.min.x},
            {{0.0f, 1.0f, 0.0f}, box.max.y}, {{0.0f, -1.0f, 0.0f}, -box.min.y},
            {{0.0f, 0.0f, 1.0f}, box.max.z}, {{0.0f, 0.0f, -1.0f}, -box.min.z},
        };
        world.add_convex(box, planes);
    }
}

// Compares every query path the simulation uses; fails the test on any disagreement.
void expect_same_answers(const CollisionWorld& fast, const CollisionWorld& brute,
                         std::uint32_t seed) {
    Lcg rng;
    for (std::uint32_t i = 0; i < seed; ++i) {
        (void)rng.next(0.0f, 1.0f);
    }
    for (int probe = 0; probe < 400; ++probe) {
        const float x = rng.next(-450.0f, 450.0f);
        const float y = rng.next(-450.0f, 450.0f);
        const float z = rng.next(-20.0f, 260.0f);
        EXPECT_FLOAT_EQ(fast.floor_height(x, y, z), brute.floor_height(x, y, z)) << probe;
        const Vec3 feet{x, y, z};
        const Vec3 half{16.0f, 16.0f, 36.0f};
        EXPECT_EQ(fast.hull_overlaps_solid(feet, half), brute.hull_overlaps_solid(feet, half))
            << probe;

        Vec3 fast_pos = feet;
        Vec3 brute_pos = feet;
        Vec3 fast_vel{rng.next(-900.0f, 900.0f), rng.next(-900.0f, 900.0f),
                      rng.next(-300.0f, 0.0f)};
        Vec3 brute_vel = fast_vel;
        const auto fast_move = fast.move_hull(fast_pos, fast_vel, half, 1.0f / 128.0f);
        const auto brute_move = brute.move_hull(brute_pos, brute_vel, half, 1.0f / 128.0f);
        EXPECT_NEAR(fast_pos.x, brute_pos.x, 1e-3f) << probe;
        EXPECT_NEAR(fast_pos.y, brute_pos.y, 1e-3f) << probe;
        EXPECT_NEAR(fast_pos.z, brute_pos.z, 1e-3f) << probe;
        EXPECT_EQ(fast_move.hit_x, brute_move.hit_x) << probe;
        EXPECT_EQ(fast_move.hit_y, brute_move.hit_y) << probe;
        EXPECT_EQ(fast_move.hit_z, brute_move.hit_z) << probe;
        EXPECT_EQ(fast_move.grounded, brute_move.grounded) << probe;
    }
}

} // namespace

TEST(StaticBvh, AssignAcceptsAWellFormedTreeAndRejectsBadOnes) {
    CollisionWorld world;
    fill(world, 40, 0, 0, 1);
    const StaticBvhs built = world.build_static_bvhs();
    ASSERT_GT(built.boxes.nodes().size(), 0u);

    std::vector<AabbBvh::Node> nodes(built.boxes.nodes().begin(), built.boxes.nodes().end());
    std::vector<std::uint32_t> indices(built.boxes.indices().begin(), built.boxes.indices().end());
    AabbBvh copy;
    EXPECT_TRUE(copy.assign(nodes, indices));

    auto bad_index = indices;
    bad_index[0] = static_cast<std::uint32_t>(indices.size()); // primitive out of range
    EXPECT_FALSE(AabbBvh{}.assign(nodes, bad_index));

    auto bad_child = nodes;
    for (auto& node : bad_child) {
        if (node.count == 0) {
            node.right_or_first = 0; // child link pointing backwards: would loop
            break;
        }
    }
    EXPECT_FALSE(AabbBvh{}.assign(bad_child, indices));

    auto bad_span = nodes;
    for (auto& node : bad_span) {
        if (node.count > 0) {
            node.count = static_cast<std::uint32_t>(indices.size()) + 1; // leaf runs off the end
            break;
        }
    }
    EXPECT_FALSE(AabbBvh{}.assign(bad_span, indices));

    EXPECT_FALSE(AabbBvh{}.assign({}, indices)); // nodes missing for a non-empty tree
}

// A chain of internal nodes: internal i has the next internal node on its left and its own leaf on
// its right, so the depth grows with the chain length. Leaves are stored after the chain.
std::pair<std::vector<AabbBvh::Node>, std::vector<std::uint32_t>> chain_tree(std::uint32_t depth) {
    const std::uint32_t leaves = depth + 1;
    std::vector<AabbBvh::Node> nodes(depth + leaves);
    std::vector<std::uint32_t> indices(leaves);
    for (std::uint32_t i = 0; i < leaves; ++i) {
        nodes[depth + i].count = 1;
        nodes[depth + i].right_or_first = i;
        indices[i] = i;
    }
    for (std::uint32_t i = 0; i < depth; ++i) {
        nodes[i].count = 0;
        nodes[i].right_or_first = depth + i + 1;
    }
    return {nodes, indices};
}

TEST(StaticBvh, AssignRejectsTreesDeeperThanTheQueryStack) {
    const auto [deep_nodes, deep_indices] = chain_tree(80);
    EXPECT_FALSE(AabbBvh{}.assign(deep_nodes, deep_indices));

    const auto [shallow_nodes, shallow_indices] = chain_tree(20);
    EXPECT_TRUE(AabbBvh{}.assign(shallow_nodes, shallow_indices));
}

void expect_adopted_matches_brute(std::size_t boxes, std::size_t slopes, std::size_t convex) {
    SCOPED_TRACE(testing::Message()
                 << boxes << " boxes, " << slopes << " slopes, " << convex << " convex");
    CollisionWorld source;
    fill(source, boxes, slopes, convex, 7);
    CollisionWorld fast;
    fill(fast, boxes, slopes, convex, 7);
    ASSERT_TRUE(fast.adopt_static_bvhs(source.build_static_bvhs()));

    CollisionWorld brute;
    brute.set_bvh_enabled(false);
    fill(brute, boxes, slopes, convex, 7);
    expect_same_answers(fast, brute, 3);
}

TEST(StaticBvh, AdoptedTreeAnswersLikeBruteForceAcrossSizes) {
    // 0, 1, below and above the BVH threshold, and a large mixed world.
    for (const std::size_t count : {std::size_t{0}, std::size_t{1}, std::size_t{15},
                                    std::size_t{16}, std::size_t{17}, std::size_t{200}}) {
        expect_adopted_matches_brute(count, count / 4, count / 8);
    }
}

TEST(StaticBvh, AdoptedBoxesOnlyMatchBruteForce) {
    expect_adopted_matches_brute(200, 0, 0);
}

TEST(StaticBvh, AdoptedSlopesOnlyMatchBruteForce) {
    expect_adopted_matches_brute(0, 50, 0);
}

TEST(StaticBvh, AdoptedConvexOnlyMatchBruteForce) {
    expect_adopted_matches_brute(0, 0, 25);
}

TEST(StaticBvh, AdoptRejectsTreesBuiltOverDifferentLists) {
    CollisionWorld source;
    fill(source, 20, 0, 0, 2);
    StaticBvhs bvhs = source.build_static_bvhs();

    CollisionWorld target;
    fill(target, 19, 0, 0, 2); // one box short
    EXPECT_FALSE(target.adopt_static_bvhs(std::move(bvhs)));
}

TEST(StaticBvh, DisabledWorldRefusesToAdoptAndStaysBruteForce) {
    CollisionWorld world;
    world.set_bvh_enabled(false);
    fill(world, 40, 0, 0, 4);
    EXPECT_FALSE(world.bvh_enabled());
    CollisionWorld source;
    fill(source, 40, 0, 0, 4);
    EXPECT_FALSE(world.adopt_static_bvhs(source.build_static_bvhs()));
    EXPECT_TRUE(world.build_static_bvhs().boxes.primitive_count() == 40);
}

TEST(StaticBvh, QueryReportsEveryOverlappingBox) {
    Lcg rng;
    std::vector<Aabb> boxes;
    for (int i = 0; i < 200; ++i) {
        boxes.push_back(random_box(rng));
    }
    AabbBvh tree;
    tree.build(boxes.size(), [&](uint32_t i) { return ose::box_bvh_bounds(boxes[i]); });

    for (int probe = 0; probe < 500; ++probe) {
        const float x = rng.next(-450.0f, 450.0f);
        const float y = rng.next(-450.0f, 450.0f);
        const float z = rng.next(-20.0f, 260.0f);
        const Vec3 qmin{x - 20.0f, y - 20.0f, z - 40.0f};
        const Vec3 qmax{x + 60.0f, y + 20.0f, z + 40.0f};
        std::vector<uint32_t> hits;
        tree.query_aabb(qmin, qmax, [&](uint32_t idx) {
            hits.push_back(idx);
            return true;
        });
        std::sort(hits.begin(), hits.end());
        for (uint32_t i = 0; i < boxes.size(); ++i) {
            const Aabb& b = boxes[i];
            const bool overlaps = b.min.x <= qmax.x && b.max.x >= qmin.x && b.min.y <= qmax.y &&
                                  b.max.y >= qmin.y && b.min.z <= qmax.z && b.max.z >= qmin.z;
            if (overlaps) {
                EXPECT_TRUE(std::binary_search(hits.begin(), hits.end(), i))
                    << "probe " << probe << " missed box " << i;
            }
        }
    }
}

TEST(StaticBvh, SegmentBlockedSeesBoxesConvexBrushesAndSlopes) {
    CollisionWorld empty;
    EXPECT_FALSE(empty.segment_blocked({0.0f, 0.0f, 0.0f}, {100.0f, 0.0f, 0.0f}));

    CollisionWorld world;
    world.add_box({{0.0f, 0.0f, 0.0f}, {10.0f, 10.0f, 10.0f}});
    EXPECT_TRUE(world.segment_blocked({-5.0f, 5.0f, 5.0f}, {15.0f, 5.0f, 5.0f}));
    EXPECT_FALSE(world.segment_blocked({-5.0f, 5.0f, 20.0f}, {15.0f, 5.0f, 20.0f}));
    EXPECT_FALSE(world.segment_blocked({-5.0f, 5.0f, 5.0f}, {-1.0f, 5.0f, 5.0f}));

    CollisionWorld convex;
    convex.add_convex({{100.0f, 0.0f, 0.0f}, {110.0f, 10.0f, 10.0f}},
                      {{{1.0f, 0.0f, 0.0f}, 110.0f},
                       {{-1.0f, 0.0f, 0.0f}, -100.0f},
                       {{0.0f, 1.0f, 0.0f}, 10.0f},
                       {{0.0f, -1.0f, 0.0f}, 0.0f},
                       {{0.0f, 0.0f, 1.0f}, 10.0f},
                       {{0.0f, 0.0f, -1.0f}, 0.0f}});
    EXPECT_TRUE(convex.segment_blocked({95.0f, 5.0f, 5.0f}, {115.0f, 5.0f, 5.0f}));
    EXPECT_FALSE(convex.segment_blocked({95.0f, 5.0f, 15.0f}, {115.0f, 5.0f, 15.0f}));

    // Ramp: surface rises from z = 10 at x = 200 to z = 20 at x = 300.
    CollisionWorld ramp;
    ramp.add_slope({{200.0f, 0.0f, 0.0f}, {300.0f, 10.0f, 10.0f}}, 10.0f);
    EXPECT_TRUE(ramp.segment_blocked({250.0f, 5.0f, 5.0f}, {250.0f, 5.0f, 40.0f}));
    EXPECT_FALSE(ramp.segment_blocked({250.0f, 5.0f, 40.0f}, {250.0f, 5.0f, 30.0f}));
}
