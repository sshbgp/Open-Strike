#include "game/viewmodel/viewmodel_controller.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace ose::viewmodel {
namespace {

constexpr std::array<std::string_view, 10> kPistolIds{
    "cz75",    "deagle", "dual_berettas", "fiveseven", "glock",
    "glock17", "p2000",  "p250",          "r8",        "tec9",
};

constexpr std::array<std::string_view, 3> kKnifeIds{"butterfly", "m9_bayonet", "knife"};

} // namespace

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

void ViewmodelController::set_grip_for_weapon(std::string_view weapon_id) {
    if (std::find(kKnifeIds.begin(), kKnifeIds.end(), weapon_id) != kKnifeIds.end()) {
        grip = Grip::knife_fist;
    } else if (std::find(kPistolIds.begin(), kPistolIds.end(), weapon_id) != kPistolIds.end() ||
               weapon_id == "usp" || weapon_id == "usp_s") {
        grip = Grip::pistol_two_hand;
    } else {
        grip = Grip::rifle_c_clamp;
    }
}

} // namespace ose::viewmodel
