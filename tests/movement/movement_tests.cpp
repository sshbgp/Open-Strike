#include "engine/movement/movement.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

namespace {

using namespace ose;

constexpr float kDt = 1.0f / 128.0f;

[[nodiscard]] MovementRules default_rules() {
    MovementRules rules;
    rules.fixed_dt = kDt;
    return rules;
}

struct Harness {
    MovementRules rules = default_rules();
    CollisionWorld world;
    Movement movement{rules};
    MovementState state;

    void tick(const MovementInput& input) {
        const MovementStep step = movement.step(state, input, world);
        state = step.state;
    }

    void ticks(int count, const MovementInput& input) {
        for (int i = 0; i < count; ++i) {
            tick(input);
        }
    }
};

[[nodiscard]] MovementInput move_x(float direction) {
    MovementInput in;
    in.wish_dir = {direction, 0.0f, 0.0f};
    return in;
}

} // namespace

TEST(MovementMath, FrictionReducesSpeedByExpectedAmount) {
    MovementRules rules = default_rules();
    Vec3 velocity{250.0f, 0.0f, 0.0f};
    apply_ground_friction(velocity, kDt, rules);

    const float expected = 250.0f - (250.0f * rules.friction * kDt);
    EXPECT_NEAR(velocity.x, expected, 0.01f);
    EXPECT_FLOAT_EQ(velocity.y, 0.0f);
}

TEST(MovementMath, GroundAccelerationAddsExpectedSpeed) {
    Vec3 velocity{};
    accelerate(velocity, {1.0f, 0.0f, 0.0f}, 250.0f, 5.5f, kDt);
    EXPECT_NEAR(velocity.x, 5.5f * 250.0f * kDt, 0.01f);
}

TEST(MovementMath, AirAccelerationHonoursWishSpeedCap) {
    Vec3 velocity{0.0f, 0.0f, 200.0f};
    air_accelerate(velocity, {1.0f, 0.0f, 0.0f}, 250.0f, 12.0f, kDt, 30.0f, 1.0f);
    EXPECT_NEAR(velocity.x, 12.0f * 250.0f * kDt, 0.01f);
    EXPECT_LT(velocity.x, 30.0f);
}

TEST(Movement, FrictionStopsHorizontalMovement) {
    Harness h;
    h.state.velocity = {250.0f, 0.0f, 0.0f};
    h.state.grounded = true;

    h.ticks(128, MovementInput{});
    EXPECT_LT(length_2d(h.state.velocity), 10.0f);
    EXPECT_TRUE(h.state.grounded);
}

TEST(Movement, GroundAccelerationReachesMaxSpeed) {
    Harness h;
    h.ticks(192, move_x(1.0f));
    const float speed = length_2d(h.state.velocity);
    EXPECT_GT(speed, 240.0f);
    EXPECT_LE(speed, h.rules.max_speed + 1.0f);
}

TEST(Movement, CounterStrafeStopsFasterThanCoasting) {
    // Coasting: release the movement key. Counter-strafe: tap the opposite key.
    // Counter-strafing can overshoot into the opposite direction if held, so compare
    // the minimum speed reached over the window (the stopping capability).
    Harness coast;
    coast.ticks(128, move_x(1.0f));
    coast.ticks(32, move_x(0.0f));
    const float coasting_speed = length_2d(coast.state.velocity);

    Harness counter;
    counter.ticks(128, move_x(1.0f));
    float minimum_speed = length_2d(counter.state.velocity);
    for (int i = 0; i < 32; ++i) {
        counter.tick(move_x(-1.0f));
        minimum_speed = std::min(minimum_speed, length_2d(counter.state.velocity));
    }

    EXPECT_LT(minimum_speed, coasting_speed);
    EXPECT_LT(minimum_speed, 10.0f);
}

TEST(Movement, JumpReachesSensibleApexAndLands) {
    Harness h;
    h.state.grounded = true;

    float apex = 0.0f;
    bool landed_again = false;
    MovementInput jump;
    jump.jump = true;
    h.tick(jump);

    for (int i = 0; i < 256; ++i) {
        h.tick(MovementInput{});
        apex = std::max(apex, h.state.position.z);
        if (i > 0 && h.state.grounded) {
            landed_again = true;
        }
    }

    // v^2 / 2g = 301.993^2 / 1600 ~= 57 units; discrete integration is slightly lower.
    EXPECT_GT(apex, 45.0f);
    EXPECT_LT(apex, 62.0f);
    EXPECT_TRUE(landed_again);
    EXPECT_TRUE(h.state.grounded);
}

