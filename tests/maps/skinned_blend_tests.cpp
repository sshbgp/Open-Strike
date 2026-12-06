#include "game/maps/skinned_gltf.h"
#include "game/maps/viewmodel_animator.h"

#include <gtest/gtest.h>

#include <utility>

namespace {

using namespace ose;
using namespace ose::maps;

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
}
