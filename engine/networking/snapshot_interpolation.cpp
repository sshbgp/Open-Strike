#include "engine/networking/snapshot_interpolation.h"

#include <algorithm>
#include <cmath>

namespace ose::net {
namespace {

constexpr std::size_t kMaxBufferedSnapshots = 64;

[[nodiscard]] const PlayerSnapshot* find_player(const WorldSnapshot& snapshot, uint32_t player_id) {
    for (const PlayerSnapshot& player : snapshot.players) {
        if (player.player_id == player_id) {
            return &player;
        }
    }
    return nullptr;
}

} // namespace

void SnapshotInterpolator::add_snapshot(const WorldSnapshot& snapshot) {
    // Replace duplicate-timestamp snapshots so a zero-span pair never enters the buffer.
    for (WorldSnapshot& existing : snapshots_) {
        if (std::abs(existing.server_time - snapshot.server_time) <= 1.0e-9) {
            existing = snapshot;
            return;
        }
    }
    snapshots_.push_back(snapshot);
    std::sort(snapshots_.begin(), snapshots_.end(),
              [](const WorldSnapshot& a, const WorldSnapshot& b) {
                  return a.server_time < b.server_time;
              });
    while (snapshots_.size() > kMaxBufferedSnapshots) {
        snapshots_.erase(snapshots_.begin());
    }
}

InterpolatedPlayer SnapshotInterpolator::interpolate_player(uint32_t player_id,
                                                            double render_time) const {
    InterpolatedPlayer result;
    if (snapshots_.empty()) {
        return result;
    }

    const double target_time = render_time - delay_seconds_;

    if (target_time <= snapshots_.front().server_time) {
        const PlayerSnapshot* player = find_player(snapshots_.front(), player_id);
        if (player == nullptr || (!player->position_known && !player->audible)) {
            return result;
        }
        result.valid = true;
        result.position_known = player->position_known;
        result.audible = player->audible;
        result.position = player->position;
        result.velocity = player->velocity;
        result.ducking = player->ducking;
        result.yaw_degrees = player->yaw_degrees;
        result.pitch_degrees = player->pitch_degrees;
        result.grounded = player->grounded;
        return result;
    }

    if (target_time >= snapshots_.back().server_time) {
        const PlayerSnapshot* player = find_player(snapshots_.back(), player_id);
        if (player == nullptr || (!player->position_known && !player->audible)) {
            return result;
        }
        result.valid = true;
        result.position_known = player->position_known;
        result.audible = player->audible;
        result.position = player->position;
        result.velocity = player->velocity;
        result.ducking = player->ducking;
        result.yaw_degrees = player->yaw_degrees;
        result.pitch_degrees = player->pitch_degrees;
        result.grounded = player->grounded;
        return result;
    }

    std::size_t index = 0;
    while (index + 1 < snapshots_.size() && snapshots_[index + 1].server_time < target_time) {
        ++index;
    }

    const WorldSnapshot& older = snapshots_[index];
    const WorldSnapshot& newer = snapshots_[index + 1];
    const PlayerSnapshot* a = find_player(older, player_id);
    const PlayerSnapshot* b = find_player(newer, player_id);
    if (a == nullptr || b == nullptr ||
        ((!a->position_known && !a->audible) || (!b->position_known && !b->audible))) {
        return result;
    }

    const double span = newer.server_time - older.server_time;
    const float t =
        span > 1.0e-9 ? static_cast<float>((target_time - older.server_time) / span) : 0.0f;

    // Never linearly blend a 128-unit quantized audio cue with an exact visible position (or two
    // different coarse grid cells): pick the nearest snapshot state until both are exact.
    if (!a->position_known || !b->position_known) {
        const PlayerSnapshot& chosen = (t >= 0.5f) ? *b : *a;
        result.valid = true;
        result.position_known = chosen.position_known;
        result.audible = chosen.audible;
        result.position = chosen.position;
        result.velocity = chosen.velocity;
        result.ducking = chosen.ducking;
        result.yaw_degrees = chosen.yaw_degrees;
        result.pitch_degrees = chosen.pitch_degrees;
        result.grounded = chosen.grounded;
        return result;
    }

    result.valid = true;
    result.position_known = true;
    result.audible = (t >= 0.5f) ? b->audible : a->audible;
    result.position = a->position + (b->position - a->position) * t;
    result.velocity = a->velocity + (b->velocity - a->velocity) * t;
    result.ducking = a->ducking + (b->ducking - a->ducking) * t;
    const float yaw_delta = std::remainder(b->yaw_degrees - a->yaw_degrees, 360.0f);
    result.yaw_degrees = a->yaw_degrees + yaw_delta * t;
    result.pitch_degrees = a->pitch_degrees + (b->pitch_degrees - a->pitch_degrees) * t;
    result.grounded = (t >= 0.5f) ? b->grounded : a->grounded;
    return result;
}

} // namespace ose::net
