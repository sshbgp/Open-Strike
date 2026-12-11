#include "engine/networking/snapshot_interpolation.h"

#include <gtest/gtest.h>

namespace {

using namespace ose;
using namespace ose::net;

[[nodiscard]] WorldSnapshot make_snapshot(double time, float x, float vx = 0.0f) {
    WorldSnapshot snapshot;
    snapshot.server_time = time;
    snapshot.server_tick = static_cast<uint32_t>(time * 128.0);
    PlayerSnapshot player;
    player.player_id = 1;
    player.position = {x, 0.0f, 0.0f};
    player.velocity = {vx, 0.0f, 0.0f};
    player.grounded = true;
    snapshot.players.push_back(player);
    return snapshot;
}

} // namespace

TEST(Interpolation, LerpsBetweenSnapshotsWithExplicitDelay) {
    SnapshotInterpolator interpolator{0.25};
    interpolator.add_snapshot(make_snapshot(0.0, 0.0f));
    interpolator.add_snapshot(make_snapshot(1.0, 100.0f));

    // render 0.75 - delay 0.25 => target 0.5 => halfway
    const InterpolatedPlayer mid = interpolator.interpolate_player(1, 0.75);
    ASSERT_TRUE(mid.valid);
    EXPECT_NEAR(mid.position.x, 50.0f, 1.0e-4f);

    // target before first snapshot clamps to first
    const InterpolatedPlayer early = interpolator.interpolate_player(1, 0.25);
    ASSERT_TRUE(early.valid);
    EXPECT_NEAR(early.position.x, 0.0f, 1.0e-4f);

    // target after last snapshot clamps to last
    const InterpolatedPlayer late = interpolator.interpolate_player(1, 2.0);
    ASSERT_TRUE(late.valid);
    EXPECT_NEAR(late.position.x, 100.0f, 1.0e-4f);
}

TEST(Interpolation, InterpolatesVelocityAndDucking) {
    WorldSnapshot older = make_snapshot(0.0, 0.0f, 10.0f);
    older.players[0].ducking = 0.0f;
    older.players[0].yaw_degrees = 10.0f;
    WorldSnapshot newer = make_snapshot(1.0, 100.0f, 20.0f);
    newer.players[0].ducking = 1.0f;
    newer.players[0].yaw_degrees = 50.0f;

    SnapshotInterpolator interpolator{0.25};
    interpolator.add_snapshot(older);
    interpolator.add_snapshot(newer);

    const InterpolatedPlayer player = interpolator.interpolate_player(1, 0.75);
    ASSERT_TRUE(player.valid);
    EXPECT_NEAR(player.velocity.x, 15.0f, 1.0e-4f);
    EXPECT_NEAR(player.ducking, 0.5f, 1.0e-4f);
    EXPECT_NEAR(player.yaw_degrees, 30.0f, 1.0e-4f);
}

TEST(Interpolation, UnknownPlayerIsInvalid) {
    SnapshotInterpolator interpolator{0.1};
    interpolator.add_snapshot(make_snapshot(0.0, 0.0f));
    interpolator.add_snapshot(make_snapshot(1.0, 100.0f));

    const InterpolatedPlayer player = interpolator.interpolate_player(99, 0.5);
    EXPECT_FALSE(player.valid);
}

TEST(Interpolation, HiddenOpponentHasNoInterpolatedPosition) {
    WorldSnapshot hidden = make_snapshot(0.0, 100.0f);
    hidden.players[0].position_known = false;
    hidden.players[0].audible = false;

    SnapshotInterpolator interpolator{0.0};
    interpolator.add_snapshot(hidden);
    EXPECT_FALSE(interpolator.interpolate_player(1, 0.0).valid);
}

TEST(Interpolation, AudibleOpponentKeepsCoarseAudioPositionOnly) {
    WorldSnapshot audible = make_snapshot(0.0, 128.0f);
    audible.players[0].position_known = false;
    audible.players[0].audible = true;

    SnapshotInterpolator interpolator{0.0};
    interpolator.add_snapshot(audible);
    const InterpolatedPlayer player = interpolator.interpolate_player(1, 0.0);
    ASSERT_TRUE(player.valid);
    EXPECT_FALSE(player.position_known);
    EXPECT_TRUE(player.audible);
    EXPECT_FLOAT_EQ(player.position.x, 128.0f);
}

TEST(Interpolation, EmptyBufferIsInvalid) {
    SnapshotInterpolator interpolator;
    EXPECT_FALSE(interpolator.interpolate_player(1, 0.0).valid);
}

TEST(Interpolation, HandlesOutOfOrderSnapshots) {
    SnapshotInterpolator interpolator{0.0};
    interpolator.add_snapshot(make_snapshot(1.0, 100.0f));
    interpolator.add_snapshot(make_snapshot(0.0, 0.0f));

    const InterpolatedPlayer player = interpolator.interpolate_player(1, 0.5);
    ASSERT_TRUE(player.valid);
    EXPECT_NEAR(player.position.x, 50.0f, 1.0e-4f);
}

TEST(Interpolation, DeduplicatesSameTimestampSnapshots) {
    SnapshotInterpolator interpolator{0.0};
    interpolator.add_snapshot(make_snapshot(0.0, 0.0f));
    interpolator.add_snapshot(make_snapshot(0.5, 10.0f));
    interpolator.add_snapshot(make_snapshot(0.5, 50.0f)); // replaces duplicate 0.5 snapshot
    interpolator.add_snapshot(make_snapshot(1.0, 100.0f));

    const InterpolatedPlayer at_half = interpolator.interpolate_player(1, 0.5);
    ASSERT_TRUE(at_half.valid);
    EXPECT_NEAR(at_half.position.x, 50.0f, 1.0e-4f);
}

TEST(Interpolation, DoesNotBlendQuantizedAudioIntoExactPeekPosition) {
    WorldSnapshot audible = make_snapshot(0.0, 128.0f);
    audible.players[0].position_known = false;
    audible.players[0].audible = true;

    WorldSnapshot visible = make_snapshot(1.0, 180.0f);
    visible.players[0].position_known = true;
    visible.players[0].audible = false;

    SnapshotInterpolator interpolator{0.0};
    interpolator.add_snapshot(audible);
    interpolator.add_snapshot(visible);

    // Closer to older snapshot: holds coarse audible cue at exact 128 without blending toward 180.
    const InterpolatedPlayer early = interpolator.interpolate_player(1, 0.25);
    ASSERT_TRUE(early.valid);
    EXPECT_FALSE(early.position_known);
    EXPECT_TRUE(early.audible);
    EXPECT_FLOAT_EQ(early.position.x, 128.0f);

    // Closer to newer visible snapshot: snaps cleanly to exact position (position_known = true).
    const InterpolatedPlayer late = interpolator.interpolate_player(1, 0.75);
    ASSERT_TRUE(late.valid);
    EXPECT_TRUE(late.position_known);
    EXPECT_FLOAT_EQ(late.position.x, 180.0f);
}
