#include "engine/networking/clock_sync.h"

#include <gtest/gtest.h>

namespace {

using namespace ose::net;

TEST(ClockSync, StartsInvalid) {
    ClockSync sync;
    EXPECT_FALSE(sync.valid());
    EXPECT_DOUBLE_EQ(sync.offset_seconds(), 0.0);
    EXPECT_DOUBLE_EQ(sync.rtt_seconds(), 0.0);
}

TEST(ClockSync, EstimatesSymmetricOffsetAndRtt) {
    ClockSync sync;
    // Client clock starts at 100; server clock is +12.5 seconds.
    // A packet takes 20 ms each way.
    sync.add_sample(100.0, 100.04, 112.52);
    ASSERT_TRUE(sync.valid());
    EXPECT_NEAR(sync.rtt_seconds(), 0.04, 1e-9);
    EXPECT_NEAR(sync.offset_seconds(), 12.5, 1e-9);
    EXPECT_NEAR(sync.estimated_server_time(200.0), 212.5, 1e-9);
}

TEST(ClockSync, RejectsInvalidSamples) {
    ClockSync sync;
    sync.add_sample(10.0, 9.0, 20.0);
    sync.add_sample(10.0, 12.1, 20.0);
    sync.add_sample(10.0, 10.0, 20.0);
    EXPECT_TRUE(sync.valid());
    EXPECT_EQ(sync.sample_count(), 1u);
}

TEST(ClockSync, MedianRejectsSingleOffsetOutlier) {
    ClockSync sync;
    for (int i = 0; i < 5; ++i) {
        sync.add_sample(0.0, 0.04, 5.02);
    }
    sync.add_sample(0.0, 0.50, 99.0);
    EXPECT_NEAR(sync.offset_seconds(), 5.0, 1e-9);
}

} // namespace
