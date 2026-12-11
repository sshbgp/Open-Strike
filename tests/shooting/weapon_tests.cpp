#include "engine/weapons/weapon.h"
#include "engine/weapons/weapon_catalog.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstring>

namespace {

using namespace ose;

[[nodiscard]] WeaponDef clean_rifle() {
    WeaponDef def;
    def.id = "test_rifle";
    def.damage = 30;
    def.rpm = 600.0f; // 0.1 s between shots
    def.magazine = 30;
    def.reserve = 90;
    def.reload_seconds = 2.0f;
    def.first_shot_spread = 0.0f;
    def.spread_per_shot = 0.0f;
    def.max_spread = 0.0f;
    def.spread_recovery_per_second = 0.0f;
    def.moving_inaccuracy = 0.0f;
    def.jumping_inaccuracy = 0.0f;
    def.crouch_accuracy_multiplier = 1.0f;
    def.recoil_recovery_per_second = 0.0f;
    return def;
}

[[nodiscard]] FireContext aim_forward() {
    FireContext ctx;
    ctx.origin = {0.0f, 0.0f, 46.0f};
    ctx.direction = {1.0f, 0.0f, 0.0f};
    ctx.grounded = true;
    ctx.rng_seed = 0x12345678ULL;
    return ctx;
}

} // namespace

TEST(Weapon, FireRateIsEnforced) {
    Weapon weapon{clean_rifle()};
    WeaponState state;
    weapon.reset(state);
    const FireContext ctx = aim_forward();
    ShotEvent event;

    weapon.tick(state, 0.0);
    ASSERT_TRUE(weapon.try_fire(state, 0.0, ctx, event));
    EXPECT_EQ(event.ammo_after, 29);

    weapon.tick(state, 0.05);
    EXPECT_FALSE(weapon.try_fire(state, 0.05, ctx, event));

    weapon.tick(state, 0.10);
    EXPECT_TRUE(weapon.try_fire(state, 0.10, ctx, event));
    EXPECT_EQ(event.ammo_after, 28);
}

TEST(Weapon, ReloadRefillsMagazineAndBlocksFiring) {
    Weapon weapon{clean_rifle()};
    WeaponState state;
    weapon.reset(state);
    const FireContext ctx = aim_forward();
    ShotEvent event;

    for (int i = 0; i < 5; ++i) {
        const double now = static_cast<double>(i) * 0.1;
        weapon.tick(state, now);
        ASSERT_TRUE(weapon.try_fire(state, now, ctx, event));
    }
    EXPECT_EQ(state.ammo_in_mag, 25);

    ASSERT_TRUE(weapon.start_reload(state, 0.5));
    weapon.tick(state, 0.6);
    EXPECT_FALSE(weapon.try_fire(state, 0.6, ctx, event));

    weapon.tick(state, 2.5); // 0.5 + 2.0 s reload
    EXPECT_FALSE(state.reloading);
    EXPECT_EQ(state.ammo_in_mag, 30);
    EXPECT_EQ(state.reserve_ammo, 85); // five rounds were loaded
}

TEST(Weapon, RecoilPatternAccumulatesUpward) {
    WeaponDef def = clean_rifle();
    def.recoil_pattern = {{0.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, 2.0f}};
    Weapon weapon{def};
    WeaponState state;
    weapon.reset(state);
    const FireContext ctx = aim_forward();
    ShotEvent first;
    ShotEvent second;
    ShotEvent third;

    weapon.tick(state, 0.0);
    ASSERT_TRUE(weapon.try_fire(state, 0.0, ctx, first));
    weapon.tick(state, 0.2);
    ASSERT_TRUE(weapon.try_fire(state, 0.2, ctx, second));
    weapon.tick(state, 0.4);
    ASSERT_TRUE(weapon.try_fire(state, 0.4, ctx, third));

    EXPECT_NEAR(first.direction.z, 0.0f, 1.0e-5f);
    EXPECT_GT(second.direction.z, 0.005f);
    EXPECT_GT(third.direction.z, second.direction.z);
}

