#include "engine/movement/movement.h"
#include "engine/movement/movement_validation.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <vector>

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

    void tick(MovementInput input) {
        const MovementStep step = movement.step(state, input, world);
        state = step.state;
    }

    void ticks(int count, MovementInput input) {
        for (int i = 0; i < count; ++i) {
            tick(input);
        }
    }
};

[[nodiscard]] MovementInput forward_input() {
    MovementInput input;
    input.wish_dir = {1.0f, 0.0f, 0.0f};
    return input;
}

[[nodiscard]] std::vector<Plane> box_planes(const Aabb& box) {
    return {{{1.0f, 0.0f, 0.0f}, box.max.x}, {{-1.0f, 0.0f, 0.0f}, -box.min.x},
            {{0.0f, 1.0f, 0.0f}, box.max.y}, {{0.0f, -1.0f, 0.0f}, -box.min.y},
            {{0.0f, 0.0f, 1.0f}, box.max.z}, {{0.0f, 0.0f, -1.0f}, -box.min.z}};
}

[[nodiscard]] std::vector<Plane> wedge_planes(const Aabb& box, float rise) {
    const float width = box.max.x - box.min.x;
    const Plane top{normalized({-rise, 0.0f, width}), 0.0f};
    return {{{1.0f, 0.0f, 0.0f}, box.max.x},
            {{-1.0f, 0.0f, 0.0f}, -box.min.x},
            {{0.0f, 1.0f, 0.0f}, box.max.y},
            {{0.0f, -1.0f, 0.0f}, -box.min.y},
            {top.normal, dot(top.normal, {box.min.x, box.min.y, box.max.z})},
            {{0.0f, 0.0f, -1.0f}, -box.min.z}};
}

} // namespace

TEST(Stairs, ClimbsLowStepAndContinues) {
    Harness h;
    h.world.add_box({{100.0f, -100.0f, 0.0f}, {500.0f, 100.0f, 8.0f}});

    h.ticks(160, forward_input());

    EXPECT_GT(h.state.position.x, 150.0f);
    EXPECT_NEAR(h.state.position.z, 8.0f, 0.2f);
    EXPECT_TRUE(h.state.grounded);
}

TEST(Stairs, ClimbsTwoConsecutiveSteps) {
    Harness h;
    h.world.add_box({{100.0f, -100.0f, 0.0f}, {220.0f, 100.0f, 8.0f}});
    h.world.add_box({{220.0f, -100.0f, 0.0f}, {500.0f, 100.0f, 16.0f}});

    h.ticks(200, forward_input());

    EXPECT_GT(h.state.position.x, 240.0f);
    EXPECT_NEAR(h.state.position.z, 16.0f, 0.3f);
    EXPECT_TRUE(h.state.grounded);
}

TEST(Stairs, TallWallStillBlocks) {
    Harness h;
    h.world.add_box({{100.0f, -100.0f, 0.0f}, {500.0f, 100.0f, 40.0f}});

    h.ticks(160, forward_input());

    EXPECT_LE(h.state.position.x, 84.5f);
    EXPECT_NEAR(h.state.position.z, 0.0f, 0.2f);
}

TEST(Crouch, CannotStandUnderLowCeiling) {
    Harness h;
    h.world.add_box({{-100.0f, -100.0f, 55.0f}, {100.0f, 100.0f, 65.0f}});
    h.state.ducking = 1.0f;
    h.state.grounded = true;

    MovementInput no_crouch; // crouch = false
    h.ticks(128, no_crouch);

    EXPECT_NEAR(h.state.ducking, 1.0f, 0.001f);
}

TEST(Crouch, StandsUpWhenClear) {
    Harness h;
    h.state.ducking = 1.0f;
    h.state.grounded = true;

    MovementInput no_crouch;
    h.ticks(128, no_crouch);

    EXPECT_NEAR(h.state.ducking, 0.0f, 0.001f);
}

TEST(PlayerCollision, AnotherPlayerBlocksMovement) {
    Harness h;
    // A standing player-sized box at x = 100..132.
    h.world.add_box({{100.0f, -16.0f, 0.0f}, {132.0f, 16.0f, 72.0f}});

    h.ticks(160, forward_input());

    EXPECT_LE(h.state.position.x, 84.5f);
}

TEST(MovementValidation, AcceptsPlausibleTick) {
    MovementRules rules = default_rules();
    MovementState previous;
    previous.velocity = {250.0f, 0.0f, 0.0f};
    MovementState next = previous;
    next.position = {250.0f * kDt, 0.0f, 0.0f};

    const auto result = validate_tick(previous, next, rules);
    EXPECT_TRUE(result.ok) << result.reason;
}

