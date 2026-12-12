#include "engine/renderer/video_quality.h"

#include <gtest/gtest.h>

namespace {

using namespace ose;

TEST(VideoQuality, PresetsPickRealRendererValues) {
    EXPECT_EQ(msaa_sample_count(kVideoPresets[0].anti_aliasing), 1);
    EXPECT_EQ(msaa_sample_count(kVideoPresets[3].anti_aliasing), 8);
    EXPECT_FLOAT_EQ(fsr_render_scale(0), 1.0f);
    EXPECT_NEAR(fsr_render_scale(4), 0.5f, 0.0001f);
    EXPECT_NEAR(fsr_render_scale(1), 1.0f / 1.3f, 0.0001f);
    EXPECT_FLOAT_EQ(model_lod_bias(0), 1.0f);
    EXPECT_FLOAT_EQ(model_lod_bias(2), -0.25f);
    EXPECT_FLOAT_EQ(ambient_occlusion_strength(0), 0.0f);
    EXPECT_FLOAT_EQ(ambient_occlusion_strength(2), 1.0f);
    EXPECT_EQ(frame_latency(0), 3);
    EXPECT_EQ(frame_latency(1), 1);
    EXPECT_EQ(frame_latency(2), 1);
    EXPECT_EQ(gpu_thread_priority(1), 0);
    EXPECT_EQ(gpu_thread_priority(2), 7);
}

TEST(VideoQuality, AChangedRowBecomesCustom) {
    VideoQuality quality = kVideoPresets[static_cast<int>(VideoPreset::high)];
    EXPECT_EQ(matching_video_preset(quality), VideoPreset::high);
    quality.fsr = 2;
    EXPECT_EQ(matching_video_preset(quality), VideoPreset::custom);
    EXPECT_EQ(matching_video_preset(kVideoPresets[0]), VideoPreset::low);
}

} // namespace

TEST(VideoQuality, MenuRespectsLowerGameCapAndLimitsUnlimitedProfiles) {
    EXPECT_FLOAT_EQ(ose::menu_frame_limit(0, 0), 60);
    EXPECT_FLOAT_EQ(ose::menu_frame_limit(30, 60), 30);
    EXPECT_FLOAT_EQ(ose::menu_frame_limit(144, 90), 90);
    EXPECT_FLOAT_EQ(ose::menu_frame_limit(0, 1000), 240);
}

TEST(VideoQuality, LobbyOnlyReducesBackgroundCost) {
    const auto game = ose::kVideoPresets[3];
    const auto lobby = ose::lobby_quality(game);
    EXPECT_EQ(ose::msaa_sample_count(lobby.anti_aliasing), 1);
    EXPECT_EQ(lobby.fsr, 2);
    EXPECT_EQ(lobby.parallax, 0);
    EXPECT_EQ(lobby.ambient_occlusion, 0);
    EXPECT_EQ(lobby.shadow_quality, game.shadow_quality);
    EXPECT_EQ(ose::lobby_quality(ose::kVideoPresets[0]).fsr, 4);
    EXPECT_EQ(game.anti_aliasing, 3);
}
