#pragma once

#include "engine/core/math.h"

#include <optional>
#include <string_view>

namespace ose {

// reference defaults: sensitivity is a multiplier over these factors.
constexpr float kDefaultMouseYaw = 0.022f;
constexpr float kDefaultMousePitch = 0.022f;
constexpr float kReferenceDefaultSensitivity = 2.5f;

enum class InputAction : int {
    forward = 0,
    back,
    left,
    right,
    jump,
    crouch,
    walk,
    fire,
    reload,
    use,
    buy,
    slot_primary,
    slot_secondary,
    slot_melee,
    scoreboard,
    console,
    training,
    slot_grenade,
    inspect,
    zoom,
    drop,         // G: drop the held weapon
    quick_switch, // Q: CS `lastinv`, back to the previous weapon
    chat,         // Enter: open the chat box (Tab inside it switches all/team)
    count,
};

[[nodiscard]] const char* input_action_name(InputAction action);
[[nodiscard]] const char* input_action_config_name(InputAction action);
[[nodiscard]] std::optional<InputAction> input_action_from_config_name(std::string_view name);

struct ButtonState {
    bool down = false;
    bool pressed = false;
    bool released = false;
};

// A single sampled input frame. Platform code fills this; simulation consumes it.
// It contains no platform headers so it can be tested headlessly.
struct InputFrame {
    double timestamp = 0.0;
    float mouse_dx = 0.0f;
    float mouse_dy = 0.0f;

    ButtonState forward;
    ButtonState back;
    ButtonState left;
    ButtonState right;
    ButtonState jump;
    ButtonState crouch;
    ButtonState walk;
    ButtonState fire;           // primary mouse button
    ButtonState reload;         // R
    ButtonState use;            // E (plant/defuse)
    ButtonState buy;            // B (toggle buy menu)
    ButtonState training;       // T (practice training panel)
    ButtonState slot_primary;   // 1
    ButtonState slot_secondary; // 2
    ButtonState slot_melee;     // 3
    ButtonState slot_grenade;   // 4 (press again to cycle)
    ButtonState inspect;        // F (look at weapon)
    ButtonState zoom;           // right mouse (scope)
    ButtonState drop;           // G (drop weapon)
    ButtonState quick_switch;   // Q (lastinv)
    ButtonState scoreboard;     // Tab
    ButtonState console;        // ~ / grave
    ButtonState chat;           // Enter (open chat)

    bool quit = false;

    [[nodiscard]] float move_axis_x() const {
        return (right.down ? 1.0f : 0.0f) - (left.down ? 1.0f : 0.0f);
    }

    [[nodiscard]] float move_axis_y() const {
        return (forward.down ? 1.0f : 0.0f) - (back.down ? 1.0f : 0.0f);
    }
};

// Console "+name"/"-name" button names (attack, attack2, forward, back, moveleft, moveright,
// jump, duck, walk, reload, use, inspect) -> the frame's button; nullptr when unknown.
[[nodiscard]] ButtonState* button_by_name(InputFrame& frame, std::string_view name);

// Converts held movement keys + yaw (degrees) into a world-space horizontal wish
// direction. Returns a zero vector when there is no movement input.
struct LookDelta {
    float yaw_degrees = 0.0f;
    float pitch_degrees = 0.0f;
};

// the reference game mouse look law: yaw -= dx * sensitivity * m_yaw and
// pitch -= dy * sensitivity * m_pitch (SDL Y counts increase downward).
[[nodiscard]] LookDelta look_delta_from_mouse(float mouse_dx, float mouse_dy, float sensitivity,
                                              float m_yaw = kDefaultMouseYaw,
                                              float m_pitch = kDefaultMousePitch);

// Converts held movement keys + yaw (degrees) into a world-space horizontal wish
// direction. Returns a zero vector when there is no movement input.
[[nodiscard]] Vec3 wish_dir_from_input(const InputFrame& frame, float yaw_degrees);

} // namespace ose