TEST(Movement, HoldingJumpDoesNotAutoBhopByDefault) {
    Harness h;
    h.state.grounded = true;

    MovementInput jump;
    jump.jump = true;
    h.tick(jump);

    int jumps = 0;
    for (int i = 0; i < 512; ++i) {
        const auto step = h.movement.step(h.state, jump, h.world);
        h.state = step.state;
        if (step.jumped) {
            ++jumps;
        }
    }

    EXPECT_EQ(jumps, 0);
    EXPECT_TRUE(h.state.grounded);
}

TEST(Movement, AirStrafeBuildsSpeed) {
    Harness h;
    h.state.grounded = false;
    // Keep the player airborne for the whole window so landing friction does not
    // confound the air-acceleration result.
    h.state.velocity = {250.0f, 0.0f, 1000.0f};

    // Compare horizontal speed: gravity reduces total 3D speed during the fall.
    const float start_speed = length_2d(h.state.velocity);

    // Real air-strafing rotates the wish direction to stay perpendicular to the
    // current velocity; a fixed wish direction merely approaches the 30 u/s cap.
    for (int i = 0; i < 32; ++i) {
        MovementInput in;
        const Vec3 up{0.0f, 0.0f, 1.0f};
        in.wish_dir = normalized_2d(cross(up, h.state.velocity));
        h.tick(in);
    }

    EXPECT_GT(length_2d(h.state.velocity), start_speed + 20.0f);
}

TEST(Movement, JumpTickPreservesHorizontalSpeed) {
    Harness h;
    h.state.grounded = true;
    h.state.velocity = {250.0f, 0.0f, 0.0f};

    MovementInput jump;
    jump.jump = true;
    const MovementStep step = h.movement.step(h.state, jump, h.world);

    EXPECT_TRUE(step.jumped);
    EXPECT_GT(step.state.velocity.z, 0.0f);
    EXPECT_NEAR(length_2d(step.state.velocity), 250.0f, 0.01f);
}

TEST(Movement, BunnyHopSpeedCapCanBeConfigured) {
    MovementRules capped_rules = default_rules();
    Movement movement{capped_rules};
    CollisionWorld world;
    MovementState state;
    state.velocity = {300.0f, 0.0f, 0.0f};
    state.grounded = true;
    MovementInput jump;
    jump.jump = true;
    const MovementStep capped = movement.step(state, jump, world);
    EXPECT_NEAR(length_2d(capped.state.velocity), 275.0f, 0.01f);

    MovementRules free_rules = default_rules();
    free_rules.enable_bunnyhopping = true;
    Movement free_movement{free_rules};
    const MovementStep free = free_movement.step(state, jump, world);
    EXPECT_NEAR(length_2d(free.state.velocity), 300.0f, 0.01f);
}

TEST(Movement, BunnyHopChainDoesNotLoseGroundSpeed) {
    MovementRules rules = default_rules();
    rules.auto_bhop = true;
    Movement movement{rules};
    CollisionWorld world;
    MovementState state;
    state.position = {0.0f, 0.0f, 8.0f};
    state.velocity = {250.0f, 0.0f, 0.0f};
    state.grounded = false;

    MovementInput jump;
    jump.jump = true;
    float minimum_speed = 250.0f;
    for (int i = 0; i < 512; ++i) {
        const MovementStep step = movement.step(state, jump, world);
        state = step.state;
        if (state.grounded) {
            minimum_speed = std::min(minimum_speed, length_2d(state.velocity));
        }
    }
    EXPECT_GT(minimum_speed, 245.0f);
}

TEST(Movement, CrouchJumpStartsAirborne) {
    Harness h;
    h.state.grounded = true;
    h.state.ducking = 1.0f;

    MovementInput jump;
    jump.jump = true;
    const MovementStep step = h.movement.step(h.state, jump, h.world);

    EXPECT_TRUE(step.jumped);
    EXPECT_FALSE(step.state.grounded);
    EXPECT_GT(step.state.velocity.z, 0.0f);
}

