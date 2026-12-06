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
