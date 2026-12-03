#include "engine/weapons/combat.h"

#include <gtest/gtest.h>

#include <cmath>

namespace {

using namespace ose;

[[nodiscard]] CombatTarget make_target() {
    CombatTarget target;
    target.id = 7;
    target.health = 1000.0f;
    target.armor = 0.0f;
    target.alive = true;

    target.hitboxes.boxes[hit_group_index(HitGroup::head)] =
        Aabb{{100.0f, -8.0f, 56.0f}, {116.0f, 8.0f, 72.0f}};
    target.hitboxes.boxes[hit_group_index(HitGroup::chest)] =
        Aabb{{100.0f, -10.0f, 36.0f}, {116.0f, 10.0f, 56.0f}};
    target.hitboxes.boxes[hit_group_index(HitGroup::stomach)] =
        Aabb{{100.0f, -10.0f, 16.0f}, {116.0f, 10.0f, 36.0f}};
    target.hitboxes.boxes[hit_group_index(HitGroup::legs)] =
        Aabb{{100.0f, -10.0f, 0.0f}, {116.0f, 10.0f, 16.0f}};
    return target;
}

[[nodiscard]] WeaponDef damage_weapon() {
    WeaponDef def;
    def.damage = 100;
    def.range = 8192.0f;
    def.armor_penetration = 0.7f;
    def.penetration_power = 1.0f;
    return def;
}

[[nodiscard]] ShotEvent shot_at(float z) {
    ShotEvent shot;
    shot.origin = {0.0f, 0.0f, z};
    shot.direction = {1.0f, 0.0f, 0.0f};
    return shot;
}

} // namespace

