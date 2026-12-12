#include "game/maps/skinned_gltf.h"
#include "game/maps/viewmodel_animator.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <utility>

namespace {

using namespace ose;
using namespace ose::maps;

class SkinImportTest : public testing::Test {
  protected:
    void SetUp() override {
        const auto* test = testing::UnitTest::GetInstance()->current_test_info();
        dir_ = std::filesystem::temp_directory_path() /
               ("openstrike_skin_import_" + std::string{test->name()});
        std::filesystem::create_directories(dir_);
    }

    void TearDown() override {
        std::error_code ignored;
        std::filesystem::remove_all(dir_, ignored);
    }

    bool load(SkinnedModel& model, std::string& error, std::uint8_t joint = 0,
              float weight = 0.5f) {
        const std::array<float, 9> positions{1, 0, 0, 2, 0, 0, 1, 1, 0};
        const std::array<std::uint8_t, 12> joints{joint, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        const std::array<float, 12> weights{weight, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
        const std::array<float, 16> inverse_bind{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -2, -3, -4, 1};
        {
            std::ofstream bin(dir_ / "skin.bin", std::ios::binary);
            bin.write(reinterpret_cast<const char*>(positions.data()), sizeof(positions));
            bin.write(reinterpret_cast<const char*>(joints.data()), sizeof(joints));
            bin.write(reinterpret_cast<const char*>(weights.data()), sizeof(weights));
            bin.write(reinterpret_cast<const char*>(inverse_bind.data()), sizeof(inverse_bind));
        }
        const auto path = dir_ / "skin.gltf";
        {
            std::ofstream gltf(path);
            gltf << R"({
  "asset": {"version": "2.0"},
  "scene": 0,
  "scenes": [{"nodes": [0, 3]}],
  "nodes": [
    {"translation": [2, 0, 0], "children": [1]},
    {"translation": [0, 3, 0], "children": [2]},
    {"name": "joint", "matrix": [1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,4,1]},
    {"translation": [100, 0, 0], "mesh": 0, "skin": 0}
  ],
  "skins": [{"joints": [2], "inverseBindMatrices": 3}],
  "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "JOINTS_0": 1, "WEIGHTS_0": 2}}]}],
  "buffers": [{"uri": "skin.bin", "byteLength": 160}],
  "bufferViews": [
    {"buffer": 0, "byteOffset": 0, "byteLength": 36},
    {"buffer": 0, "byteOffset": 36, "byteLength": 12},
    {"buffer": 0, "byteOffset": 48, "byteLength": 48},
    {"buffer": 0, "byteOffset": 96, "byteLength": 64}
  ],
  "accessors": [
    {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3",
     "min": [1,0,0], "max": [2,1,0]},
    {"bufferView": 1, "componentType": 5121, "count": 3, "type": "VEC4"},
    {"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC4"},
    {"bufferView": 3, "componentType": 5126, "count": 1, "type": "MAT4"}
  ]
})";
        }
        return load_skinned_gltf(path.string(), model, error);
    }

    std::filesystem::path dir_;
};

TEST_F(SkinImportTest, PreservesJointAncestorsAndIgnoresMeshNodeTransform) {
    SkinnedModel model;
    std::string error;
    ASSERT_TRUE(load(model, error)) << error;
    const auto world = sample_bone_world_matrices(model, -1, 0.0f);
    ASSERT_EQ(world.size(), 1u);
    EXPECT_FLOAT_EQ(world[0][12], 2.0f);
    EXPECT_FLOAT_EQ(world[0][13], -4.0f);
    EXPECT_FLOAT_EQ(world[0][14], 3.0f);
    GeometryMesh mesh;
    sample_skinned_model(model, -1, 0.0f, mesh);
    ASSERT_EQ(mesh.vertices.size(), 3u);
    EXPECT_FLOAT_EQ(mesh.vertices[0].position.x, 1.0f);
    EXPECT_FLOAT_EQ(mesh.vertices[0].position.y, 0.0f);
    EXPECT_FLOAT_EQ(mesh.vertices[0].position.z, 0.0f);
    EXPECT_FLOAT_EQ(mesh.vertices[2].position.z, 1.0f);
    EXPECT_FLOAT_EQ(model.vertices[0].weights[0], 1.0f);
}

TEST_F(SkinImportTest, RejectsInvalidInfluencesAndPreservesPreviousModel) {
    SkinnedModel model;
    std::string error;
    ASSERT_TRUE(load(model, error)) << error;
    EXPECT_FALSE(load(model, error, 1));
    EXPECT_FALSE(load(model, error, 0, 0.0f));
    EXPECT_FALSE(load(model, error, 0, -0.5f));
    ASSERT_EQ(model.vertices.size(), 3u);
    EXPECT_FLOAT_EQ(model.vertices[0].weights[0], 1.0f);
}

TEST_F(SkinImportTest, OneShotHoldsLastPoseAndSocketWhileLoopWraps) {
    SkinnedModel model;
    std::string error;
    ASSERT_TRUE(load(model, error)) << error;
    AnimationChannel translation;
    translation.joint = 0;
    translation.times = {0.0f, 1.0f};
    translation.values = {{0.0f, 0.0f, 4.0f, 0.0f}, {0.0f, 0.0f, 6.0f, 0.0f}};
    model.joints[0].bind_matrix.reset();
    model.joints[0].bind_translation = {0.0f, 0.0f, 4.0f};
    model.clips.push_back({"lower", 1.0f, {translation}});

    for (float time : {1.0f, 1.25f}) {
        EXPECT_FLOAT_EQ(sample_skin_palette(model, 0, time, ClipPlayback::clamp)[0][13], -2.0f);
        EXPECT_FLOAT_EQ(sample_bone_world_matrices(model, 0, time, ClipPlayback::clamp)[0][13],
                        -6.0f);
    }
    EXPECT_FLOAT_EQ(sample_skin_palette(model, 0, 1.0f)[0][13], 0.0f);
    EXPECT_FLOAT_EQ(sample_skin_palette(model, 0, 1.25f)[0][13], -0.5f);
}

TEST(SkinnedBlend, CrossfadesTranslation) {
    SkinnedModel model;
    SkinVertex vertex;
    vertex.vertex.position = {0.0f, 0.0f, 0.0f};
    vertex.weights = {1.0f, 0.0f, 0.0f, 0.0f};
    model.vertices.push_back(vertex);

    SkinJoint joint;
    joint.inverse_bind = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
                          0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    model.joints.push_back(joint);

    AnimationClip a;
    a.duration = 1.0f;
    AnimationChannel channel_a;
    channel_a.joint = 0;
    channel_a.path = AnimationPath::translation;
    channel_a.times = {0.0f};
    channel_a.values = {{0.0f, 0.0f, 0.0f, 0.0f}};
    a.channels.push_back(channel_a);
    model.clips.push_back(a);

    AnimationClip b = a;
    b.channels[0].values = {{10.0f, 0.0f, 0.0f, 0.0f}};
    model.clips.push_back(b);

    GeometryMesh blended;
    sample_skinned_model_blend(model, 0, 0.0f, 1, 0.0f, 0.5f, blended);
    ASSERT_EQ(blended.vertices.size(), 1u);
    EXPECT_NEAR(blended.vertices[0].position.x, 5.0f, 0.001f);
}

} // namespace

