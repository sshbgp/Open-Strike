#include "engine/weapons/combat.h"
#include "engine/weapons/weapon_catalog.h"
#include "game/maps/map_geometry.h"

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

TEST(Combat, HelmetIsRequiredForHeadArmor) {
    CombatWorld bare;
    CombatTarget no_helmet = make_target();
    no_helmet.armor = 100.0f;
    no_helmet.helmet = false;
    bare.targets.push_back(no_helmet);
    const ResolvedShot open = resolve_shot(shot_at(64.0f), damage_weapon(), bare);
    ASSERT_TRUE(open.hit_target);
    EXPECT_EQ(open.group, HitGroup::head);
    EXPECT_NEAR(open.damage, 400.0f, 1.0e-3f);
    EXPECT_NEAR(open.armor_damage, 0.0f, 1.0e-3f);
    EXPECT_NEAR(bare.targets.front().armor, 100.0f, 1.0e-3f);

    CombatWorld covered;
    CombatTarget with_helmet = make_target();
    with_helmet.armor = 100.0f;
    with_helmet.helmet = true;
    covered.targets.push_back(with_helmet);
    const ResolvedShot reduced = resolve_shot(shot_at(64.0f), damage_weapon(), covered);
    ASSERT_TRUE(reduced.hit_target);
    EXPECT_EQ(reduced.group, HitGroup::head);
    EXPECT_NEAR(reduced.damage, 340.0f, 1.0e-3f);
    EXPECT_NEAR(reduced.armor_damage, 30.0f, 1.0e-3f);
    EXPECT_NEAR(covered.targets.front().armor, 70.0f, 1.0e-3f);
    EXPECT_TRUE(covered.targets.front().helmet);

    CombatWorld broken;
    CombatTarget thin = make_target();
    thin.armor = 1.0f;
    thin.helmet = true;
    broken.targets.push_back(thin);
    (void)resolve_shot(shot_at(64.0f), damage_weapon(), broken);
    EXPECT_NEAR(broken.targets.front().armor, 0.0f, 1.0e-3f);
    EXPECT_FALSE(broken.targets.front().helmet);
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
        StaticMaterialBox{Aabb{{50.0f, -20.0f, 0.0f}, {54.0f, 20.0f, 100.0f}}, {}, 1.0f});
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
        StaticMaterialBox{Aabb{{50.0f, -20.0f, 0.0f}, {54.0f, 20.0f, 100.0f}}, {}, 1.0f});
    world.targets.push_back(make_target());

    WeaponDef def = damage_weapon();
    def.penetration_power = 0.05f; // capacity 3.2 < thickness 4

    const ResolvedShot result = resolve_shot(shot_at(46.0f), def, world);
    EXPECT_FALSE(result.hit_target);
}

