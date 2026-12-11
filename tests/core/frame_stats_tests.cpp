#include "engine/core/frame_stats.h"

#include <gtest/gtest.h>

namespace {

TEST(FrameStats, AverageAndPercentileUseTheRecordedSamples) {
    ose::FrameStats stats;
    stats.add(1.0);
    stats.add(2.0);
    stats.add(3.0);
    stats.add(100.0);
    EXPECT_DOUBLE_EQ(stats.average_ms(), 26.5);
    EXPECT_DOUBLE_EQ(stats.percentile_ms(0.0), 1.0);
    EXPECT_DOUBLE_EQ(stats.percentile_ms(1.0), 100.0);
    // p99 indexes floor(0.99 * (count - 1)), so four samples land on 3 ms, not the spike.
    EXPECT_DOUBLE_EQ(stats.percentile_ms(0.99), 3.0);
    EXPECT_DOUBLE_EQ(stats.one_percent_low_fps(), 1000.0 / 3.0);
    EXPECT_EQ(stats.count(), 4u);
}

TEST(GpuElapsed, ConvertsTimestampTicksAndDropsUnusableSamples) {
    // 100 ticks at 1000 Hz is 100 ms.
    EXPECT_DOUBLE_EQ(ose::gpu_elapsed_ms(100, 200, 1000, false), 100.0);
    EXPECT_LT(ose::gpu_elapsed_ms(100, 200, 1000, true), 0.0);
    EXPECT_LT(ose::gpu_elapsed_ms(100, 200, 0, false), 0.0);
    EXPECT_LT(ose::gpu_elapsed_ms(200, 100, 1000, false), 0.0);
}

} // namespace