TEST(MovementValidation, RejectsTeleport) {
    MovementRules rules = default_rules();
    MovementState previous;
    MovementState next;
    next.position = {1000.0f, 0.0f, 0.0f};

    const auto result = validate_tick(previous, next, rules);
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(result.reason, "displacement per tick exceeds limit");
}

TEST(MovementValidation, RejectsNonFiniteState) {
    MovementRules rules = default_rules();
    MovementState previous;
    MovementState next;
    next.velocity.x = std::numeric_limits<float>::infinity();

    const auto result = validate_tick(previous, next, rules);
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(result.reason, "non-finite movement state");
}

TEST(MovementValidation, RejectsClaimedPositionDrift) {
    MovementState server;
    MovementState claimed;
    claimed.position = {100.0f, 0.0f, 0.0f};

    const auto result = validate_claimed_state(server, claimed);
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(result.reason, "client position deviates from server state");
}

TEST(MovementValidation, AcceptsSmallClaimedError) {
    MovementState server;
    MovementState claimed;
    claimed.position = {1.0f, 0.0f, 0.0f};

    const auto result = validate_claimed_state(server, claimed);
    EXPECT_TRUE(result.ok) << result.reason;
}
TEST(Collision, SlidesAlongWallInsteadOfStopping) {
    Harness h;
    h.world.add_box({{100.0f, -200.0f, 0.0f}, {132.0f, 200.0f, 72.0f}});
    h.state.velocity = {250.0f, 250.0f, 0.0f};

    MovementInput input;
    input.wish_dir = {1.0f, 1.0f, 0.0f};
    h.ticks(96, input);

    EXPECT_LE(h.state.position.x, 84.5f);
    EXPECT_GT(h.state.position.y, 80.0f);
    EXPECT_GT(h.state.velocity.y, 0.0f);
}

TEST(Collision, ThinWallStopsHighSpeedSweep) {
    Harness h;
    h.world.add_box({{100.0f, -200.0f, 0.0f}, {104.0f, 200.0f, 72.0f}});
    h.state.position = {60.0f, 0.0f, 0.0f};
    h.state.velocity = {h.rules.max_velocity, 0.0f, 0.0f};

    h.tick(MovementInput{});

    EXPECT_LE(h.state.position.x, 84.5f);
    EXPECT_LE(h.state.velocity.x, 0.0f);
}

TEST(CollisionWorldHighSpeed, DirectSweepStopsThinWall) {
    CollisionWorld world;
    world.add_box({{100.0f, -200.0f, 0.0f}, {104.0f, 200.0f, 72.0f}});
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 velocity{20000.0f, 0.0f, 0.0f};
    const auto result = world.move_hull(position, velocity, {16.0f, 16.0f, 36.0f}, kDt);

    EXPECT_LE(position.x, 84.5f);
    EXPECT_LE(velocity.x, 0.0f);
    EXPECT_TRUE(result.hit_x);
}

TEST(Collision, CornerDoesNotPenetrateEitherAxis) {
    Harness h;
    h.world.add_box({{100.0f, -200.0f, 0.0f}, {132.0f, 200.0f, 72.0f}});
    h.world.add_box({{-200.0f, 100.0f, 0.0f}, {200.0f, 132.0f, 72.0f}});

    MovementInput input;
    input.wish_dir = {1.0f, 1.0f, 0.0f};
    h.ticks(128, input);

    EXPECT_LE(h.state.position.x, 84.5f);
    EXPECT_LE(h.state.position.y, 84.5f);
}

