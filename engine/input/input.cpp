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
    case InputAction::training:
        return "Training panel";
    case InputAction::slot_primary:
        return "Primary weapon";
    case InputAction::slot_secondary:
        return "Secondary weapon";
    case InputAction::slot_melee:
        return "Knife";
    case InputAction::slot_grenade:
        return "Grenade";
    case InputAction::inspect:
        return "Inspect Weapon";
    case InputAction::zoom:
        return "Zoom / Scope";
    case InputAction::drop:
        return "Drop Weapon";
    case InputAction::quick_switch:
        return "Last Weapon";
    case InputAction::scoreboard:
        return "Scoreboard";
    case InputAction::console:
        return "Console";
    case InputAction::chat:
        return "Chat";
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
    case InputAction::training:
        return "+training";
    case InputAction::slot_primary:
        return "slot1";
    case InputAction::slot_secondary:
        return "slot2";
    case InputAction::slot_melee:
        return "slot3";
    case InputAction::slot_grenade:
        return "slot4";
    case InputAction::inspect:
        return "+lookatweapon";
    case InputAction::zoom:
        return "+attack2";
    case InputAction::drop:
        return "drop";
    case InputAction::quick_switch:
        return "lastinv";
    case InputAction::scoreboard:
        return "+scoreboard";
    case InputAction::console:
        return "toggleconsole";
    case InputAction::chat:
        return "messagemode";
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
    if (key == "+training" || key == "training" || key == "aim_menu") {
        return InputAction::training;
    }
    if (key == "buy" || key == "buymenu" || key == "+buy") {
        return InputAction::buy;
    }
    // Legacy "+buy_rifle"/"+buy_armor" binds map onto the slot keys they occupied.
    if (key == "slot1" || key == "buy_rifle" || key == "buyrifle" || key == "+buy_rifle") {
        return InputAction::slot_primary;
    }
    if (key == "slot2" || key == "buy_armor" || key == "buyarmor" || key == "+buy_armor") {
        return InputAction::slot_secondary;
    }
    if (key == "slot3") {
        return InputAction::slot_melee;
    }
    if (key == "slot4") {
        return InputAction::slot_grenade;
    }
    if (key == "attack2" || key == "+attack2") {
        return InputAction::zoom;
    }
    if (key == "lastinv") {
        return InputAction::quick_switch;
    }
    if (key == "drop" || key == "+drop") {
        return InputAction::drop;
    }
    if (key == "lookatweapon" || key == "+lookatweapon") {
        return InputAction::inspect;
    }
    if (key == "scoreboard" || key == "+scoreboard") {
        return InputAction::scoreboard;
    }
    if (key == "console" || key == "toggleconsole" || key == "+console") {
        return InputAction::console;
    }
    if (key == "messagemode" || key == "chat" || key == "+chat") {
        return InputAction::chat;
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

ButtonState* button_by_name(InputFrame& frame, std::string_view name) {
    if (name == "attack")
        return &frame.fire;
    if (name == "attack2")
        return &frame.zoom;
    if (name == "forward")
        return &frame.forward;
    if (name == "back")
        return &frame.back;
    if (name == "moveleft")
        return &frame.left;
    if (name == "moveright")
        return &frame.right;
    if (name == "jump")
        return &frame.jump;
    if (name == "duck")
        return &frame.crouch;
    if (name == "walk")
        return &frame.walk;
    if (name == "reload")
        return &frame.reload;
    if (name == "use")
        return &frame.use;
    if (name == "inspect")
        return &frame.inspect;
    if (name == "drop")
        return &frame.drop;
    return nullptr;
}

} // namespace ose
