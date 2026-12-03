#include "engine/input/input.h"

#include <cmath>

namespace ose {

const char* input_action_name(InputAction action) {
    switch (action) {
    case InputAction::forward:
        return "Move forward";
    case InputAction::back:
        return "Move back";
    case InputAction::left:
        return "Move left";
    case InputAction::right:
        return "Move right";
    case InputAction::jump:
        return "Jump";
    case InputAction::crouch:
        return "Crouch";
    case InputAction::walk:
        return "Walk";
    case InputAction::fire:
        return "Fire";
    case InputAction::reload:
        return "Reload";
    case InputAction::use:
        return "Use";
    case InputAction::buy:
        return "Buy menu";
    case InputAction::buy_rifle:
        return "Buy rifle";
    case InputAction::buy_armor:
        return "Buy armour";
    case InputAction::scoreboard:
        return "Scoreboard";
    case InputAction::console:
        return "Console";
    case InputAction::count:
        break;
    }
    return "Unknown";
}

LookDelta look_delta_from_mouse(float mouse_dx, float mouse_dy, float sensitivity, float m_yaw,
                                float m_pitch) {
    return {-mouse_dx * sensitivity * m_yaw, -mouse_dy * sensitivity * m_pitch};
}

Vec3 wish_dir_from_input(const InputFrame& frame, float yaw_degrees) {
    const float axis_x = frame.move_axis_x();
    const float axis_y = frame.move_axis_y();
    if (axis_x == 0.0f && axis_y == 0.0f) {
        return {};
    }

    const float yaw = yaw_degrees * (kPi / 180.0f);
    const Vec3 forward{std::cos(yaw), std::sin(yaw), 0.0f};
    // Right-handed, Z-up: right = forward x up.
    const Vec3 right{forward.y, -forward.x, 0.0f};

    const Vec3 wish = forward * axis_y + right * axis_x;
    return normalized_2d(wish);
}

} // namespace ose
