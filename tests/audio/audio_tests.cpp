#include "engine/audio/sound_synth.h"
#include "engine/audio/spatial.h"

#include <gtest/gtest.h>

#include <cmath>

namespace {

struct V {
    float x, y, z;
};

TEST(Spatial, PansTowardTheSourceSide) {
    const V listener{0, 0, 0};
    const V right{1, 0, 0};
    EXPECT_GT(ose::audio::spatialize(listener, right, V{500, 0, 0}, 100, 3000).pan, 0.5f);
    EXPECT_LT(ose::audio::spatialize(listener, right, V{-500, 0, 0}, 100, 3000).pan, -0.5f);
    EXPECT_NEAR(ose::audio::spatialize(listener, right, V{0, 500, 0}, 100, 3000).pan, 0.0f, 1e-4f);
}

TEST(Spatial, FadesWithDistanceAndSilencesPastMax) {
    const V listener{0, 0, 0};
    const V right{1, 0, 0};
    const float near = ose::audio::spatialize(listener, right, V{0, 50, 0}, 100, 3000).gain;
    const float mid = ose::audio::spatialize(listener, right, V{0, 1000, 0}, 100, 3000).gain;
    const float far = ose::audio::spatialize(listener, right, V{0, 3500, 0}, 100, 3000).gain;
    EXPECT_FLOAT_EQ(near, 1.0f);
    EXPECT_LT(mid, near);
    EXPECT_GT(mid, 0.0f);
    EXPECT_EQ(far, 0.0f);
}

TEST(SoundSynth, WeaponShotsDifferById) {
    const std::vector<float> ak = ose::audio::synthesize_weapon_shot("galil");
    const std::vector<float> rifle = ose::audio::synthesize_weapon_shot("rifle");
    const std::vector<float> again = ose::audio::synthesize_weapon_shot("galil");
    ASSERT_FALSE(ak.empty());
    ASSERT_EQ(ak.size(), again.size());
    EXPECT_EQ(ak, again);
    EXPECT_NE(ak, rifle);
}

TEST(SoundSynth, ProducesBoundedNonSilentClips) {
    const auto clips = ose::audio::synthesize_default_sounds();
    EXPECT_GE(clips.size(), 15u);
    for (const auto& clip : clips) {
        ASSERT_FALSE(clip.samples.empty()) << clip.name;
        float peak = 0.0f;
        for (float s : clip.samples) {
            ASSERT_TRUE(std::isfinite(s)) << clip.name;
            peak = std::max(peak, std::abs(s));
        }
        EXPECT_GT(peak, 0.05f) << clip.name;
        EXPECT_LE(peak, 1.0f) << clip.name;
    }
}

} // namespace

// Far and behind sounds are filtered darker (distance and front/back cues).
TEST(Spatial, DistanceAndBehindDarkenSounds) {
    struct V {
        float x, y, z;
    };
    const V listener{0, 0, 0};
    const V right{1, 0, 0}; // forward is +Y
    const float near = ose::audio::spatialize(listener, right, V{0, 200, 0}, 100, 3000).lowpass_hz;
    const float far = ose::audio::spatialize(listener, right, V{0, 2500, 0}, 100, 3000).lowpass_hz;
    const float behind =
        ose::audio::spatialize(listener, right, V{0, -200, 0}, 100, 3000).lowpass_hz;
    EXPECT_GT(near, 12000.0f);
    EXPECT_LT(far, 4000.0f);
    EXPECT_LT(behind, near * 0.5f);
}
