#include "engine/input/input.h"

#include <gtest/gtest.h>

#include <cmath>

namespace {

using namespace ose;

[[nodiscard]] InputFrame with_forward() {
    InputFrame frame;
    frame.forward.down = true;
    return frame;
}

[[nodiscard]] InputFrame with_axes(bool forward, bool back, bool left, bool right) {
    InputFrame frame;
    frame.forward.down = forward;
    frame.back.down = back;
    frame.left.down = left;
    frame.right.down = right;
    return frame;
}

} // namespace

TEST(InputMath, NoInputProducesZeroWishDir) {
    const InputFrame frame;
    const Vec3 wish = wish_dir_from_input(frame, 0.0f);
    EXPECT_FLOAT_EQ(wish.x, 0.0f);
    EXPECT_FLOAT_EQ(wish.y, 0.0f);
    EXPECT_FLOAT_EQ(wish.z, 0.0f);
}

TEST(InputMath, ForwardFollowsYaw) {
    const InputFrame frame = with_forward();

    const Vec3 at_zero = wish_dir_from_input(frame, 0.0f);
    EXPECT_NEAR(at_zero.x, 1.0f, 1e-5f);
    EXPECT_NEAR(at_zero.y, 0.0f, 1e-5f);

    const Vec3 at_ninety = wish_dir_from_input(frame, 90.0f);
    EXPECT_NEAR(at_ninety.x, 0.0f, 1e-5f);
    EXPECT_NEAR(at_ninety.y, 1.0f, 1e-5f);

    const Vec3 at_one_eighty = wish_dir_from_input(frame, 180.0f);
    EXPECT_NEAR(at_one_eighty.x, -1.0f, 1e-5f);
    EXPECT_NEAR(at_one_eighty.y, 0.0f, 1e-5f);
}

TEST(InputMath, RightStrafeIsPerpendicular) {
    const InputFrame frame = with_axes(false, false, false, true);
    const Vec3 wish = wish_dir_from_input(frame, 0.0f);
    EXPECT_NEAR(wish.x, 0.0f, 1e-5f);
    EXPECT_NEAR(wish.y, -1.0f, 1e-5f);
}

TEST(InputMath, OppositeKeysCancel) {
    const InputFrame frame = with_axes(true, true, false, false);
    const Vec3 wish = wish_dir_from_input(frame, 37.0f);
    EXPECT_NEAR(wish.x, 0.0f, 1e-5f);
    EXPECT_NEAR(wish.y, 0.0f, 1e-5f);
}

TEST(InputMath, DiagonalIsNormalized) {
    const InputFrame frame = with_axes(true, false, false, true);
    const Vec3 wish = wish_dir_from_input(frame, 0.0f);
    EXPECT_NEAR(length_2d(wish), 1.0f, 1e-5f);
    EXPECT_NEAR(wish.x, std::sqrt(0.5f), 1e-5f);
    EXPECT_NEAR(wish.y, -std::sqrt(0.5f), 1e-5f);
}

TEST(MouseLook, MatchesCS2SensitivityLaw) {
    const LookDelta right = look_delta_from_mouse(100.0f, 0.0f, 2.5f);
    EXPECT_NEAR(right.yaw_degrees, -100.0f * 2.5f * 0.022f, 1e-5f);
    EXPECT_NEAR(right.pitch_degrees, 0.0f, 1e-5f);

    const LookDelta down = look_delta_from_mouse(0.0f, 100.0f, 2.5f);
    EXPECT_NEAR(down.yaw_degrees, 0.0f, 1e-5f);
    EXPECT_NEAR(down.pitch_degrees, -100.0f * 2.5f * 0.022f, 1e-5f);
}

TEST(MouseLook, SensitivityIsALinearCS2Multiplier) {
    const LookDelta a = look_delta_from_mouse(50.0f, 20.0f, 1.0f);
    const LookDelta b = look_delta_from_mouse(50.0f, 20.0f, 2.0f);
    EXPECT_NEAR(b.yaw_degrees, a.yaw_degrees * 2.0f, 1e-5f);
    EXPECT_NEAR(b.pitch_degrees, a.pitch_degrees * 2.0f, 1e-5f);
}
