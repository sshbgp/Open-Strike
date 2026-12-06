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

TEST(Viewmodel, SourceFovIsHorizontalOnA4By3Screen) {
    // fov 90 -> 73.74 vertical, 106.26 horizontal at 16:9 (CS:GO/CS2 community measurements).
    const float vertical = source_vertical_fov(90.0f);
    EXPECT_NEAR(vertical, 73.74f, 0.01f);
    const float horizontal_16x9 =
        2.0f * std::atan(std::tan(vertical * kPi / 360.0f) * 16.0f / 9.0f) * 180.0f / kPi;
    EXPECT_NEAR(horizontal_16x9, 106.26f, 0.01f);
}

TEST(Viewmodel, PointUsesRendererTransformOrder) {
    RenderViewmodel vm;
    vm.position = {1.0f, 2.0f, 3.0f};
    EXPECT_NEAR(viewmodel_point(vm, {0.0f, 0.0f, -10.0f}).z, -7.0f, 1.0e-4f);
    vm.mirrored = true;
    EXPECT_NEAR(viewmodel_point(vm, {4.0f, 0.0f, 0.0f}).x, -3.0f, 1.0e-4f);
    vm = {};
    vm.rotation_degrees = {0.0f, 0.0f, 90.0f}; // about Z: +x turns to +y
    const Vec3 turned = viewmodel_point(vm, {1.0f, 0.0f, 0.0f});
    EXPECT_NEAR(turned.y, 1.0f, 1.0e-4f);
    vm.rotation_degrees = {90.0f, 0.0f, 0.0f}; // about X: +y turns to +z
    EXPECT_NEAR(viewmodel_point(vm, {0.0f, 1.0f, 0.0f}).z, 1.0f, 1.0e-4f);
}

TEST(Viewmodel, MuzzleIsTheFrontOfTheBarrel) {
    const Vec3 muzzle = viewmodel_muzzle(
        {{0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, -20.0f}, {-1.0f, 1.0f, -20.0f}, {0.0f, -3.0f, -5.0f}});
    EXPECT_NEAR(muzzle.x, 0.0f, 1.0e-4f);
    EXPECT_NEAR(muzzle.y, 1.0f, 1.0e-4f);
    EXPECT_NEAR(muzzle.z, -20.0f, 1.0e-4f);
}

TEST(Viewmodel, SkinPointBlendsPaletteLikeTheShader) {
    std::array<std::array<float, 16>, 2> palette{};
    for (auto& m : palette) {
        m = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    }
    palette[1][12] = 10.0f; // joint 1 moves +10 x
    RenderSkinnedVertex v;
    v.position = {1.0f, 2.0f, 3.0f};
    v.joints = {0u, 1u, 0u, 0u};
    v.weights = {0.5f, 0.5f, 0.0f, 0.0f};
    const Vec3 p = skin_point(v, palette);
    EXPECT_NEAR(p.x, 6.0f, 1.0e-5f);
    EXPECT_NEAR(p.z, 3.0f, 1.0e-5f);
}

TEST(Viewmodel, WorldPointLandsOnTheSamePixel) {
    const float vm = source_vertical_fov(60.0f);
    const float world = source_vertical_fov(90.0f);
    const Vec3 eye{5.0f, -4.0f, -20.0f};
    float scale = 0.0f;
    const Vec3 w = viewmodel_to_world_eye(eye, vm, world, &scale);
    const float t_vm = std::tan(vm * kPi / 360.0f);
    const float t_w = std::tan(world * kPi / 360.0f);
    EXPECT_NEAR(eye.x / (-eye.z * t_vm), w.x / (-w.z * t_w), 1.0e-5f);
    EXPECT_NEAR(eye.y / (-eye.z * t_vm), w.y / (-w.z * t_w), 1.0e-5f);
    EXPECT_GT(scale, 1.0f); // the world lens is wider, so the flash grows to match
}

} // namespace
