#pragma once

#include "game/viewmodel/skeleton.h"

#include <string>
#include <string_view>

namespace ose::viewmodel {

enum class Team { ct, t };
enum class Grip { rifle_c_clamp, pistol_two_hand, knife_fist };

struct ViewmodelOffsets {
    // View space: +X right, +Y forward, +Z up. Classic defaults are a frozen contract.
    float x = 2.5f;
    float y = 0.0f;
    float z = -1.5f;
};

struct ViewmodelController {
    // Frozen contract defaults.
    float fov = 68.0f;
    ViewmodelOffsets offsets{};
    float rot_x = 0.0f;
    float rot_y = 0.0f;
    float rot_z = 0.0f;
    float scale = 1.0f;

    // Upper-body aim.
    float aim_pitch = 0.0f;
    float aim_twist = 0.0f;
    float lean = 0.0f;

    Team team = Team::ct;
    Grip grip = Grip::rifle_c_clamp;

    Skeleton skeleton = make_default_skeleton();

    void set_classic_preset();
    void set_team(Team new_team);
    [[nodiscard]] bool set_aim_pose(float pitch_degrees, float twist_degrees, float lean_degrees);
    void set_grip_for_weapon(std::string_view weapon_id);
};

} // namespace ose::viewmodel