TEST(Movement, MaxVelocityClampIsPerAxis) {
    Harness h;
    h.state.grounded = false;
    h.state.velocity = {5000.0f, -5000.0f, 5000.0f};

    h.tick(MovementInput{});

    EXPECT_FLOAT_EQ(h.state.velocity.x, h.rules.max_velocity);
    EXPECT_FLOAT_EQ(h.state.velocity.y, -h.rules.max_velocity);
    EXPECT_LE(h.state.velocity.z, h.rules.max_velocity);
}

TEST(FixedTick, SimulationUses128HzAndFrameGroupingIsIrrelevant) {
    MovementRules rules = default_rules();
    EXPECT_FLOAT_EQ(rules.fixed_dt, 1.0f / 128.0f);

    auto run = [&](const std::vector<int>& groups) {
        Movement movement{rules};
        CollisionWorld world;
        MovementState state;
        int tick = 0;
        for (const int count : groups) {
            for (int i = 0; i < count; ++i) {
                MovementInput input;
                input.wish_dir = {1.0f, 0.0f, 0.0f};
                input.jump = (tick % 37 == 0);
                state = movement.step(state, input, world).state;
                ++tick;
            }
        }
        return state;
    };

    const MovementState a = run({256});
    const MovementState b = run({1, 1, 2, 3, 5, 8, 13, 21, 34, 55, 89, 24});
    EXPECT_EQ(a.position.x, b.position.x);
    EXPECT_EQ(a.position.y, b.position.y);
    EXPECT_EQ(a.position.z, b.position.z);
    EXPECT_EQ(a.velocity.x, b.velocity.x);
    EXPECT_EQ(a.velocity.y, b.velocity.y);
    EXPECT_EQ(a.velocity.z, b.velocity.z);
}

TEST(Collision, WallStopsHorizontalMovement) {
    Harness h;
    h.world.add_box({{100.0f, -64.0f, 0.0f}, {132.0f, 64.0f, 72.0f}});
    h.state.velocity = {250.0f, 0.0f, 0.0f};

    h.ticks(256, move_x(1.0f));

    // Hull half width is 16, so the feet stop at x = 100 - 16 = 84.
    EXPECT_LE(h.state.position.x, 84.1f);
    EXPECT_GE(h.state.position.x, 80.0f);
}

TEST(Collision, FloorHeightFindsStepsAndSlopes) {
    ose::CollisionWorld world;
    world.add_box({{0.0f, 0.0f, 0.0f}, {32.0f, 32.0f, 16.0f}});
    world.add_slope({{100.0f, 0.0f, 0.0f}, {200.0f, 32.0f, 0.0f}}, 50.0f);
    world.add_convex({{-50.0f, -50.0f, 0.0f}, {-30.0f, -30.0f, 8.0f}}, {{{0, 0, 1}, 8.0f},
                                                                        {{0, 0, -1}, 0.0f},
                                                                        {{1, 0, 0}, -30.0f},
                                                                        {{-1, 0, 0}, 50.0f},
                                                                        {{0, 1, 0}, -30.0f},
                                                                        {{0, -1, 0}, 50.0f}});
    EXPECT_FLOAT_EQ(world.floor_height(10.0f, 10.0f, 40.0f), 16.0f); // on the step
    EXPECT_FLOAT_EQ(world.floor_height(10.0f, 10.0f, 10.0f), 0.0f);  // probe starts below its top
    EXPECT_FLOAT_EQ(world.floor_height(50.0f, 10.0f, 40.0f), 0.0f);  // beside it
    EXPECT_NEAR(world.floor_height(150.0f, 10.0f, 80.0f), 25.0f, 1e-3f);
    EXPECT_NEAR(world.floor_height(-40.0f, -40.0f, 40.0f), 8.0f, 1e-3f);
}

TEST(Collision, LandsOnTopOfBox) {
    Harness h;
    h.world.add_box({{0.0f, 0.0f, 0.0f}, {100.0f, 100.0f, 40.0f}});
    h.state.position = {50.0f, 50.0f, 120.0f};
    h.state.grounded = false;

    h.ticks(512, MovementInput{});

    EXPECT_TRUE(h.state.grounded);
    EXPECT_NEAR(h.state.position.z, 40.0f, 0.1f);
}

TEST(Movement, CrouchReducesMaxSpeed) {
    Harness h;
    MovementInput in;
    in.wish_dir = {1.0f, 0.0f, 0.0f};
    in.crouch = true;

    h.ticks(256, in);
    const float crouched_speed = length_2d(h.state.velocity);

    EXPECT_GT(crouched_speed, 60.0f);
    EXPECT_LT(crouched_speed, 95.0f);
    EXPECT_NEAR(h.state.ducking, 1.0f, 0.001f);
}

