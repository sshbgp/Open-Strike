#include "engine/input/input.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace ose {
namespace {

[[nodiscard]] std::string lower_copy(std::string_view text) {
    std::string result{text};
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}

} // namespace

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

const char* input_action_config_name(InputAction action) {
    switch (action) {
    case InputAction::forward:
        return "+forward";
    case InputAction::back:
        return "+back";
    case InputAction::left:
        return "+moveleft";
    case InputAction::right:
        return "+moveright";
    case InputAction::jump:
        return "+jump";
    case InputAction::crouch:
        return "+duck";
    case InputAction::walk:
        return "+speed";
    case InputAction::fire:
        return "+attack";
    case InputAction::reload:
        return "+reload";
    case InputAction::use:
        return "+use";
    case InputAction::buy:
        return "+buy";
    case InputAction::buy_rifle:
        return "+buy_rifle";
    case InputAction::buy_armor:
        return "+buy_armor";
    case InputAction::scoreboard:
        return "+scoreboard";
    case InputAction::console:
        return "toggleconsole";
    case InputAction::count:
        break;
    }
    return "";
}

std::optional<InputAction> input_action_from_config_name(std::string_view name) {
    const std::string key = lower_copy(name);
    if (key == "forward" || key == "+forward") {
        return InputAction::forward;
    }
    if (key == "back" || key == "+back") {
        return InputAction::back;
    }
    if (key == "left" || key == "moveleft" || key == "+left" || key == "+moveleft") {
        return InputAction::left;
    }
    if (key == "right" || key == "moveright" || key == "+right" || key == "+moveright") {
        return InputAction::right;
    }
    if (key == "jump" || key == "+jump") {
        return InputAction::jump;
    }
    if (key == "crouch" || key == "duck" || key == "+crouch" || key == "+duck") {
        return InputAction::crouch;
    }
    if (key == "walk" || key == "speed" || key == "+walk" || key == "+speed") {
        return InputAction::walk;
    }
    if (key == "fire" || key == "attack" || key == "+fire" || key == "+attack") {
        return InputAction::fire;
    }
    if (key == "reload" || key == "+reload") {
        return InputAction::reload;
    }
    if (key == "use" || key == "+use") {
        return InputAction::use;
    }
    if (key == "buy" || key == "buymenu" || key == "+buy") {
        return InputAction::buy;
    }
    if (key == "buy_rifle" || key == "buyrifle" || key == "+buy_rifle") {
        return InputAction::buy_rifle;
    }
    if (key == "buy_armor" || key == "buyarmor" || key == "+buy_armor") {
        return InputAction::buy_armor;
    }
    if (key == "scoreboard" || key == "+scoreboard") {
        return InputAction::scoreboard;
    }
    if (key == "console" || key == "toggleconsole" || key == "+console") {
        return InputAction::console;
    }
    return std::nullopt;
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