TEST(Weapon, RecoilPatternHoldsItsLastKickPastTheEnd) {
    WeaponDef def = clean_rifle();
    def.recoil_pattern = {{0.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, 2.0f}};
    Weapon weapon{def};
    WeaponState state;
    weapon.reset(state);
    ShotEvent event;
    float previous_pitch = 0.0f;
    for (int i = 0; i < 6; ++i) {
        const double now = 0.1 * i;
        weapon.tick(state, now);
        ASSERT_TRUE(weapon.try_fire(state, now, aim_forward(), event));
        if (i >= 3) { // shots 4-6 keep kicking by the last sample instead of wrapping to 0
            EXPECT_NEAR(event.recoil_pitch_degrees - previous_pitch, 2.0f, 1.0e-4f) << i;
        }
        previous_pitch = event.recoil_pitch_degrees;
    }
}

TEST(Weapon, RecoveredAimRestartsThePattern) {
    WeaponDef def = clean_rifle();
    def.recoil_recovery_per_second = 20.0f;
    def.recoil_pattern = {{0.0f, 1.0f}, {0.0f, 1.0f}, {0.0f, 3.0f}, {0.0f, 3.0f}};
    Weapon weapon{def};
    WeaponState state;
    weapon.reset(state);
    ShotEvent event;
    // Taps 0.3 s apart: 1 degree recovers fully between taps, so every tap is a first shot.
    for (int i = 0; i < 4; ++i) {
        const double now = 0.3 * i;
        weapon.tick(state, now);
        ASSERT_TRUE(weapon.try_fire(state, now, aim_forward(), event));
        EXPECT_NEAR(event.recoil_pitch_degrees, 1.0f, 1.0e-4f) << "tap " << i;
    }
}

TEST(Weapon, PartlyRecoveredAimResumesMidPattern) {
    WeaponDef def = clean_rifle();
    def.recoil_recovery_per_second = 10.0f;
    def.recoil_pattern = {{0.0f, 3.0f}, {0.0f, 3.0f}, {0.0f, 3.0f}, {0.0f, 3.0f}, {0.0f, 20.0f}};
    Weapon weapon{def};
    WeaponState state;
    weapon.reset(state);
    ShotEvent event;
    for (int i = 0; i < 4; ++i) {
        weapon.tick(state, 0.1 * i);
        ASSERT_TRUE(weapon.try_fire(state, 0.1 * i, aim_forward(), event));
    }
    ASSERT_EQ(state.shot_in_burst, 4);               // the next shot would kick 20 degrees
    EXPECT_NEAR(state.recoil_pitch, 12.0f, 1.0e-4f); // no recovery while spraying
    weapon.tick(state, 0.9); // firing stopped at 0.4: 0.5 s x 10 deg/s recovered
    const float remaining = state.recoil_pitch;
    ASSERT_NEAR(remaining, 7.0f, 1.0e-4f); // only partly recovered
    ASSERT_TRUE(weapon.try_fire(state, 0.9, aim_forward(), event));
    // The pattern stepped back with the aim, so this is a 3 degree kick, not shot 5's 20.
    EXPECT_NEAR(event.recoil_pitch_degrees - remaining, 3.0f, 1.0e-4f);
}

TEST(Weapon, IsolatedTapsAreAlwaysFirstShots) {
    WeaponDef def = clean_rifle();
    def.recoil_recovery_per_second = 8.0f;
    def.recoil_pattern = {{0.0f, 0.0f}, {0.0f, 0.5f}, {0.0f, 0.5f}}; // zero first kick
    Weapon weapon{def};
    WeaponState state;
    weapon.reset(state);
    ShotEvent event;
    for (int i = 0; i < 3; ++i) {
        const double now = 2.0 * i;
        weapon.tick(state, now);
        ASSERT_TRUE(weapon.try_fire(state, now, aim_forward(), event));
        EXPECT_NEAR(event.recoil_pitch_degrees, 0.0f, 1.0e-5f) << "tap " << i;
    }
}

TEST(Weapon, PatternRestartsAfterAPauseEvenWithoutRecovery) {
    WeaponDef def = clean_rifle(); // recovery 0
    def.recoil_pattern = {{0.0f, 1.0f}, {0.0f, 5.0f}};
    Weapon weapon{def};
    WeaponState state;
    weapon.reset(state);
    ShotEvent event;
    weapon.tick(state, 0.0);
    ASSERT_TRUE(weapon.try_fire(state, 0.0, aim_forward(), event));
    weapon.tick(state, 3.0);
    ASSERT_TRUE(weapon.try_fire(state, 3.0, aim_forward(), event));
    EXPECT_NEAR(event.recoil_pitch_degrees, 2.0f, 1.0e-4f); // first kick again, not the 5
}

