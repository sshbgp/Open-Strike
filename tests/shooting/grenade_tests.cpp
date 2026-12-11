#include "engine/weapons/grenade.h"

#include <gtest/gtest.h>

#include "engine/collision/collision.h"

#include <vector>

namespace ose {
namespace {

CollisionWorld make_world(bool wall) {
    CollisionWorld world;
    world.set_ground_height(0.0f);
    if (wall) {
        world.add_box({{200.0f, -500.0f, 0.0f}, {232.0f, 500.0f, 300.0f}});
    }
    return world;
}

TEST(Grenade, BouncesOnTheFloorAndComesToRest) {
    Grenade g = throw_grenade(GrenadeType::smoke, {0, 0, 64}, {1, 0, 0}, {}, 0.5f);
    const CollisionWorld world = make_world(false);
    int bounces = 0;
    for (int i = 0; i < 128 * 6 && !g.detonated; ++i) {
        step_grenade(g, 1.0f / 128.0f, world);
        bounces += g.bounces;
        EXPECT_GE(g.position.z, -0.01f) << "fell through the floor at step " << i;
    }
    EXPECT_GT(bounces, 0);
    EXPECT_TRUE(g.resting);
    EXPECT_TRUE(g.detonated); // smoke pops once it settles
    EXPECT_GT(g.position.x, 100.0f);
}

TEST(Grenade, HeAndFlashUseTheFuse) {
    const CollisionWorld world = make_world(false);
    Grenade g = throw_grenade(GrenadeType::he, {0, 0, 64}, {1, 0, 0}, {});
    float detonated_at = -1.0f;
    for (int i = 0; i < 128 * 3; ++i) {
        if (step_grenade(g, 1.0f / 128.0f, world)) {
            detonated_at = g.age;
            break;
        }
    }
    EXPECT_NEAR(detonated_at, kGrenadeFuse, 0.01f);
}

TEST(Grenade, BouncesOffWalls) {
    const CollisionWorld world = make_world(true);
    Grenade g = throw_grenade(GrenadeType::he, {0, 0, 64}, {1, 0, 0}, {});
    for (int i = 0; i < 128; ++i) {
        step_grenade(g, 1.0f / 128.0f, world);
    }
    EXPECT_LT(g.position.x, 200.0f);
    EXPECT_LT(g.velocity.x, 0.0f + 1e-3f);
}

TEST(Grenade, FireDamageFallsOffAndStopsAtTheEdge) {
    EXPECT_FLOAT_EQ(fire_damage_per_second(0.0f), kFireDamagePerSecond);
    EXPECT_NEAR(fire_damage_per_second(kFireRadius * 0.5f), kFireDamagePerSecond * 0.5f, 0.01f);
    EXPECT_EQ(fire_damage_per_second(kFireRadius), 0.0f);
}

TEST(Grenade, MolotovPopsOnLandingAndDecoyUsesTheFuse) {
    const CollisionWorld world = make_world(false);
    Grenade fire = throw_grenade(GrenadeType::molotov, {0, 0, 64}, {0.05f, 0, -1}, {});
    float fire_age = -1.0f;
    for (int i = 0; i < 128 * 3 && fire_age < 0.0f; ++i) {
        if (step_grenade(fire, 1.0f / 128.0f, world)) {
            fire_age = fire.age;
        }
    }
    EXPECT_TRUE(fire.resting);
    EXPECT_GT(fire_age, 0.05f);
    EXPECT_LT(fire_age, kGrenadeFuse);

    Grenade decoy = throw_grenade(GrenadeType::decoy, {0, 0, 64}, {1, 0, 0}, {});
    float decoy_age = -1.0f;
    for (int i = 0; i < 128 * 3; ++i) {
        if (step_grenade(decoy, 1.0f / 128.0f, world)) {
            decoy_age = decoy.age;
            break;
        }
    }
    EXPECT_NEAR(decoy_age, kGrenadeFuse, 0.01f);
}

TEST(Grenade, HeDamageFallsOff) {
    EXPECT_FLOAT_EQ(he_damage(0.0f), kHeMaxDamage);
    EXPECT_GT(he_damage(100.0f), he_damage(200.0f));
    EXPECT_EQ(he_damage(kHeRadius + 1.0f), 0.0f);
}

TEST(Grenade, FlashDependsOnFacingAndWalls) {
    const Vec3 eye{0, 0, 64};
    const Vec3 flash{300, 0, 64};
    const float facing = flash_strength(eye, {1, 0, 0}, flash, true);
    const float away = flash_strength(eye, {-1, 0, 0}, flash, true);
    EXPECT_GT(facing, 0.8f);
    EXPECT_LT(away, 0.3f);
    EXPECT_EQ(flash_strength(eye, {1, 0, 0}, flash, false), 0.0f);
}

} // namespace
} // namespace ose
