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

TEST(MouseLook, MatchesReferenceSensitivityLaw) {
    const LookDelta right = look_delta_from_mouse(100.0f, 0.0f, 2.5f);
    EXPECT_NEAR(right.yaw_degrees, -100.0f * 2.5f * 0.022f, 1e-5f);
    EXPECT_NEAR(right.pitch_degrees, 0.0f, 1e-5f);

    const LookDelta down = look_delta_from_mouse(0.0f, 100.0f, 2.5f);
    EXPECT_NEAR(down.yaw_degrees, 0.0f, 1e-5f);
    EXPECT_NEAR(down.pitch_degrees, -100.0f * 2.5f * 0.022f, 1e-5f);
}

TEST(MouseLook, SensitivityIsALinearReferenceMultiplier) {
    const LookDelta a = look_delta_from_mouse(50.0f, 20.0f, 1.0f);
    const LookDelta b = look_delta_from_mouse(50.0f, 20.0f, 2.0f);
    EXPECT_NEAR(b.yaw_degrees, a.yaw_degrees * 2.0f, 1e-5f);
    EXPECT_NEAR(b.pitch_degrees, a.pitch_degrees * 2.0f, 1e-5f);
}

TEST(InputBindings, SourceStyleActionNamesRoundTrip) {
    for (int i = 0; i < static_cast<int>(InputAction::count); ++i) {
        const auto action = static_cast<InputAction>(i);
        const char* config_name = input_action_config_name(action);
        ASSERT_NE(config_name, nullptr);
        ASSERT_NE(std::string_view{config_name}.size(), 0u);
        const std::optional<InputAction> parsed = input_action_from_config_name(config_name);
        ASSERT_TRUE(parsed.has_value());
        EXPECT_EQ(*parsed, action);
    }
}

TEST(InputBindings, AcceptsCanonicalAndAliasNames) {
    EXPECT_EQ(input_action_from_config_name("+forward"), InputAction::forward);
    EXPECT_EQ(input_action_from_config_name("moveleft"), InputAction::left);
    EXPECT_EQ(input_action_from_config_name("+moveright"), InputAction::right);
    EXPECT_EQ(input_action_from_config_name("+duck"), InputAction::crouch);
    EXPECT_EQ(input_action_from_config_name("+speed"), InputAction::walk);
    EXPECT_EQ(input_action_from_config_name("+attack"), InputAction::fire);
    EXPECT_EQ(input_action_from_config_name("toggleconsole"), InputAction::console);
    EXPECT_FALSE(input_action_from_config_name("+noclip").has_value());
}

TEST(InputMath, ButtonByNameMapsConsoleNames) {
    ose::InputFrame frame;
    EXPECT_EQ(ose::button_by_name(frame, "attack"), &frame.fire);
    EXPECT_EQ(ose::button_by_name(frame, "duck"), &frame.crouch);
    EXPECT_EQ(ose::button_by_name(frame, "nope"), nullptr);
}