TEST(Weapon, SpreadIsDeterministicFromSeed) {
    WeaponDef def = clean_rifle();
    def.first_shot_spread = 2.0f;
    def.max_spread = 10.0f;
    Weapon weapon{def};

    WeaponState a;
    WeaponState b;
    weapon.reset(a);
    weapon.reset(b);

    FireContext ctx = aim_forward();
    ctx.rng_seed = 42;
    ShotEvent shot_a;
    ShotEvent shot_b;
    weapon.tick(a, 0.0);
    weapon.tick(b, 0.0);
    ASSERT_TRUE(weapon.try_fire(a, 0.0, ctx, shot_a));
    ASSERT_TRUE(weapon.try_fire(b, 0.0, ctx, shot_b));

    EXPECT_FLOAT_EQ(shot_a.direction.x, shot_b.direction.x);
    EXPECT_FLOAT_EQ(shot_a.direction.y, shot_b.direction.y);
    EXPECT_FLOAT_EQ(shot_a.direction.z, shot_b.direction.z);

    FireContext other = ctx;
    other.rng_seed = 43;
    WeaponState c;
    weapon.reset(c);
    ShotEvent shot_c;
    weapon.tick(c, 0.0);
    ASSERT_TRUE(weapon.try_fire(c, 0.0, other, shot_c));

    const Vec3 delta = shot_a.direction - shot_c.direction;
    EXPECT_GT(length(delta), 1.0e-5f);
}

TEST(Weapon, MovementJumpingAndCrouchModifySpread) {
    WeaponDef def = clean_rifle();
    def.first_shot_spread = 0.5f;
    def.moving_inaccuracy = 2.0f;
    def.jumping_inaccuracy = 8.0f;
    def.crouch_accuracy_multiplier = 0.5f;
    def.max_spread = 20.0f;
    Weapon weapon{def};

    auto spread_for = [&](float speed, bool grounded, bool crouched) {
        WeaponState state;
        weapon.reset(state);
        FireContext ctx = aim_forward();
        ctx.horizontal_speed = speed;
        ctx.grounded = grounded;
        ctx.crouched = crouched;
        ShotEvent event;
        weapon.tick(state, 0.0);
        EXPECT_TRUE(weapon.try_fire(state, 0.0, ctx, event));
        return event.spread_degrees;
    };

    const float standing = spread_for(0.0f, true, false);
    const float moving = spread_for(250.0f, true, false);
    const float jumping = spread_for(0.0f, false, false);
    const float crouched = spread_for(250.0f, true, true);

    EXPECT_NEAR(standing, 0.5f, 1.0e-5f);
    EXPECT_GT(moving, standing);
    EXPECT_GT(jumping, standing);
    EXPECT_LT(crouched, moving);
}

TEST(Weapon, MovingInaccuracyStartsAtAccurateSpeed) {
    WeaponDef def = clean_rifle();
    def.move_speed = 250.0f;
    def.first_shot_spread = 0.4f;
    def.moving_inaccuracy = 2.0f;
    def.max_spread = 20.0f;
    Weapon weapon{def};

    auto spread_at = [&](float speed) {
        WeaponState state;
        weapon.reset(state);
        FireContext ctx = aim_forward();
        ctx.horizontal_speed = speed;
        ShotEvent event;
        weapon.tick(state, 0.0);
        EXPECT_TRUE(weapon.try_fire(state, 0.0, ctx, event));
        return event.spread_degrees;
    };

    const float standing = spread_at(0.0f);
    EXPECT_NEAR(spread_at(250.0f * 0.34f), standing, 1.0e-4f);
    EXPECT_NEAR(spread_at(250.0f), standing + 2.0f, 1.0e-4f);
    // Walking pace rises linearly; a run climbs on the harsh curve (about 0.89 of the penalty
    // here).
    EXPECT_NEAR(spread_at(250.0f * 0.5f), standing + 2.0f * ose::movement_inaccuracy_fraction(0.5f),
                1.0e-3f);
    const float mid_speed = 250.0f * (0.34f + 0.95f) * 0.5f;
    EXPECT_NEAR(spread_at(mid_speed), standing + 2.0f * std::pow(0.5f, 0.25f), 1.0e-3f);
}

