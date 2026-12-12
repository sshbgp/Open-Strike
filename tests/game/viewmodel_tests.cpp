#include "game/maps/skinned_gltf.h"
#include "game/viewmodel/skeleton.h"
#include "game/viewmodel/sleeves.h"
#include "game/viewmodel/viewmodel_controller.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace {

using ose::viewmodel::Bone;
using ose::viewmodel::Skeleton;

bool has_weighted_vertices(const ose::maps::SkinnedModel& model, int joint) {
    return std::any_of(
        model.vertices.begin(), model.vertices.end(), [&](const ose::maps::SkinVertex& vertex) {
            for (std::size_t influence = 0; influence < vertex.joints.size(); ++influence) {
                if (vertex.joints[influence] == static_cast<std::uint32_t>(joint) &&
                    vertex.weights[influence] > 0.0f) {
                    return true;
                }
            }
            return false;
        });
}

TEST(ViewmodelSkeleton, DefinesHumanoidAndFiveThreeJointFingerChains) {
    const Skeleton skeleton = ose::viewmodel::make_default_skeleton();
    ASSERT_EQ(skeleton.bones.size(), static_cast<std::size_t>(Bone::count));

    const auto parent_name = [&](std::string_view bone_name) -> std::string_view {
        const int bone = skeleton.find(bone_name);
        EXPECT_GE(bone, 0) << bone_name;
        if (bone < 0) {
            return {};
        }
        const int parent = skeleton.bones[static_cast<std::size_t>(bone)].parent;
        if (parent < 0) {
            return {};
        }
        return skeleton.bones[static_cast<std::size_t>(parent)].name;
    };

    EXPECT_EQ(parent_name("pelvis"), "");
    EXPECT_EQ(parent_name("spine_01"), "pelvis");
    EXPECT_EQ(parent_name("spine_02"), "spine_01");
    EXPECT_EQ(parent_name("spine_03"), "spine_02");
    EXPECT_EQ(parent_name("neck_01"), "spine_03");
    EXPECT_EQ(parent_name("head"), "neck_01");
    EXPECT_EQ(parent_name("clavicle_l"), "spine_03");
    EXPECT_EQ(parent_name("upperarm_r"), "clavicle_r");
    EXPECT_EQ(parent_name("lowerarm_l"), "upperarm_l");
    EXPECT_EQ(parent_name("hand_r"), "lowerarm_r");
    EXPECT_EQ(parent_name("thigh_l"), "pelvis");
    EXPECT_EQ(parent_name("foot_r"), "calf_r");

    constexpr std::array<std::string_view, 5> kFingers{"thumb", "index", "middle", "ring", "pinky"};
    constexpr std::array<std::string_view, 2> kSides{"l", "r"};
    for (const std::string_view side : kSides) {
        const std::string hand = "hand_" + std::string{side};
        for (const std::string_view finger : kFingers) {
            std::string expected_parent = hand;
            for (int joint = 1; joint <= 3; ++joint) {
                const std::string name =
                    std::string{finger} + "_0" + std::to_string(joint) + "_" + std::string{side};
                EXPECT_EQ(parent_name(name), expected_parent) << name;
                expected_parent = name;
            }
        }
    }
}

TEST(SkinnedGltf, CanonicalizesLegacyForearmNames) {
    EXPECT_EQ(ose::maps::canonical_skin_joint_name("forearm_l"), "lowerarm_l");
    EXPECT_EQ(ose::maps::canonical_skin_joint_name("forearm_r"), "lowerarm_r");
    EXPECT_EQ(ose::maps::canonical_skin_joint_name("lowerarm_l"), "lowerarm_l");
    EXPECT_EQ(ose::maps::canonical_skin_joint_name("forearm_twist_l"), "forearm_twist_l");
}

TEST(ViewmodelController, PullsTheHoldCloserThanTheAuthoredForward) {
    const ose::Vec3 placed =
        ose::viewmodel::authored_viewmodel_position({3.5f, 8.0f, -1.0f}, {});
    // Renderer looks down -Z, so a larger Z is closer to the eye.
    EXPECT_NEAR(placed.z, -(8.0f - ose::viewmodel::kViewmodelPullIn), 1.0e-4f);
    EXPECT_GT(placed.z, -8.0f);
}

TEST(ViewmodelController, KeepsClassicDefaults) {
    ose::viewmodel::ViewmodelController controller;
    EXPECT_FLOAT_EQ(controller.fov, 68.0f);
    EXPECT_FLOAT_EQ(controller.offsets.x, 2.5f);
    EXPECT_FLOAT_EQ(controller.offsets.y, 0.0f);
    EXPECT_FLOAT_EQ(controller.offsets.z, -1.5f);

    controller.fov = 60.0f;
    controller.offsets = {-1.0f, 0.5f, 1.0f};
    controller.set_classic_preset();
    EXPECT_FLOAT_EQ(controller.fov, 68.0f);
    EXPECT_FLOAT_EQ(controller.offsets.x, 2.5f);
    EXPECT_FLOAT_EQ(controller.offsets.y, 0.0f);
    EXPECT_FLOAT_EQ(controller.offsets.z, -1.5f);
}

