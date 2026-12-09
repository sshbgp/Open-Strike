#include "game/viewmodel/viewmodel_controller.h"

#include <algorithm>
#include <cmath>

namespace ose::viewmodel {

void ViewmodelController::set_classic_preset() {
    fov = 68.0f;
    offsets = {2.5f, 0.0f, -1.5f};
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
