#include "game/client/camera_feel.h"

#include <gtest/gtest.h>

using namespace ose;
using namespace ose::client;

TEST(CameraFeel, AimPunchFollowsPartOfTheRecoil) {
    const ViewOffset p = aim_punch(2.0f, 10.0f, 0.45f);
    EXPECT_FLOAT_EQ(p.pitch_degrees, 4.5f);
    EXPECT_FLOAT_EQ(p.yaw_degrees, 0.9f);
    EXPECT_FLOAT_EQ(aim_punch(1.0f, 1.0f, 5.0f).pitch_degrees, 1.0f); // clamped to 1
}

TEST(CameraFeel, ShotKickDecaysAndScalesByWeapon) {
    EXPECT_GT(shot_kick_degrees(WeaponCategory::sniper, 0.0f),
              shot_kick_degrees(WeaponCategory::rifle, 0.0f));
    EXPECT_LT(shot_kick_degrees(WeaponCategory::rifle, 0.1f),
              shot_kick_degrees(WeaponCategory::rifle, 0.0f));
    EXPECT_EQ(shot_kick_degrees(WeaponCategory::rifle, 1.0f), 0.0f);
    EXPECT_EQ(shot_kick_degrees(WeaponCategory::melee, 0.0f), 0.0f);
}

TEST(CameraFeel, ExplosionShakeFadesWithDistanceAndTime) {
    EXPECT_GT(explosion_shake_degrees(50.0f), explosion_shake_degrees(400.0f));
    EXPECT_EQ(explosion_shake_degrees(700.0f), 0.0f);
    CameraShake shake;
    shake.add(explosion_shake_degrees(0.0f), 0.5f);
    const float start = shake.current_amplitude();
    shake.update(0.25f);
    EXPECT_NEAR(shake.current_amplitude(), start * 0.5f, 1e-4f);
    shake.add(0.1f, 1.0f); // weaker bang does not override the running one
    EXPECT_NEAR(shake.current_amplitude(), start * 0.5f, 1e-4f);
    shake.update(1.0f);
    EXPECT_EQ(shake.current_amplitude(), 0.0f);
}

TEST(CameraFeel, ShellFliesRightAndUp) {
    const ShellLaunch s = shell_casing({0, 0, 0}, {1, 0, 0}, {0, -1, 0}, 0.0f);
    EXPECT_LT(s.velocity.y, 0.0f); // along "right"
    EXPECT_GT(s.velocity.z, 0.0f);
    EXPECT_GT(s.position.x, 0.0f); // ahead of the eye
}