TEST(ViewmodelController, ClampsAimPoseAndRejectsNonFiniteInput) {
    ose::viewmodel::ViewmodelController controller;
    ASSERT_TRUE(controller.set_aim_pose(120.0f, -120.0f, 30.0f));
    EXPECT_FLOAT_EQ(controller.aim_pitch, 89.0f);
    EXPECT_FLOAT_EQ(controller.aim_twist, -90.0f);
    EXPECT_FLOAT_EQ(controller.lean, 20.0f);

    EXPECT_FALSE(controller.set_aim_pose(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f));
    EXPECT_FLOAT_EQ(controller.aim_pitch, 89.0f);
    EXPECT_TRUE(std::isfinite(controller.aim_pitch));
}

TEST(ViewmodelSleeves, AppliesTeamColorsOnlyToSleeveWeightedVertices) {
    ose::maps::SkinnedModel source;
    source.joints.resize(4);
    source.joints[0].name = "upperarm_l";
    source.joints[1].name = "forearm_r";
    source.joints[2].name = "hand_l";
    source.joints[3].name = "weapon";

    const auto vertex = [](std::uint32_t first_joint, std::uint32_t second_joint = 0,
                           float first_weight = 1.0f, float second_weight = 0.0f) {
        ose::maps::SkinVertex result;
        result.vertex.color = {0.1f, 0.11f, 0.12f};
        result.joints = {first_joint, second_joint, 0, 0};
        result.weights = {first_weight, second_weight, 0.0f, 0.0f};
        return result;
    };
    source.vertices = {vertex(0), vertex(1), vertex(2), vertex(3), vertex(0, 2, 0.5f, 0.5f)};
    auto ct = source;
    auto t = source;

    ose::viewmodel::apply_sleeve_variant(ct, ose::viewmodel::Team::ct);
    ose::viewmodel::apply_sleeve_variant(t, ose::viewmodel::Team::t);

    EXPECT_NE(ct.vertices[0].vertex.color.x, t.vertices[0].vertex.color.x);
    EXPECT_NE(ct.vertices[1].vertex.color.y, t.vertices[1].vertex.color.y);
    for (const std::size_t index : {2u, 3u}) {
        EXPECT_FLOAT_EQ(ct.vertices[index].vertex.color.x, source.vertices[index].vertex.color.x);
        EXPECT_FLOAT_EQ(ct.vertices[index].vertex.color.y, source.vertices[index].vertex.color.y);
        EXPECT_FLOAT_EQ(ct.vertices[index].vertex.color.z, source.vertices[index].vertex.color.z);
        EXPECT_FLOAT_EQ(t.vertices[index].vertex.color.x, source.vertices[index].vertex.color.x);
        EXPECT_FLOAT_EQ(t.vertices[index].vertex.color.y, source.vertices[index].vertex.color.y);
        EXPECT_FLOAT_EQ(t.vertices[index].vertex.color.z, source.vertices[index].vertex.color.z);
    }
    EXPECT_NE(ct.vertices[4].vertex.color.x, source.vertices[4].vertex.color.x);
    EXPECT_NE(ct.vertices[4].vertex.color.x, ct.vertices[0].vertex.color.x);
}

TEST(ViewmodelSleeves, SelectsTeamSpecificSleeveGeometry) {
    ose::maps::SkinnedModel source;
    source.vertices.resize(9);
    source.indices = {0, 1, 2, 3, 4, 5, 6, 7, 8};
    for (std::size_t index = 3; index < 6; ++index) {
        source.vertices[index].team_variant = ose::maps::SkinVertex::TeamVariant::ct;
    }
    for (std::size_t index = 6; index < 9; ++index) {
        source.vertices[index].team_variant = ose::maps::SkinVertex::TeamVariant::t;
    }

    auto ct = source;
    auto t = source;
    ose::viewmodel::apply_sleeve_variant(ct, ose::viewmodel::Team::ct);
    ose::viewmodel::apply_sleeve_variant(t, ose::viewmodel::Team::t);

    EXPECT_EQ(ct.indices, (std::vector<std::uint32_t>{0, 1, 2, 3, 4, 5}));
    EXPECT_EQ(t.indices, (std::vector<std::uint32_t>{0, 1, 2, 6, 7, 8}));
}

