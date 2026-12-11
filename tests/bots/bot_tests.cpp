#include "game/bots/bots.h"

#include "engine/console/console.h"

#include <gtest/gtest.h>

namespace {

using namespace ose;

CollisionWorld make_room() {
    CollisionWorld world;
    world.add_box({{-512.0f, -512.0f, -16.0f}, {512.0f, 512.0f, 0.0f}}); // floor
    world.add_box({{-16.0f, -512.0f, 0.0f}, {16.0f, 256.0f, 128.0f}});   // wall with a gap at +Y
    return world;
}

TEST(Bots, LineOfSightBlockedByWall) {
    const CollisionWorld world = make_room();
    EXPECT_FALSE(bots::line_of_sight(world, {-200.0f, 0.0f, 64.0f}, {200.0f, 0.0f, 64.0f}));
    EXPECT_TRUE(bots::line_of_sight(world, {-200.0f, 400.0f, 64.0f}, {200.0f, 400.0f, 64.0f}));
    // Over the wall.
    EXPECT_TRUE(bots::line_of_sight(world, {-200.0f, 0.0f, 200.0f}, {200.0f, 0.0f, 200.0f}));
}

TEST(Bots, NavigationRoutesAroundWall) {
    const CollisionWorld world = make_room();
    const Movement movement{MovementRules{}};
    bots::NavGraph nav;
    nav.build(world, movement, {{-512.0f, -512.0f, -16.0f}, {512.0f, 512.0f, 128.0f}}, 64.0f);
    ASSERT_FALSE(nav.empty());
    const int start = nav.nearest({-300.0f, -300.0f, 0.0f});
    const int goal = nav.nearest({300.0f, -300.0f, 0.0f});
    ASSERT_GE(start, 0);
    ASSERT_GE(goal, 0);
    const std::vector<int> path = nav.find_path(start, goal);
    ASSERT_FALSE(path.empty());
    float max_y = -1e9f;
    for (const int node : path) {
        max_y = std::max(max_y, nav.nodes()[static_cast<std::size_t>(node)].position.y);
    }
    EXPECT_GT(max_y, 256.0f) << "path should detour through the gap";
}

TEST(Bots, CombatBotSpotsAndShootsPlayer) {
    const CollisionWorld world = make_room();
    const Movement movement{MovementRules{}};
    bots::BotManager manager;
    manager.set_difficulty(bots::Difficulty::expert);
    manager.set_spawns(0, {{-300.0f, 400.0f, 0.0f}}, {0.0f});
    manager.build_navigation(world, movement);
    bots::Bot& bot = manager.add_combat_bot("Test", 2, find_weapon("rifle").value());
    bot.move.position = {-300.0f, 400.0f, 0.0f};
    bot.yaw = 0.0f;

    bots::TickContext context;
    context.world = &world;
    context.movement = &movement;
    context.external.push_back({-1, 1, {300.0f, 400.0f, 0.0f}, 0.0f, true});
    float damage = 0.0f;
    std::vector<bots::Shot> shots;
    for (int tick = 0; tick < 128 * 3; ++tick) {
        context.now = tick / 128.0;
        shots.clear();
        manager.tick(context, shots);
        for (const bots::Shot& shot : shots) {
            if (shot.victim == -1) {
                damage += shot.damage;
            }
        }
    }
    EXPECT_EQ(manager.bots()[0].task, bots::Task::engage);
    EXPECT_GT(damage, 0.0f);
}

TEST(Bots, HiddenPlayerIsNotShot) {
    const CollisionWorld world = make_room();
    const Movement movement{MovementRules{}};
    bots::BotManager manager;
    manager.set_spawns(0, {{-300.0f, 0.0f, 0.0f}}, {0.0f});
    (void)manager.add_combat_bot("Test", 2, find_weapon("rifle").value());
    manager.set_frozen(false);
    bots::TickContext context;
    context.world = &world;
    context.movement = &movement;
    context.external.push_back({-1, 1, {300.0f, 0.0f, 0.0f}, 0.0f, true});
    std::vector<bots::Shot> shots;
    for (int tick = 0; tick < 64; ++tick) {
        context.now = tick / 128.0;
        manager.tick(context, shots);
    }
    for (const bots::Shot& shot : shots) {
        EXPECT_NE(shot.victim, -1);
    }
}

TEST(Console, AliasAndIncrementvar) {
    Console console;
    console.register_default_commands();
    console.register_cvar("volume", "0.5", "test");
    ASSERT_TRUE(console.execute("alias louder \"incrementvar volume 0 1 0.25\""));
    ASSERT_TRUE(console.execute("louder"));
    EXPECT_FLOAT_EQ(console.get_float("volume"), 0.75f);
    ASSERT_TRUE(console.execute("louder; louder"));
    EXPECT_FLOAT_EQ(console.get_float("volume"), 0.0f); // wrapped past max
    ASSERT_TRUE(console.execute("toggle volume 0 0.5 1"));
    EXPECT_FLOAT_EQ(console.get_float("volume"), 0.5f);
}

} // namespace

namespace {

TEST(Bots, TargetSettingsStrafeStaysNearHomeAndFacesPlayer) {
    const CollisionWorld world = make_room();
    const Movement movement{MovementRules{}};
    bots::BotManager manager;
    bots::TargetSettings settings;
    settings.motion = bots::TargetSettings::Motion::strafe;
    settings.health = 1.0f;
    settings.armor = 100.0f;
    settings.helmet = true;
    manager.set_target_settings(settings);
    (void)manager.add_target_bot({200.0f, 0.0f, 0.0f}, 180.0f, false);
    manager.reset_targets(0.0);
    EXPECT_FLOAT_EQ(manager.bots()[0].health, 1.0f);
    EXPECT_TRUE(manager.bots()[0].helmet);

    bots::TickContext context;
    context.world = &world;
    context.movement = &movement;
    context.external.push_back({-1, 0, {0.0f, 0.0f, 0.0f}, 0.0f, true});
    std::vector<bots::Shot> shots;
    float max_offset = 0.0f;
    bool moved = false;
    for (int i = 0; i < 128 * 6; ++i) {
        context.now = i / 128.0;
        manager.tick(context, shots);
        const Vec3 p = manager.bots()[0].move.position;
        max_offset = std::max(max_offset, std::abs(p.y));
        moved = moved || std::abs(p.y) > 20.0f;
    }
    EXPECT_TRUE(moved);
    EXPECT_LT(max_offset, 130.0f);
    EXPECT_NEAR(std::abs(manager.bots()[0].yaw), 180.0f, 45.0f); // looking back at the player
    EXPECT_TRUE(shots.empty());

    // One tap kills; respawn waits for the configured delay.
    EXPECT_TRUE(manager.damage_bot(0, 5.0f, 10.0, {}));
    EXPECT_FALSE(manager.bots()[0].alive);
}

} // namespace

TEST(BotSmoke, SmokeBlocksSightLinesThroughTheCloud) {
    const std::vector<ose::Vec3> smokes{{500.0f, 0.0f, 64.0f}};
    EXPECT_TRUE(ose::bots::smoke_blocks({0, 0, 64}, {1000, 0, 64}, smokes, 144.0f));
    EXPECT_FALSE(ose::bots::smoke_blocks({0, 400, 64}, {1000, 400, 64}, smokes, 144.0f));
    EXPECT_FALSE(ose::bots::smoke_blocks({0, 0, 64}, {300, 0, 64}, smokes, 144.0f));
}