TEST(Collision, RepeatedSweepsAreDeterministic) {
    auto run = []() {
        Harness h;
        h.world.add_box({{100.0f, -200.0f, 0.0f}, {132.0f, 200.0f, 72.0f}});
        h.state.velocity = {250.0f, 120.0f, 0.0f};
        MovementInput input;
        input.wish_dir = {1.0f, 0.5f, 0.0f};
        for (int i = 0; i < 300; ++i) {
            h.tick(input);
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
}
TEST(Slopes, PlayerWalksUpSlope) {
    Harness h;
    h.world.add_slope({{0.0f, -100.0f, 0.0f}, {300.0f, 100.0f, 40.0f}}, 64.0f);
    h.state.position = {10.0f, 0.0f, 40.0f};
    h.state.grounded = true;

    h.ticks(96, forward_input());

    EXPECT_GT(h.state.position.x, 100.0f);
    EXPECT_GT(h.state.position.z, 55.0f);
    EXPECT_TRUE(h.state.grounded);
}

TEST(Slopes, FallingPlayerLandsOnSlope) {
    Harness h;
    h.world.add_slope({{0.0f, -100.0f, 0.0f}, {300.0f, 100.0f, 40.0f}}, 64.0f);
    h.state.position = {150.0f, 0.0f, 200.0f};
    h.state.grounded = false;

    h.ticks(512, MovementInput{});

    EXPECT_TRUE(h.state.grounded);
    EXPECT_NEAR(h.state.position.z, 72.0f, 0.5f);
}

TEST(Slopes, SlopeRiseIsDeterministic) {
    auto run = []() {
        Harness h;
        h.world.add_slope({{0.0f, -100.0f, 0.0f}, {300.0f, 100.0f, 40.0f}}, 64.0f);
        h.state.position = {10.0f, 0.0f, 40.0f};
        h.state.grounded = true;
        h.ticks(128, forward_input());
        return h.state;
    };
    const MovementState a = run();
    const MovementState b = run();
    EXPECT_EQ(a.position.x, b.position.x);
    EXPECT_EQ(a.position.z, b.position.z);
}

TEST(Stairs, WalksDownStepWithoutLaunching) {
    Harness h;
    h.world.add_box({{-100.0f, -100.0f, 0.0f}, {100.0f, 100.0f, 16.0f}});
    h.world.add_box({{100.0f, -100.0f, 0.0f}, {300.0f, 100.0f, 8.0f}});
    h.state.position = {80.0f, 0.0f, 16.0f};
    h.state.grounded = true;

    h.ticks(96, forward_input());

    EXPECT_NEAR(h.state.position.z, 8.0f, 0.2f);
    EXPECT_TRUE(h.state.grounded);
}

TEST(Collision, StartSolidIsRecovered) {
    Harness h;
    h.world.add_box({{0.0f, 0.0f, 0.0f}, {100.0f, 100.0f, 72.0f}});
    h.state.position = {50.0f, 50.0f, 20.0f};
    h.state.grounded = true;

    h.tick(MovementInput{});

    EXPECT_FALSE(
        h.world.hull_overlaps_solid(h.state.position, h.movement.hull_half_extents(h.state)));
}

TEST(Slopes, SteepSlopeIsNotGround) {
    Harness h;
    h.world.add_slope({{0.0f, -100.0f, 0.0f}, {100.0f, 100.0f, 0.0f}}, 200.0f);
    h.state.position = {50.0f, 0.0f, 100.0f};
    h.state.velocity = {0.0f, 0.0f, -100.0f};
    h.state.grounded = false;

    h.tick(MovementInput{});

    EXPECT_FALSE(h.state.grounded);
}

TEST(Convex, WallStopsAndSlides) {
    Harness h;
    const Aabb box{{100.0f, -200.0f, 0.0f}, {132.0f, 200.0f, 72.0f}};
    h.world.add_convex(box, box_planes(box));
    h.state.velocity = {250.0f, 250.0f, 0.0f};

    MovementInput input;
    input.wish_dir = {1.0f, 1.0f, 0.0f};
    h.ticks(96, input);

    EXPECT_LE(h.state.position.x, 84.5f);
    EXPECT_GT(h.state.position.y, 80.0f);
    EXPECT_GT(h.state.velocity.y, 0.0f);
    EXPECT_FALSE(
        h.world.hull_overlaps_solid(h.state.position, h.movement.hull_half_extents(h.state)));
}

TEST(Convex, ThinWallStopsHighSpeedSweep) {
    Harness h;
    const Aabb box{{100.0f, -200.0f, 0.0f}, {104.0f, 200.0f, 72.0f}};
    h.world.add_convex(box, box_planes(box));
    h.state.position = {60.0f, 0.0f, 0.0f};
    h.state.velocity = {h.rules.max_velocity, 0.0f, 0.0f};

    h.tick(MovementInput{});

    EXPECT_LE(h.state.position.x, 84.5f);
    EXPECT_LE(h.state.velocity.x, 0.0f);
}

TEST(Convex, PlayerWalksUpWedge) {
    Harness h;
    const Aabb box{{0.0f, -100.0f, 0.0f}, {300.0f, 100.0f, 40.0f}};
    const Aabb bounds{{0.0f, -100.0f, 0.0f}, {300.0f, 100.0f, 104.0f}};
    h.world.add_convex(bounds, wedge_planes(box, 64.0f));
    h.state.position = {10.0f, 0.0f, 40.0f};
    h.state.grounded = true;

    h.ticks(160, forward_input());

    EXPECT_GT(h.state.position.x, 100.0f);
    EXPECT_GT(h.state.position.z, 55.0f);
    EXPECT_TRUE(h.state.grounded);
}

TEST(Convex, FallingPlayerLandsOnSurface) {
    Harness h;
    const Aabb box{{0.0f, -100.0f, 0.0f}, {300.0f, 100.0f, 40.0f}};
    h.world.add_convex(box, box_planes(box));
    h.state.position = {150.0f, 0.0f, 200.0f};
    h.state.grounded = false;

    h.ticks(512, MovementInput{});

    EXPECT_TRUE(h.state.grounded);
    EXPECT_NEAR(h.state.position.z, 40.0f, 0.5f);
}

TEST(Convex, RepeatedSimulationIsDeterministic) {
    auto run = []() {
        Harness h;
        const Aabb box{{100.0f, -200.0f, 0.0f}, {132.0f, 200.0f, 72.0f}};
        h.world.add_convex(box, box_planes(box));
        h.state.velocity = {250.0f, 120.0f, 0.0f};
        MovementInput input;
        input.wish_dir = {1.0f, 0.5f, 0.0f};
        h.ticks(300, input);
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
}

TEST(WeaponSpeed, HeldWeaponCapsGroundSpeed) {
    Harness h;
    h.world.add_box({{-5000.0f, -500.0f, -16.0f}, {5000.0f, 500.0f, 0.0f}});
    h.state.grounded = true;
    MovementInput input = forward_input();
    input.max_speed = 215.0f;
    h.ticks(400, input);
    EXPECT_NEAR(length_2d(h.state.velocity), 215.0f, 1.0f);
    input.max_speed = 0.0f; // no weapon cap: rules speed
    h.ticks(400, input);
    EXPECT_NEAR(length_2d(h.state.velocity), h.rules.max_speed, 1.0f);
}

TEST(CollisionBvh, LargeWorldMatchesSmallWorldAndPreservesDynamicTail) {
    // 32 static boxes triggers the BVH (>= 16), plus 16 slopes and 16 convex brushes.
    CollisionWorld bvh_world;
    for (int i = 0; i < 32; ++i) {
        const float x = 200.0f + static_cast<float>(i % 8) * 96.0f;
        const float y = -200.0f + static_cast<float>(i / 8) * 96.0f;
        bvh_world.add_box({{x, y, 0.0f}, {x + 48.0f, y + 48.0f, 64.0f}});
    }
    for (int i = 0; i < 16; ++i) {
        const float x = -400.0f - static_cast<float>(i) * 120.0f;
        bvh_world.add_slope({{x, -40.0f, 0.0f}, {x + 80.0f, 40.0f, 16.0f}}, 24.0f);
        const Aabb cbox{{x, 120.0f, 0.0f}, {x + 40.0f, 160.0f, 40.0f}};
        bvh_world.add_convex(cbox, box_planes(cbox));
    }
    bvh_world.build_bvh();

    // Check floor_height on static box, slope, and convex brush.
    EXPECT_NEAR(bvh_world.floor_height(224.0f, -176.0f, 100.0f), 64.0f, 1.0e-3f);
    EXPECT_NEAR(bvh_world.floor_height(-360.0f, 0.0f, 100.0f), 28.0f, 1.0e-3f);
    EXPECT_NEAR(bvh_world.floor_height(-380.0f, 140.0f, 100.0f), 40.0f, 1.0e-3f);

    // Add a temporary dynamic box (representing another player) after the static BVH,
    // verify collision stops against it, then truncate back to static size.
    const std::size_t static_count = bvh_world.boxes().size();
    bvh_world.add_box({{64.0f, -16.0f, 0.0f}, {96.0f, 16.0f, 72.0f}});

    Movement movement{make_movement_rules(MovementProfile::csgo_inspired)};
    MovementState state;
    state.position = {16.0f, 0.0f, 0.0f};
    state.grounded = true;
    MovementInput forward = forward_input();
    for (int i = 0; i < 64; ++i) {
        state = movement.step(state, forward, bvh_world).state;
    }
    // Player hull half_width is 16 -> feet cannot cross x = 64 - 16 = 48.
    EXPECT_LE(state.position.x, 48.05f);

    // Truncate back to static boxes: dynamic obstacle vanishes without breaking the static BVH.
    bvh_world.truncate_boxes(static_count);
    for (int i = 0; i < 64; ++i) {
        state = movement.step(state, forward, bvh_world).state;
    }
    EXPECT_GT(state.position.x, 120.0f);
    EXPECT_TRUE(bvh_world.hull_overlaps_solid({224.0f, -176.0f, 10.0f}, {16.0f, 16.0f, 36.0f}));
    EXPECT_FALSE(bvh_world.hull_overlaps_solid({0.0f, 0.0f, 0.0f}, {16.0f, 16.0f, 36.0f}));
}
