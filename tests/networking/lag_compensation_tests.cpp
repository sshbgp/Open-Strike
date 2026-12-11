#include "engine/networking/lag_compensation.h"

#include <gtest/gtest.h>
#include <limits>

namespace {

using namespace ose;
using namespace ose::net;

TEST(LagCompensation, RewindsToClosestEarlierTick) {
    LagCompensationHistory history{16};
    MovementState state;
    state.position = {100.0f, 0.0f, 0.0f};
    history.record(1, 100, state);
    state.position = {200.0f, 0.0f, 0.0f};
    history.record(1, 101, state);
    state.position = {300.0f, 0.0f, 0.0f};
    history.record(1, 102, state);

    const auto exact = history.rewind(1, 101);
    ASSERT_TRUE(exact.has_value());
    EXPECT_EQ(exact->server_tick, 101u);
    EXPECT_FLOAT_EQ(exact->state.position.x, 200.0f);

    const auto older = history.rewind(1, 50);
    ASSERT_TRUE(older.has_value());
    EXPECT_EQ(older->server_tick, 100u);
    EXPECT_FLOAT_EQ(older->state.position.x, 100.0f);

    const auto newer = history.rewind(1, 999);
    ASSERT_TRUE(newer.has_value());
    EXPECT_EQ(newer->server_tick, 102u);
    EXPECT_FLOAT_EQ(newer->state.position.x, 300.0f);
}

TEST(LagCompensation, BoundedAndExpires) {
    LagCompensationHistory history{3};
    MovementState state;
    for (uint32_t tick = 1; tick <= 10; ++tick) {
        state.position.x = static_cast<float>(tick);
        history.record(1, tick, state);
    }
    EXPECT_EQ(history.size(), 3u);

    history.expire_before(9);
    const auto rewound = history.rewind(1, 100);
    ASSERT_TRUE(rewound.has_value());
    EXPECT_EQ(rewound->server_tick, 10u);

    history.remove_player(1);
    EXPECT_EQ(history.player_count(), 0u);
    EXPECT_FALSE(history.rewind(1, 10).has_value());
}

TEST(LagCompensation, IgnoresOutOfOrderAndUpdatesSameTick) {
    LagCompensationHistory history{8};
    MovementState state;
    state.position.x = 1.0f;
    history.record(1, 10, state);
    state.position.x = 2.0f;
    history.record(1, 10, state); // replace
    state.position.x = 3.0f;
    history.record(1, 9, state); // older, ignore

    const auto result = history.rewind(1, 10);
    ASSERT_TRUE(result.has_value());
    EXPECT_FLOAT_EQ(result->state.position.x, 2.0f);
}

TEST(LagCompensation, LandingTickIsTheNewestTouchdownAtOrBeforeTheShot) {
    LagCompensationHistory history{16};
    MovementState state;
    history.record(1, 10, state, false);
    state.grounded = true;
    history.record(1, 20, state, true);
    history.record(1, 21, state, false);
    history.record(1, 40, state, true);

    EXPECT_FALSE(history.latest_landing_tick(1, 19).has_value());
    EXPECT_EQ(history.latest_landing_tick(1, 20), 20u);
    EXPECT_EQ(history.latest_landing_tick(1, 30), 20u);
    EXPECT_EQ(history.latest_landing_tick(1, 40), 40u);
    EXPECT_FALSE(history.latest_landing_tick(2, 40).has_value());
}

TEST(LagCompensation, WraparoundLookupsRemainOrdered) {
    LagCompensationHistory history{16};
    MovementState state;

    state.position.x = 1.0f;
    history.record(1, std::numeric_limits<uint32_t>::max() - 1, state);
    state.position.x = 2.0f;
    history.record(1, std::numeric_limits<uint32_t>::max(), state);
    state.position.x = 3.0f;
    history.record(1, 0, state);
    state.position.x = 4.0f;
    history.record(1, 1, state);

    const auto exact = history.rewind(1, 0);
    ASSERT_TRUE(exact.has_value());
    EXPECT_EQ(exact->server_tick, 0u);
    EXPECT_FLOAT_EQ(exact->state.position.x, 3.0f);

    const auto forward = history.rewind(1, 1);
    ASSERT_TRUE(forward.has_value());
    EXPECT_EQ(forward->server_tick, 1u);

    const auto older = history.rewind(1, std::numeric_limits<uint32_t>::max() - 2);
    ASSERT_TRUE(older.has_value());
    EXPECT_EQ(older->server_tick, std::numeric_limits<uint32_t>::max() - 1u);

    history.expire_before(1);
    const auto expired = history.rewind(1, std::numeric_limits<uint32_t>::max() - 2);
    ASSERT_TRUE(expired.has_value());
    EXPECT_EQ(expired->server_tick, 1u);
}

} // namespace
