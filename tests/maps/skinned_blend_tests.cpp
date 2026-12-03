#include "game/maps/skinned_gltf.h"

#include <gtest/gtest.h>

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