TEST(ViewmodelAssets, AuthoredRigsHaveCanonicalWeightedArmsAndTeamSleeves) {
#ifdef OS_SOURCE_DIR
    const std::filesystem::path directory =
        std::filesystem::path{OS_SOURCE_DIR} / "assets/models/viewmodels";
    ASSERT_TRUE(std::filesystem::exists(directory));
    const std::filesystem::path materials =
        std::filesystem::path{OS_SOURCE_DIR} / "assets/materials";
    for (const std::string_view team : {"ct", "t"}) {
        const std::string texture = "viewmodel_sleeve_" + std::string{team};
        EXPECT_TRUE(std::filesystem::exists(materials / (texture + ".png")));
        EXPECT_TRUE(std::filesystem::exists(materials / (texture + "_normal.png")));
        EXPECT_TRUE(std::filesystem::exists(materials / (texture + "_orm.png")));
    }

    constexpr std::array<std::string_view, 5> kFingers{"thumb", "index", "middle", "ring", "pinky"};
    std::size_t rig_count = 0;
    for (const std::filesystem::directory_entry& entry :
         std::filesystem::directory_iterator{directory}) {
        if (entry.path().extension() != ".glb") {
            continue;
        }
        ++rig_count;
        ose::maps::SkinnedModel model;
        std::string error;
        ASSERT_TRUE(ose::maps::load_skinned_gltf(entry.path().string(), model, error))
            << entry.path() << ": " << error;
        ASSERT_FALSE(model.vertices.empty()) << entry.path();

        std::ifstream glb_file(entry.path(), std::ios::binary);
        ASSERT_TRUE(glb_file) << entry.path();
        const std::string glb_bytes{std::istreambuf_iterator<char>{glb_file}, {}};
        bool has_ct_sleeve = false;
        bool has_t_sleeve = false;
        for (const std::string_view team : {"ct", "t"}) {
            const std::string panel_material = "patch_viewmodel_sleeve_" + std::string{team};
            EXPECT_NE(glb_bytes.find(panel_material), std::string::npos)
                << entry.path() << " has no " << team << " sleeve reinforcement";
        }
        for (const ose::maps::SkinVertex& vertex : model.vertices) {
            has_ct_sleeve |= vertex.team_variant == ose::maps::SkinVertex::TeamVariant::ct;
            has_t_sleeve |= vertex.team_variant == ose::maps::SkinVertex::TeamVariant::t;
        }
        EXPECT_TRUE(has_ct_sleeve) << entry.path() << " has no CT sleeve mesh";
        EXPECT_TRUE(has_t_sleeve) << entry.path() << " has no T sleeve mesh";
        for (const std::string_view side : {"l", "r"}) {
            const std::string lowerarm_name = "lowerarm_" + std::string{side};
            const std::string legacy_name = "forearm_" + std::string{side};
            EXPECT_NE(glb_bytes.find("\"" + lowerarm_name + "\""), std::string::npos)
                << entry.path() << " has no canonical " << lowerarm_name << " joint";
            EXPECT_EQ(glb_bytes.find("\"" + legacy_name + "\""), std::string::npos)
                << entry.path() << " still exports legacy " << legacy_name;

            for (const std::string_view limb : {"upperarm", "lowerarm", "hand"}) {
                const std::string name = std::string{limb} + "_" + std::string{side};
                const int joint = ose::maps::find_joint(model, name);
                ASSERT_GE(joint, 0) << entry.path() << " missing " << name;
                EXPECT_TRUE(has_weighted_vertices(model, joint))
                    << entry.path() << " has no vertices weighted to " << name;
            }
            for (const std::string_view finger : kFingers) {
                for (int segment = 1; segment <= 3; ++segment) {
                    const std::string name = std::string{finger} + "_0" + std::to_string(segment) +
                                             "_" + std::string{side};
                    const int joint = ose::maps::find_joint(model, name);
                    ASSERT_GE(joint, 0) << entry.path() << " missing " << name;
                    EXPECT_TRUE(has_weighted_vertices(model, joint))
                        << entry.path() << " has no vertices weighted to " << name;
                }
            }
        }
    }
    EXPECT_GT(rig_count, 0u);
#endif
}

TEST(CharacterAssets, ExportsCanonicalThreeJointFingerChains) {
#ifdef OS_SOURCE_DIR
    const std::filesystem::path path =
        std::filesystem::path{OS_SOURCE_DIR} / "assets/models/characters/default.glb";
    ASSERT_TRUE(std::filesystem::exists(path));

    ose::maps::SkinnedModel model;
    std::string error;
    ASSERT_TRUE(ose::maps::load_skinned_gltf(path.string(), model, error)) << error;
    for (const std::string_view side : {"l", "r"}) {
        const std::string hand = "hand_" + std::string{side};
        for (const std::string_view finger : {"thumb", "index", "middle", "ring", "pinky"}) {
            int parent = ose::maps::find_joint(model, hand);
            ASSERT_GE(parent, 0) << hand;
            for (int segment = 1; segment <= 3; ++segment) {
                const std::string name =
                    std::string{finger} + "_0" + std::to_string(segment) + "_" + std::string{side};
                const int joint = ose::maps::find_joint(model, name);
                ASSERT_GE(joint, 0) << "missing " << name;
                EXPECT_EQ(model.joints[static_cast<std::size_t>(joint)].parent, parent)
                    << name << " has the wrong parent";
                EXPECT_TRUE(has_weighted_vertices(model, joint))
                    << name << " has no weighted character geometry";
                parent = joint;
            }
        }
    }
#endif
}

} // namespace
