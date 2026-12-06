#include "game/client/impacts.h"

#include <gtest/gtest.h>

#include <cmath>

namespace {

using namespace ose;
using namespace ose::client;

TEST(Impacts, TraceFindsNearestWallAndItsNormal) {
    CollisionWorld world;
    world.set_ground_height(-1000.0f);
    world.add_box({{100.0f, -50.0f, 0.0f}, {120.0f, 50.0f, 100.0f}});
    world.add_box({{200.0f, -50.0f, 0.0f}, {220.0f, 50.0f, 100.0f}});
    const SurfaceHit hit = trace_surface(world, {0.0f, 0.0f, 50.0f}, {1.0f, 0.0f, 0.0f}, 1000.0f);
    ASSERT_TRUE(hit.hit);
    EXPECT_NEAR(hit.distance, 100.0f, 1.0e-3f);
    EXPECT_NEAR(hit.normal.x, -1.0f, 1.0e-4f);
    EXPECT_NEAR(hit.position.x, 100.0f, 1.0e-3f);
}

TEST(Impacts, TraceHitsSlopeSurfaceNotItsBoundingBox) {
    // A ramp rising 64 u over 128 u along +X: a shot straight down lands on the sloped top,
    // below the box top, with a tilted normal (the old box-only impact code missed this).
    CollisionWorld world;
    world.set_ground_height(-1000.0f);
    world.add_slope({{0.0f, -64.0f, 0.0f}, {128.0f, 64.0f, 0.0f}}, 64.0f);
    const SurfaceHit hit =
        trace_surface(world, {64.0f, 0.0f, 200.0f}, {0.0f, 0.0f, -1.0f}, 1000.0f);
    ASSERT_TRUE(hit.hit);
    EXPECT_NEAR(hit.position.z, 32.0f, 0.5f);
    EXPECT_LT(hit.normal.z, 0.99f);
    EXPECT_LT(hit.normal.x, -0.1f);
}

TEST(Impacts, TraceHitsGroundAndMissesInTheOpen) {
    CollisionWorld world;
    world.set_ground_height(0.0f);
    const SurfaceHit down = trace_surface(world, {0.0f, 0.0f, 64.0f}, {0.0f, 0.6f, -0.8f}, 1000.0f);
    ASSERT_TRUE(down.hit);
    EXPECT_NEAR(down.position.z, 0.0f, 1.0e-3f);
    const SurfaceHit up = trace_surface(world, {0.0f, 0.0f, 64.0f}, {0.0f, 0.0f, 1.0f}, 1000.0f);
    EXPECT_FALSE(up.hit);
}

TEST(Impacts, DecalRingKeepsNewestAndMergesSameSpot) {
    DecalBuffer decals;
    decals.set_capacity(3);
    SurfaceHit hit;
    hit.hit = true;
    hit.normal = {-1.0f, 0.0f, 0.0f};
    for (int i = 0; i < 5; ++i) {
        hit.position = {100.0f, static_cast<float>(i) * 10.0f, 50.0f};
        decals.add(hit, 1.5f, static_cast<double>(i));
    }
    ASSERT_EQ(decals.decals().size(), 3u);
    double oldest = 1.0e9;
    for (const BulletDecal& d : decals.decals()) {
        oldest = std::min(oldest, d.time);
    }
    EXPECT_DOUBLE_EQ(oldest, 2.0); // shots 0 and 1 were replaced

    hit.position = {100.0f, 40.1f, 50.0f}; // same spot as shot 4: replaces, does not stack
    decals.add(hit, 1.5f, 9.0);
    EXPECT_EQ(decals.decals().size(), 3u);

    decals.set_capacity(0); // r_decals 0 turns them off
    decals.add(hit, 1.5f, 10.0);
    EXPECT_TRUE(decals.decals().empty());
}

TEST(Impacts, BiggerGunsLeaveBiggerHoles) {
    EXPECT_LT(decal_radius_for_damage(30), decal_radius_for_damage(115));
    EXPECT_GE(decal_radius_for_damage(0), 1.0f);
    EXPECT_LE(decal_radius_for_damage(1000), 3.2f);
}

} // namespace