namespace {
ose::maps::SkinnedModel viewmodel_with_clips() {
    ose::maps::SkinnedModel model;
    for (const auto& [name, duration] :
         {std::pair{"idle", 2.0f}, {"draw", 0.5f}, {"fire", 0.1f}, {"reload", 2.0f}}) {
        ose::maps::AnimationClip clip;
        clip.name = name;
        clip.duration = duration;
        model.clips.push_back(clip);
    }
    return model;
}
} // namespace

TEST(ViewmodelAnimator, PlaysOneShotsThenReturnsToIdle) {
    using ose::maps::ViewmodelAction;
    const auto model = viewmodel_with_clips();
    const auto clips = ose::maps::find_viewmodel_clips(model);
    EXPECT_EQ(clips[ViewmodelAction::fire], 2);
    EXPECT_EQ(clips[ViewmodelAction::inspect], -1);

    ose::maps::ViewmodelAnimator animator{0.05f};
    animator.update(0.0f, clips, model);
    EXPECT_EQ(animator.action(), ViewmodelAction::idle);

    animator.play(ViewmodelAction::fire, clips, model);
    EXPECT_EQ(animator.clip(), 2);
    EXPECT_FLOAT_EQ(animator.blend(), 0.0f); // crossfades from idle
    animator.update(0.06f, clips, model);
    EXPECT_FLOAT_EQ(animator.blend(), 1.0f);
    animator.update(0.06f, clips, model);
    EXPECT_EQ(animator.action(), ViewmodelAction::idle);

    // Missing clips are ignored; reload_empty falls back to reload.
    animator.play(ViewmodelAction::inspect, clips, model);
    EXPECT_EQ(animator.action(), ViewmodelAction::idle);
    animator.play(ViewmodelAction::reload_empty, clips, model, 4.0f);
    EXPECT_EQ(animator.clip(), 3);
    // Stretched to the 4 s gameplay reload: still reloading after 3 s, idle after 4 s.
    animator.update(3.0f, clips, model);
    EXPECT_EQ(animator.action(), ViewmodelAction::reload_empty);
    animator.update(1.01f, clips, model);
    EXPECT_EQ(animator.action(), ViewmodelAction::idle);
    EXPECT_EQ(animator.previous_playback(), ose::maps::ClipPlayback::clamp);
    EXPECT_FLOAT_EQ(animator.previous_time(), 2.0f);
    animator.update(0.02f, clips, model);
    EXPECT_FLOAT_EQ(animator.previous_time(), 2.01f);
}

#ifdef OS_SOURCE_DIR
TEST(ViewmodelGrip, AnimatedHandsFollowTargetsAcrossTheRoster) {
    using namespace ose::maps;
    const auto dir = std::filesystem::path{OS_SOURCE_DIR} / "assets/models/viewmodels";
    std::size_t checked = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.path().extension() != ".glb")
            continue;
        SCOPED_TRACE(entry.path().filename().string());
        SkinnedModel model;
        std::string error;
        ASSERT_TRUE(load_skinned_gltf(entry.path().string(), model, error)) << error;
        configure_viewmodel_grips(model);
        for (const auto& grip : model.grips)
            ASSERT_GE(grip.hand, 0);
        for (std::size_t clip = 0; clip < model.clips.size(); ++clip) {
            for (float fraction : {0.0f, 0.25f, 0.5f, 0.75f}) {
                const auto palette = sample_skin_palette(model, static_cast<int>(clip),
                                                         model.clips[clip].duration * fraction);
                for (const auto& grip : model.grips)
                    for (int col = 0; col < 3; ++col)
                        for (int row = 0; row < 3; ++row)
                            ASSERT_NEAR(palette[grip.hand][4 * col + row],
                                        palette[grip.target][4 * col + row], 0.001f);
            }
        }
        ++checked;
    }
    EXPECT_GT(checked, 0u);
}
#endif