TEST(Weapon, LandingInaccuracyFadesAndDoesNotStackInTheAir) {
    WeaponDef def = clean_rifle();
    def.first_shot_spread = 0.4f;
    def.jumping_inaccuracy = 8.0f;
    def.max_spread = 20.0f;
    Weapon weapon{def};

    auto spread_at = [&](bool grounded, float since_land) {
        WeaponState state;
        weapon.reset(state);
        FireContext ctx = aim_forward();
        ctx.grounded = grounded;
        ctx.seconds_since_land = since_land;
        ShotEvent event;
        weapon.tick(state, 0.0);
        EXPECT_TRUE(weapon.try_fire(state, 0.0, ctx, event));
        return event.spread_degrees;
    };

    const float standing = spread_at(true, -1.0f);
    EXPECT_NEAR(spread_at(true, 0.0f), standing + 8.0f, 1.0e-4f);
    EXPECT_NEAR(spread_at(true, 0.125f), standing + 4.0f, 1.0e-3f);
    EXPECT_NEAR(spread_at(true, kLandingPenaltySeconds), standing, 1.0e-4f);
    EXPECT_NEAR(spread_at(false, 0.0f), standing + 8.0f, 1.0e-4f);
}

TEST(Weapon, SpraySpreadAccumulates) {
    WeaponDef def = clean_rifle();
    def.first_shot_spread = 0.2f;
    def.spread_per_shot = 0.5f;
    def.max_spread = 10.0f;
    def.spread_recovery_per_second = 0.5f;
    Weapon weapon{def};
    WeaponState state;
    weapon.reset(state);
    const FireContext ctx = aim_forward();

    float previous = 0.0f;
    for (int i = 0; i < 6; ++i) {
        const double now = static_cast<double>(i) * 0.1;
        weapon.tick(state, now);
        ShotEvent event;
        ASSERT_TRUE(weapon.try_fire(state, now, ctx, event));
        if (i > 0) {
            EXPECT_GT(event.spread_degrees, previous);
        }
        previous = event.spread_degrees;
    }
}

TEST(Weapon, RotateDirectionYawAndPitch) {
    const Vec3 yawed = rotate_direction({1.0f, 0.0f, 0.0f}, 90.0f, 0.0f);
    EXPECT_NEAR(yawed.x, 0.0f, 1.0e-4f);
    EXPECT_NEAR(yawed.y, 1.0f, 1.0e-4f);
    EXPECT_NEAR(yawed.z, 0.0f, 1.0e-4f);

    const Vec3 pitched = rotate_direction({1.0f, 0.0f, 0.0f}, 0.0f, 90.0f);
    EXPECT_NEAR(pitched.x, 0.0f, 1.0e-4f);
    EXPECT_NEAR(pitched.y, 0.0f, 1.0e-4f);
    EXPECT_NEAR(pitched.z, 1.0f, 1.0e-4f);
}

TEST(Weapon, DeployBlocksFiringUntilDrawn) {
    WeaponDef def = clean_rifle();
    def.deploy_seconds = 1.0f;
    Weapon weapon{def};
    WeaponState state;
    weapon.reset(state);
    const FireContext ctx = aim_forward();
    ShotEvent event;

    weapon.deploy(state, 5.0);
    weapon.tick(state, 5.5);
    EXPECT_FALSE(weapon.try_fire(state, 5.5, ctx, event));
    EXPECT_EQ(state.ammo_in_mag, 30) << "a blocked shot costs nothing";
    weapon.tick(state, 6.0);
    EXPECT_TRUE(weapon.try_fire(state, 6.0, ctx, event));
}

