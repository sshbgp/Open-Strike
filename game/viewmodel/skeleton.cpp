#include "game/viewmodel/skeleton.h"

#include <array>

namespace ose::viewmodel {
namespace {

constexpr std::size_t index(Bone bone) {
    return static_cast<std::size_t>(bone);
}

constexpr std::array<std::string_view, index(Bone::count)> kBoneNames{
    "pelvis",      "spine_01",    "spine_02",    "spine_03",    "neck_01",     "head",
    "clavicle_l",  "clavicle_r",  "upperarm_l",  "upperarm_r",  "lowerarm_l",  "lowerarm_r",
    "hand_l",      "hand_r",      "thigh_l",     "calf_l",      "foot_l",      "thigh_r",
    "calf_r",      "foot_r",      "thumb_01_l",  "thumb_02_l",  "thumb_03_l",  "index_01_l",
    "index_02_l",  "index_03_l",  "middle_01_l", "middle_02_l", "middle_03_l", "ring_01_l",
    "ring_02_l",   "ring_03_l",   "pinky_01_l",  "pinky_02_l",  "pinky_03_l",  "thumb_01_r",
    "thumb_02_r",  "thumb_03_r",  "index_01_r",  "index_02_r",  "index_03_r",  "middle_01_r",
    "middle_02_r", "middle_03_r", "ring_01_r",   "ring_02_r",   "ring_03_r",   "pinky_01_r",
    "pinky_02_r",  "pinky_03_r",
};

constexpr std::array<int, index(Bone::count)> kBoneParents{
    -1,
    static_cast<int>(Bone::pelvis),
    static_cast<int>(Bone::spine_01),
    static_cast<int>(Bone::spine_02),
    static_cast<int>(Bone::spine_03),
    static_cast<int>(Bone::neck_01),
    static_cast<int>(Bone::spine_03),
    static_cast<int>(Bone::spine_03),
    static_cast<int>(Bone::clavicle_l),
    static_cast<int>(Bone::clavicle_r),
    static_cast<int>(Bone::upperarm_l),
    static_cast<int>(Bone::upperarm_r),
    static_cast<int>(Bone::lowerarm_l),
    static_cast<int>(Bone::lowerarm_r),
    static_cast<int>(Bone::pelvis),
    static_cast<int>(Bone::thigh_l),
    static_cast<int>(Bone::calf_l),
    static_cast<int>(Bone::pelvis),
    static_cast<int>(Bone::thigh_r),
    static_cast<int>(Bone::calf_r),
    static_cast<int>(Bone::hand_l),
    static_cast<int>(Bone::thumb_01_l),
    static_cast<int>(Bone::thumb_02_l),
    static_cast<int>(Bone::hand_l),
    static_cast<int>(Bone::index_01_l),
    static_cast<int>(Bone::index_02_l),
    static_cast<int>(Bone::hand_l),
    static_cast<int>(Bone::middle_01_l),
    static_cast<int>(Bone::middle_02_l),
    static_cast<int>(Bone::hand_l),
    static_cast<int>(Bone::ring_01_l),
    static_cast<int>(Bone::ring_02_l),
    static_cast<int>(Bone::hand_l),
    static_cast<int>(Bone::pinky_01_l),
    static_cast<int>(Bone::pinky_02_l),
    static_cast<int>(Bone::hand_r),
    static_cast<int>(Bone::thumb_01_r),
    static_cast<int>(Bone::thumb_02_r),
    static_cast<int>(Bone::hand_r),
    static_cast<int>(Bone::index_01_r),
    static_cast<int>(Bone::index_02_r),
    static_cast<int>(Bone::hand_r),
    static_cast<int>(Bone::middle_01_r),
    static_cast<int>(Bone::middle_02_r),
    static_cast<int>(Bone::hand_r),
    static_cast<int>(Bone::ring_01_r),
    static_cast<int>(Bone::ring_02_r),
    static_cast<int>(Bone::hand_r),
    static_cast<int>(Bone::pinky_01_r),
    static_cast<int>(Bone::pinky_02_r),
};

static_assert(kBoneNames.size() == kBoneParents.size());

} // namespace

int Skeleton::find(std::string_view name) const {
    for (std::size_t i = 0; i < bones.size(); ++i) {
        if (bones[i].name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

Skeleton make_default_skeleton() {
    Skeleton s;
    s.bones.reserve(kBoneNames.size());
    for (std::size_t i = 0; i < kBoneNames.size(); ++i) {
        s.bones.push_back({std::string{kBoneNames[i]}, kBoneParents[i]});
    }
    return s;
}

} // namespace ose::viewmodel