TEST(Movement, SimulationIsDeterministic) {
    auto run = []() {
        Harness h;
        MovementInput in;
        in.wish_dir = {1.0f, 0.0f, 0.0f};
        for (int i = 0; i < 200; ++i) {
            if (i % 17 == 0) {
                in.jump = true;
            } else {
                in.jump = false;
            }
            h.tick(in);
        }
        return h.state;
    };

    const MovementState a = run();
    const MovementState b = run();

    EXPECT_EQ(a.position.x, b.position.x);
    EXPECT_EQ(a.position.y, b.position.y);
    EXPECT_EQ(a.position.z, b.position.z);
    EXPECT_EQ(a.velocity.x, b.velocity.x);
    EXPECT_EQ(a.velocity.y, b.velocity.y);
    EXPECT_EQ(a.velocity.z, b.velocity.z);
    EXPECT_EQ(a.grounded, b.grounded);
}
TEST(MovementProfiles, NamesAndParsing) {
    EXPECT_STREQ(movement_profile_name(MovementProfile::csgo_inspired), "csgo");
    EXPECT_STREQ(movement_profile_name(MovementProfile::cs2_inspired), "cs2");
    EXPECT_STREQ(movement_profile_name(MovementProfile::openstrike_experimental), "openstrike");

    MovementProfile parsed = MovementProfile::cs2_inspired;
    ASSERT_TRUE(movement_profile_from_name("openstrike", parsed));
    EXPECT_EQ(parsed, MovementProfile::openstrike_experimental);
    EXPECT_FALSE(movement_profile_from_name("invalid", parsed));
}

TEST(MovementProfiles, CsgoMatchesRegressionBaseline) {
    const MovementRules rules = make_movement_rules(MovementProfile::csgo_inspired);
    EXPECT_FLOAT_EQ(rules.max_speed, 250.0f);
    EXPECT_FLOAT_EQ(rules.accelerate, 5.5f);
    EXPECT_FLOAT_EQ(rules.friction, 5.2f);
    EXPECT_FLOAT_EQ(rules.stop_speed, 80.0f);
    EXPECT_FLOAT_EQ(rules.air_accelerate, 12.0f);
    EXPECT_FLOAT_EQ(rules.air_max_wishspeed, 30.0f);
    EXPECT_FLOAT_EQ(rules.jump_velocity, 301.993f);
    EXPECT_FLOAT_EQ(rules.max_velocity, 3500.0f);
    EXPECT_FLOAT_EQ(rules.walk_speed_factor, 0.52f);
    EXPECT_FLOAT_EQ(rules.walkable_normal_z, 0.7f);
    EXPECT_FALSE(rules.auto_bhop);
    EXPECT_FALSE(rules.enable_bunnyhopping);
    EXPECT_FLOAT_EQ(rules.bunnyhop_max_speed_factor, 1.1f);
}

TEST(MovementProfiles, OpenStrikeExperimentalIsDistinct) {
    const MovementRules baseline = make_movement_rules(MovementProfile::csgo_inspired);
    const MovementRules experimental =
        make_movement_rules(MovementProfile::openstrike_experimental);
    EXPECT_GT(experimental.max_speed, baseline.max_speed);
    EXPECT_GT(experimental.air_accelerate, baseline.air_accelerate);
    EXPECT_GT(experimental.air_max_wishspeed, baseline.air_max_wishspeed);
    EXPECT_GT(experimental.jump_velocity, baseline.jump_velocity);
    EXPECT_GT(experimental.step_height, baseline.step_height);
}

TEST(MovementProfiles, SameInputProducesDifferentProfiles) {
    auto run = [](MovementProfile profile) {
        MovementRules rules = make_movement_rules(profile);
        rules.fixed_dt = kDt;
        Movement movement{rules};
        CollisionWorld world;
        MovementState state;
        MovementInput input;
        input.wish_dir = {1.0f, 0.0f, 0.0f};
        for (int i = 0; i < 256; ++i) {
            state = movement.step(state, input, world).state;
        }
        return length_2d(state.velocity);
    };

    const float csgo_speed = run(MovementProfile::csgo_inspired);
    const float experimental_speed = run(MovementProfile::openstrike_experimental);
    EXPECT_GT(experimental_speed, csgo_speed);
}