TEST(Combat, ZeroPenetrationStopsAtWall) {
    CombatWorld world;
    world.walls.push_back(
        StaticMaterialBox{Aabb{{50.0f, -20.0f, 0.0f}, {54.0f, 20.0f, 100.0f}}, {}, 1.0f});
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

namespace {

// Pillar turned 45 degrees around (70, 0): |x - 70| + |y| <= 20. Its bounding box corners are
// empty.
[[nodiscard]] StaticMaterialBox diamond_pillar() {
    const float d = 70.0f / std::sqrt(2.0f);
    const float r = 20.0f / std::sqrt(2.0f);
    const float s = 1.0f / std::sqrt(2.0f);
    StaticMaterialBox wall;
    wall.box = Aabb{{50.0f, -20.0f, 0.0f}, {90.0f, 20.0f, 100.0f}};
    wall.planes = {{{s, s, 0.0f}, d + r},        {{s, -s, 0.0f}, d + r},
                   {{-s, s, 0.0f}, r - d},       {{-s, -s, 0.0f}, r - d},
                   {{0.0f, 0.0f, 1.0f}, 100.0f}, {{0.0f, 0.0f, -1.0f}, 0.0f}};
    return wall;
}

[[nodiscard]] WeaponDef no_penetration_weapon() {
    WeaponDef def = damage_weapon();
    def.penetration_power = 0.0f;
    return def;
}

} // namespace

TEST(ConvexBullets, EmptyBoundingBoxCornerDoesNotBlock) {
    CombatWorld world;
    world.walls.push_back(diamond_pillar());
    CombatTarget target = make_target();
    for (Aabb& box : target.hitboxes.boxes) { // move the target to (108, -2)
        box.min.y -= 2.0f;
        box.max.y -= 2.0f;
    }
    world.targets.push_back(target);

    ShotEvent shot; // along x + y = 106: crosses the box corner near (88, 18), misses the pillar
    shot.origin = {66.0f, 40.0f, 46.0f};
    shot.direction = normalized(Vec3{1.0f, -1.0f, 0.0f});
    ASSERT_TRUE(ray_vs_aabb(shot.origin, shot.direction, 100.0f, world.walls[0].box).hit);
    const ResolvedShot result = resolve_shot(shot, no_penetration_weapon(), world);
    EXPECT_TRUE(result.hit_target);
    EXPECT_EQ(result.walls_penetrated, 0);
}

TEST(ConvexBullets, AngledSolidStopsBulletAtItsFace) {
    const StaticMaterialBox wall = diamond_pillar();
    const RayHit hit =
        ray_vs_convex({0.0f, 0.0f, 46.0f}, {1.0f, 0.0f, 0.0f}, 200.0f, wall.box, wall.planes);
    ASSERT_TRUE(hit.hit);
    EXPECT_NEAR(hit.t_enter, 50.0f, 1.0e-3f);
    EXPECT_NEAR(hit.t_exit, 90.0f, 1.0e-3f);
    EXPECT_NEAR(
        ray_vs_convex({0.0f, 15.0f, 46.0f}, {1.0f, 0.0f, 0.0f}, 200.0f, wall.box, wall.planes)
            .t_enter,
        65.0f, 1.0e-3f); // face, not the box edge at x = 50

    CombatWorld world;
    world.walls.push_back(wall);
    world.targets.push_back(make_target());
    EXPECT_FALSE(resolve_shot(shot_at(46.0f), no_penetration_weapon(), world).hit_target);
}

TEST(ConvexBullets, RampFaceStopsBulletAboveItsBox) {
    maps::MapBrush ramp; // 10 units thick, its top rising 40 units along +X
    ramp.box = Aabb{{50.0f, -20.0f, 0.0f}, {90.0f, 20.0f, 10.0f}};
    ramp.slope_height = 40.0f;
    CombatWorld world;
    world.walls.push_back(maps::combat_wall(ramp));
    world.targets.push_back(make_target());

    // At z = 30 the bullet meets the ramp surface at x = 70, above the brush's own box.
    EXPECT_FALSE(resolve_shot(shot_at(30.0f), no_penetration_weapon(), world).hit_target);
    // Above the ramp's highest point it flies over.
    EXPECT_TRUE(resolve_shot(shot_at(60.0f), no_penetration_weapon(), world).hit_target);
}

TEST(ConvexBullets, BoxBrushStaysAxisAligned) {
    maps::MapBrush box;
    box.box = Aabb{{50.0f, -20.0f, 0.0f}, {54.0f, 20.0f, 100.0f}};
    const StaticMaterialBox wall = maps::combat_wall(box);
    EXPECT_TRUE(wall.planes.empty());
    CombatWorld world;
    world.walls.push_back(wall);
    world.targets.push_back(make_target());
    EXPECT_FALSE(resolve_shot(shot_at(46.0f), no_penetration_weapon(), world).hit_target);
}

TEST(WallBvh, SegmentBlockedAndShotResolutionMatchLinearScan) {
    std::vector<StaticMaterialBox> walls;
    for (int i = 0; i < 64; ++i) {
        const float x = 40.0f + static_cast<float>(i % 8) * 35.0f;
        const float y = -120.0f + static_cast<float>(i / 8) * 35.0f;
        StaticMaterialBox box{{{x, y, 0.0f}, {x + 12.0f, y + 18.0f, 96.0f}}, {}, 0.75f};
        if (i == 19) {
            // Include a convex brush inside the BVH too.
            StaticMaterialBox pillar = diamond_pillar();
            pillar.box.min.x += 200.0f;
            pillar.box.max.x += 200.0f;
            for (Plane& plane : pillar.planes) {
                plane.distance += plane.normal.x * 200.0f;
            }
            box = pillar;
        }
        walls.push_back(std::move(box));
    }

    WallBvh bvh;
    bvh.build(walls);
    EXPECT_EQ(bvh.size(), walls.size());

    // Compare segment_blocked across a grid of origins and destinations (axis-aligned & angled).
    for (int i = 0; i < 40; ++i) {
        const float y = -140.0f + static_cast<float>(i) * 7.5f;
        const Vec3 from{0.0f, y, 48.0f};
        const Vec3 to{360.0f, -y * 0.5f, 48.0f};
        EXPECT_EQ(segment_blocked(from, to, walls, bvh), segment_blocked(from, to, walls))
            << "mismatch on ray " << i;
        // Also test reversed ray and vertical ray.
        EXPECT_EQ(segment_blocked(to, from, walls, bvh), segment_blocked(to, from, walls))
            << "mismatch on reverse ray " << i;
        const Vec3 vert_from{80.0f + static_cast<float>(i) * 5.0f, y * 0.25f, 200.0f};
        const Vec3 vert_to{vert_from.x, vert_from.y, -10.0f};
        EXPECT_EQ(segment_blocked(vert_from, vert_to, walls, bvh),
                  segment_blocked(vert_from, vert_to, walls))
            << "mismatch on vertical ray " << i;
    }

    // Compare penetration shot resolution with and without WallBvh.
    WeaponDef rifle = damage_weapon();
    rifle.penetration_power = 2.0f;
    for (int i = 0; i < 16; ++i) {
        const float y = -90.0f + static_cast<float>(i) * 12.0f;
        ShotEvent shot;
        shot.origin = {0.0f, y, 48.0f};
        shot.direction = normalized(Vec3{1.0f, 0.12f, 0.0f});

        CombatTarget target = make_target();
        for (Aabb& hb : target.hitboxes.boxes) {
            hb.min.x += 250.0f;
            hb.max.x += 250.0f;
            hb.min.y += y + 25.0f;
            hb.max.y += y + 25.0f;
        }

        CombatWorld linear_world;
        linear_world.shared_walls = &walls;
        linear_world.targets.push_back(target);

        CombatWorld bvh_world;
        bvh_world.shared_walls = &walls;
        bvh_world.shared_wall_bvh = &bvh;
        bvh_world.targets.push_back(target);

        const ResolvedShot a = resolve_shot(shot, rifle, linear_world);
        const ResolvedShot b = resolve_shot(shot, rifle, bvh_world);
        EXPECT_EQ(a.hit_target, b.hit_target);
        EXPECT_EQ(a.walls_penetrated, b.walls_penetrated);
        EXPECT_NEAR(a.damage, b.damage, 1.0e-3f);
        EXPECT_NEAR(a.distance, b.distance, 1.0e-3f);
    }
}

TEST(Combat, FriendlyTargetsTakeReducedBulletDamage) {
    auto damage_to = [](float scale) {
        CombatWorld world;
        CombatTarget target;
        target.id = 7;
        target.damage_taken_scale = scale;
        target.hitboxes = make_player_hitboxes({100.0f, 0.0f, 0.0f});
        world.targets.push_back(target);
        WeaponDef weapon = make_default_rifle();
        ShotEvent shot;
        shot.origin = {0.0f, 0.0f, 40.0f};
        shot.direction = {1.0f, 0.0f, 0.0f};
        const ResolvedShot result = resolve_shot(shot, weapon, world);
        EXPECT_TRUE(result.hit_target);
        return result.damage;
    };
    const float enemy = damage_to(1.0f);
    EXPECT_NEAR(damage_to(0.33f), enemy * 0.33f, enemy * 0.02f);
}