TEST(Raycast, HitsAabbAndReportsEntryExit) {
    const Aabb box{{10.0f, -1.0f, -1.0f}, {20.0f, 1.0f, 1.0f}};
    const RayHit hit = ray_vs_aabb({0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, 100.0f, box);
    ASSERT_TRUE(hit.hit);
    EXPECT_NEAR(hit.t_enter, 10.0f, 1.0e-4f);
    EXPECT_NEAR(hit.t_exit, 20.0f, 1.0e-4f);
}

TEST(Raycast, MissesWhenOutsideSlab) {
    const Aabb box{{10.0f, -1.0f, -1.0f}, {20.0f, 1.0f, 1.0f}};
    const RayHit hit = ray_vs_aabb({0.0f, 5.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, 100.0f, box);
    EXPECT_FALSE(hit.hit);
}

TEST(Combat, HeadChestAndLegMultipliers) {
    const WeaponDef def = damage_weapon();

    {
        CombatWorld world;
        world.targets.push_back(make_target());
        const ResolvedShot result = resolve_shot(shot_at(64.0f), def, world);
        ASSERT_TRUE(result.hit_target);
        EXPECT_EQ(result.target_id, 7);
        EXPECT_EQ(result.group, HitGroup::head);
        EXPECT_NEAR(result.damage, 400.0f, 1.0e-3f);
    }
    {
        CombatWorld world;
        world.targets.push_back(make_target());
        const ResolvedShot result = resolve_shot(shot_at(46.0f), def, world);
        ASSERT_TRUE(result.hit_target);
        EXPECT_EQ(result.group, HitGroup::chest);
        EXPECT_NEAR(result.damage, 100.0f, 1.0e-3f);
    }
    {
        CombatWorld world;
        world.targets.push_back(make_target());
        const ResolvedShot result = resolve_shot(shot_at(8.0f), def, world);
        ASSERT_TRUE(result.hit_target);
        EXPECT_EQ(result.group, HitGroup::legs);
        EXPECT_NEAR(result.damage, 75.0f, 1.0e-3f);
    }
}

TEST(Combat, MissWhenNoTargetInLine) {
    CombatWorld world;
    world.targets.push_back(make_target());
    ShotEvent shot = shot_at(46.0f);
    shot.direction = {0.0f, 1.0f, 0.0f};

    const ResolvedShot result = resolve_shot(shot, damage_weapon(), world);
    EXPECT_FALSE(result.hit_target);
}

TEST(Combat, ArmorReducesBodyDamage) {
    CombatWorld world;
    CombatTarget target = make_target();
    target.armor = 100.0f;
    world.targets.push_back(target);

    const ResolvedShot result = resolve_shot(shot_at(46.0f), damage_weapon(), world);
    ASSERT_TRUE(result.hit_target);
    EXPECT_NEAR(result.damage, 85.0f, 1.0e-3f);
    EXPECT_NEAR(result.armor_damage, 7.5f, 1.0e-3f);
    EXPECT_NEAR(world.targets.front().armor, 92.5f, 1.0e-3f);
}

TEST(Combat, LegsIgnoreArmor) {
    CombatWorld world;
    CombatTarget target = make_target();
    target.armor = 100.0f;
    world.targets.push_back(target);

    const ResolvedShot result = resolve_shot(shot_at(8.0f), damage_weapon(), world);
    ASSERT_TRUE(result.hit_target);
    EXPECT_NEAR(result.damage, 75.0f, 1.0e-3f);
    EXPECT_NEAR(result.armor_damage, 0.0f, 1.0e-3f);
    EXPECT_NEAR(world.targets.front().armor, 100.0f, 1.0e-3f);
}

TEST(Combat, KilledFlagAndHealthFloor) {
    CombatWorld world;
    CombatTarget target = make_target();
    target.health = 50.0f;
    world.targets.push_back(target);

    const ResolvedShot result = resolve_shot(shot_at(46.0f), damage_weapon(), world);
    ASSERT_TRUE(result.hit_target);
    EXPECT_TRUE(result.killed);
    EXPECT_FLOAT_EQ(world.targets.front().health, 0.0f);
    EXPECT_FALSE(world.targets.front().alive);
}

TEST(Combat, BulletPenetratesThinWallWithDamageLoss) {
    CombatWorld world;
    world.walls.push_back(
        StaticMaterialBox{Aabb{{50.0f, -20.0f, 0.0f}, {54.0f, 20.0f, 100.0f}}, 1.0f});
    world.targets.push_back(make_target());

    const ResolvedShot result = resolve_shot(shot_at(46.0f), damage_weapon(), world);
    ASSERT_TRUE(result.hit_target);
    EXPECT_EQ(result.walls_penetrated, 1);
    EXPECT_GT(result.damage, 0.0f);
    EXPECT_LT(result.damage, 100.0f);
    EXPECT_NEAR(result.damage, 93.75f, 1.0e-3f);
}

TEST(Combat, StrongWallStopsBullet) {
    CombatWorld world;
    world.walls.push_back(
        StaticMaterialBox{Aabb{{50.0f, -20.0f, 0.0f}, {54.0f, 20.0f, 100.0f}}, 1.0f});
    world.targets.push_back(make_target());

    WeaponDef def = damage_weapon();
    def.penetration_power = 0.05f; // capacity 3.2 < thickness 4

    const ResolvedShot result = resolve_shot(shot_at(46.0f), def, world);
    EXPECT_FALSE(result.hit_target);
}

TEST(Combat, ZeroPenetrationStopsAtWall) {
    CombatWorld world;
    world.walls.push_back(
        StaticMaterialBox{Aabb{{50.0f, -20.0f, 0.0f}, {54.0f, 20.0f, 100.0f}}, 1.0f});
    world.targets.push_back(make_target());

    WeaponDef def = damage_weapon();
    def.penetration_power = 0.0f;

    const ResolvedShot result = resolve_shot(shot_at(46.0f), def, world);
    EXPECT_FALSE(result.hit_target);
}

TEST(Combat, PlayerHitboxesScaleWithCrouch) {
    const HitboxSet standing = make_player_hitboxes({0.0f, 0.0f, 0.0f}, 0.0f);
    const Aabb& head = standing.boxes[hit_group_index(HitGroup::head)];
    const Aabb& legs = standing.boxes[hit_group_index(HitGroup::legs)];
    EXPECT_NEAR(head.max.z, 72.0f, 1.0e-4f);
    EXPECT_NEAR(head.min.z, 56.0f, 1.0e-4f);
    EXPECT_NEAR(legs.min.z, 0.0f, 1.0e-4f);
    EXPECT_GT(legs.max.z, 0.0f);

    const HitboxSet crouched = make_player_hitboxes({0.0f, 0.0f, 0.0f}, 1.0f);
    const Aabb& crouched_head = crouched.boxes[hit_group_index(HitGroup::head)];
    EXPECT_NEAR(crouched_head.max.z, 54.0f, 1.0e-4f);
    EXPECT_LT(crouched_head.max.z, head.max.z);
}