TEST(Weapon, DeployCancelsReloadAndNeverShortensAWait) {
    WeaponDef def = clean_rifle();
    def.deploy_seconds = 0.5f;
    def.rpm = 30.0f; // 2 s between shots, like a slow bolt
    Weapon weapon{def};
    WeaponState state;
    weapon.reset(state);
    const FireContext ctx = aim_forward();
    ShotEvent event;

    weapon.tick(state, 0.0);
    ASSERT_TRUE(weapon.try_fire(state, 0.0, ctx, event)); // next shot at 2.0
    weapon.deploy(state, 0.1);                            // quick switch away and back
    EXPECT_DOUBLE_EQ(state.next_fire_time, 2.0) << "switching cannot skip the bolt cycle";

    ASSERT_TRUE(weapon.start_reload(state, 3.0));
    weapon.deploy(state, 3.1);
    EXPECT_FALSE(state.reloading);
    EXPECT_DOUBLE_EQ(state.next_fire_time, 3.6);
}

TEST(Weapon, CatalogDrawTimesByClass) {
    EXPECT_FLOAT_EQ(weapon_def(*find_weapon("m9_bayonet")).deploy_seconds, 0.5f);
    EXPECT_FLOAT_EQ(weapon_def(*find_weapon("glock17")).deploy_seconds, 0.8f);
    EXPECT_FLOAT_EQ(weapon_def(*find_weapon("rifle")).deploy_seconds, 1.0f);
    EXPECT_FLOAT_EQ(weapon_def(*find_weapon("awp")).deploy_seconds, 1.25f);
}

TEST(WeaponMovementInaccuracy, RunningRisesFastWalkingRisesGently) {
    EXPECT_EQ(ose::movement_inaccuracy_fraction(0.0f), 0.0f);
    EXPECT_EQ(ose::movement_inaccuracy_fraction(0.34f), 0.0f);
    EXPECT_FLOAT_EQ(ose::movement_inaccuracy_fraction(1.0f), 1.0f);
    // Walking pace: linear and small.
    EXPECT_NEAR(ose::movement_inaccuracy_fraction(0.50f), 0.262f, 0.01f);
    // Just above walking pace the run curve takes over and is already most of the penalty.
    EXPECT_GT(ose::movement_inaccuracy_fraction(0.60f), 0.6f);
    EXPECT_LT(ose::movement_inaccuracy_fraction(0.60f), 1.0f);
}

// The client predicts a shot and the server resolves it from the same seed. Two independent
// weapon instances fed the same inputs must give bit-identical bullet directions, for every
// catalog weapon, over a long spray with varying movement.
TEST(WeaponDeterminism, ClientAndServerSprayAreBitIdentical) {
    for (const WeaponDef& def : weapon_catalog()) {
        Weapon client{def};
        Weapon server{def};
        WeaponState client_state;
        WeaponState server_state;
        client.reset(client_state);
        server.reset(server_state);
        double now = 0.0;
        for (int shot = 0; shot < 400; ++shot) {
            // Refill so the test sprays far past one magazine.
            client_state.ammo_in_mag = server_state.ammo_in_mag = def.magazine;
            FireContext ctx;
            ctx.origin = {static_cast<float>(shot), 2.0f, 64.0f};
            ctx.direction = normalized(Vec3{1.0f, 0.1f * static_cast<float>(shot % 7), 0.05f});
            ctx.horizontal_speed = static_cast<float>((shot * 37) % 260);
            ctx.grounded = shot % 11 != 0;
            ctx.crouched = shot % 5 == 0;
            ctx.scoped = shot % 3 == 0;
            ctx.rng_seed = 0xC0FFEEull + static_cast<uint64_t>(shot / 40);
            now +=
                60.0 / static_cast<double>(std::max(def.rpm, 1.0f)) * (shot % 17 == 0 ? 8.0 : 1.0);
            client.tick(client_state, now);
            server.tick(server_state, now);
            ShotEvent a;
            ShotEvent b;
            const bool fired_a = client.try_fire(client_state, now, ctx, a);
            const bool fired_b = server.try_fire(server_state, now, ctx, b);
            ASSERT_EQ(fired_a, fired_b) << def.name << " shot " << shot;
            if (!fired_a) {
                continue;
            }
            const auto pa = client.pellet_directions(a);
            const auto pb = server.pellet_directions(b);
            ASSERT_EQ(pa.size(), pb.size()) << def.name;
            for (std::size_t i = 0; i < pa.size(); ++i) {
                ASSERT_EQ(std::memcmp(&pa[i], &pb[i], sizeof(Vec3)), 0)
                    << def.name << " shot " << shot << " pellet " << i;
            }
        }
    }
}
