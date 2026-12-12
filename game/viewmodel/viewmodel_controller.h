#pragma once

#include "game/viewmodel/skeleton.h"

#include "engine/core/math.h"

#include <array>
#include <cmath>

namespace ose::viewmodel {

enum class Team { ct, t };

inline constexpr float kClassicViewmodelFov = 68.0f;
// Source units (~inches). The rig is already at the eye; this pulls the hold in so the
// hands sit closer, the way the reference viewmodel does.
inline constexpr float kViewmodelPullIn = 4.0f;

struct ViewmodelOffsets {
    // View space: +X right, +Y forward, +Z up. Classic defaults are a frozen contract.
    float x = 2.5f;
    float y = 0.0f;
    float z = -1.5f;
};

[[nodiscard]] inline float vertical_fov_from_4x3(float horizontal_degrees) {
    const float half = horizontal_degrees * (kPi / 360.0f);
    return 2.0f * std::atan(std::tan(half) * 0.75f) * (180.0f / kPi);
}
[[nodiscard]] Vec3 authored_viewmodel_position(const std::array<float, 3>& origin,
                                               ViewmodelOffsets offsets, bool mirrored = false);

struct ViewmodelController {
    // Frozen contract defaults.
    float fov = kClassicViewmodelFov;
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

    Skeleton skeleton = make_default_skeleton();

    void set_classic_preset();
    void set_team(Team new_team);
    [[nodiscard]] bool set_aim_pose(float pitch_degrees, float twist_degrees, float lean_degrees);
};

} // namespace ose::viewmodel
