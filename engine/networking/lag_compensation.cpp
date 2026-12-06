#include "engine/networking/lag_compensation.h"

namespace ose::net {

LagCompensationHistory::LagCompensationHistory(std::size_t max_ticks_per_player)
    : max_ticks_per_player_(max_ticks_per_player) {}

void LagCompensationHistory::record(uint32_t player_id, uint32_t server_tick,
                                    const MovementState& state, bool landed) {
    auto& entries = players_[player_id];
    if (!entries.empty() && entries.back().server_tick >= server_tick) {
        // Replace the latest sample on the same tick; ignore out-of-order records.
        if (entries.back().server_tick == server_tick) {
            entries.back().state = state;
            entries.back().landed = landed;
        }
        return;
    }

    entries.push_back(Entry{server_tick, state, landed});
    while (entries.size() > max_ticks_per_player_) {
        entries.pop_front();
    }
}

std::optional<HistoricalPlayerState> LagCompensationHistory::rewind(uint32_t player_id,
                                                                    uint32_t server_tick) const {
    const auto found = players_.find(player_id);
    if (found == players_.end() || found->second.empty()) {
        return std::nullopt;
    }

    const auto& entries = found->second;
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        if (it->server_tick <= server_tick) {
            return HistoricalPlayerState{it->server_tick, it->state, it->landed};
        }
    }
    return HistoricalPlayerState{entries.front().server_tick, entries.front().state,
                                 entries.front().landed};
}

std::optional<uint32_t> LagCompensationHistory::latest_landing_tick(uint32_t player_id,
                                                                    uint32_t server_tick) const {
    const auto found = players_.find(player_id);
    if (found == players_.end()) {
        return std::nullopt;
    }
    for (auto it = found->second.rbegin(); it != found->second.rend(); ++it) {
        if (it->server_tick <= server_tick && it->landed) {
            return it->server_tick;
        }
    }
    return std::nullopt;
}

void LagCompensationHistory::expire_before(uint32_t server_tick) {
    for (auto it = players_.begin(); it != players_.end();) {
        auto& entries = it->second;
        while (!entries.empty() && entries.front().server_tick < server_tick) {
            entries.pop_front();
        }
        if (entries.empty()) {
            it = players_.erase(it);
        } else {
            ++it;
        }
    }
}

void LagCompensationHistory::remove_player(uint32_t player_id) {
    players_.erase(player_id);
}

std::size_t LagCompensationHistory::size() const {
    std::size_t total = 0;
    for (const auto& [id, entries] : players_) {
        (void)id;
        total += entries.size();
    }
    return total;
}

} // namespace ose::net
