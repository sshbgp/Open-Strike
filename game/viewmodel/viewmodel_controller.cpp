#include "game/viewmodel/viewmodel_controller.h"

#include <algorithm>
#include <cmath>

namespace ose::viewmodel {

Vec3 authored_viewmodel_position(const std::array<float, 3>& origin, ViewmodelOffsets offsets,
                                 bool mirrored) {
    const ViewmodelOffsets classic;
    const float x = origin[0] + (offsets.x - classic.x);
    const float y = origin[1] + offsets.y - kViewmodelPullIn;
    const float z = origin[2] + (offsets.z - classic.z);
    return {mirrored ? -x : x, z, -y};
}

void ViewmodelController::set_classic_preset() {
    fov = kClassicViewmodelFov;
    offsets = {};
    rot_x = rot_y = rot_z = 0.0f;
    scale = 1.0f;
}

void ViewmodelController::set_team(Team new_team) {
    team = new_team;
}

bool ViewmodelController::set_aim_pose(float pitch_degrees, float twist_degrees,
                                       float lean_degrees) {
    if (!std::isfinite(pitch_degrees) || !std::isfinite(twist_degrees) ||
        !std::isfinite(lean_degrees)) {
        return false;
    }
    aim_pitch = std::clamp(pitch_degrees, -89.0f, 89.0f);
    aim_twist = std::clamp(twist_degrees, -90.0f, 90.0f);
    lean = std::clamp(lean_degrees, -20.0f, 20.0f);
    return true;
}

} // namespace ose::viewmodel
