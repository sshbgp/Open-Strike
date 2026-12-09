#include "engine/networking/lag_compensation.h"

namespace ose::net {

LagCompensationHistory::LagCompensationHistory(std::size_t max_ticks_per_player)
    : max_ticks_per_player_(max_ticks_per_player) {}

void LagCompensationHistory::reserve_players(std::size_t count) {
    players_.reserve(count);
}

void LagCompensationHistory::register_player(uint32_t player_id) {
    auto [found, inserted] = players_.try_emplace(player_id);
    if (inserted) {
        found->second.entries.resize(max_ticks_per_player_);
    }
}

void LagCompensationHistory::record(uint32_t player_id, uint32_t server_tick,
                                    const MovementState& state, bool landed) {
    if (max_ticks_per_player_ == 0) {
        return;
    }
    auto found = players_.find(player_id);
    if (found == players_.end()) {
        register_player(player_id);
        found = players_.find(player_id);
    }
    PlayerHistory& history = found->second;
    if (history.size > 0) {
        const std::size_t last_index = (history.head + history.size - 1) % history.entries.size();
        Entry& last = history.entries[last_index];
        if (last.server_tick == server_tick || !serial_after(server_tick, last.server_tick)) {
            // Replace the latest sample on the same tick; ignore out-of-order records.
            if (last.server_tick == server_tick) {
                last.state = state;
                last.landed = landed;
            }
            return;
        }
    }

    if (history.entries.empty()) {
        return;
    }
    std::size_t index = 0;
    if (history.size < history.entries.size()) {
        index = (history.head + history.size) % history.entries.size();
        ++history.size;
    } else {
        index = history.head;
        history.head = (history.head + 1) % history.entries.size();
    }
    history.entries[index] = Entry{server_tick, state, landed};
}

std::optional<HistoricalPlayerState> LagCompensationHistory::rewind(uint32_t player_id,
                                                                    uint32_t server_tick) const {
    const auto found = players_.find(player_id);
    if (found == players_.end() || found->second.size == 0) {
        return std::nullopt;
    }

    const PlayerHistory& history = found->second;
    for (std::size_t offset = 0; offset < history.size; ++offset) {
        const std::size_t index =
            (history.head + history.size - 1 - offset) % history.entries.size();
        const Entry& entry = history.entries[index];
        if (entry.server_tick == server_tick || serial_before(entry.server_tick, server_tick)) {
            return HistoricalPlayerState{entry.server_tick, entry.state, entry.landed};
        }
    }
    const Entry& oldest = history.entries[history.head];
    return HistoricalPlayerState{oldest.server_tick, oldest.state, oldest.landed};
}

std::optional<uint32_t> LagCompensationHistory::latest_landing_tick(uint32_t player_id,
                                                                    uint32_t server_tick) const {
    const auto found = players_.find(player_id);
    if (found == players_.end() || found->second.size == 0) {
        return std::nullopt;
    }
    const PlayerHistory& history = found->second;
    for (std::size_t offset = 0; offset < history.size; ++offset) {
        const std::size_t index =
            (history.head + history.size - 1 - offset) % history.entries.size();
        const Entry& entry = history.entries[index];
        if ((entry.server_tick == server_tick || serial_before(entry.server_tick, server_tick)) &&
            entry.landed) {
            return entry.server_tick;
        }
    }
    return std::nullopt;
}

void LagCompensationHistory::expire_before(uint32_t server_tick) {
    for (auto it = players_.begin(); it != players_.end();) {
        PlayerHistory& history = it->second;
        while (history.size > 0 &&
               serial_before(history.entries[history.head].server_tick, server_tick)) {
            history.head = (history.head + 1) % history.entries.size();
            --history.size;
        }
        if (history.size == 0) {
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
    for (const auto& [id, history] : players_) {
        (void)id;
        total += history.size;
    }
    return total;
}

} // namespace ose::net
