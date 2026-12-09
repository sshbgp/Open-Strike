#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace ose::viewmodel {

// UE-style bone names for the Open-Strike humanoid skeleton.
inline constexpr const char* kBonePelvis = "pelvis";
inline constexpr const char* kBoneSpine01 = "spine_01";
inline constexpr const char* kBoneSpine02 = "spine_02";
inline constexpr const char* kBoneSpine03 = "spine_03";
inline constexpr const char* kBoneNeck01 = "neck_01";
inline constexpr const char* kBoneHead = "head";
inline constexpr const char* kBoneClavicleL = "clavicle_l";
inline constexpr const char* kBoneClavicleR = "clavicle_r";
inline constexpr const char* kBoneUpperArmL = "upperarm_l";
inline constexpr const char* kBoneUpperArmR = "upperarm_r";
inline constexpr const char* kBoneLowerArmL = "lowerarm_l";
inline constexpr const char* kBoneLowerArmR = "lowerarm_r";
inline constexpr const char* kBoneHandL = "hand_l";
inline constexpr const char* kBoneHandR = "hand_r";

enum class Bone : std::size_t {
    pelvis = 0,
    spine_01,
    spine_02,
    spine_03,
    neck_01,
    head,
    clavicle_l,
    clavicle_r,
    upperarm_l,
    upperarm_r,
    lowerarm_l,
    lowerarm_r,
    hand_l,
    hand_r,
    thigh_l,
    calf_l,
    foot_l,
    thigh_r,
    calf_r,
    foot_r,
    thumb_01_l,
    thumb_02_l,
    thumb_03_l,
    index_01_l,
    index_02_l,
    index_03_l,
    middle_01_l,
    middle_02_l,
    middle_03_l,
    ring_01_l,
    ring_02_l,
    ring_03_l,
    pinky_01_l,
    pinky_02_l,
    pinky_03_l,
    thumb_01_r,
    thumb_02_r,
    thumb_03_r,
    index_01_r,
    index_02_r,
    index_03_r,
    middle_01_r,
    middle_02_r,
    middle_03_r,
    ring_01_r,
    ring_02_r,
    ring_03_r,
    pinky_01_r,
    pinky_02_r,
    pinky_03_r,
    count
};

struct SkeletonBone {
    std::string name;
    int parent = -1;
};

struct Skeleton {
    std::vector<SkeletonBone> bones;
    // Returns index of bone by name, -1 if absent.
    [[nodiscard]] int find(std::string_view name) const;
};

// Builds the canonical Open-Strike skeleton definition (names + parents). Finger chains use
// thumb/index/middle/ring/pinky_01..03_{l,r}; all parents precede their children.
[[nodiscard]] Skeleton make_default_skeleton();

} // namespace ose::viewmodel
