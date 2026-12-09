#pragma once

#include "engine/movement/movement.h"
#include "engine/networking/protocol.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace ose::net {

struct HistoricalPlayerState {
    uint32_t server_tick = 0;
    MovementState state{};
    bool landed = false; // became grounded on this tick
};

// Per-player transform history used to rewind targets for hitscan shots.
// Server-only. Bounded to avoid unbounded memory growth.
class LagCompensationHistory {
  public:
    explicit LagCompensationHistory(std::size_t max_ticks_per_player = 256);

    void reserve_players(std::size_t count);
    void register_player(uint32_t player_id);
    void record(uint32_t player_id, uint32_t server_tick, const MovementState& state,
                bool landed = false);

    // Returns the newest recorded state at or before `server_tick`. If the request
    // predates the buffer it returns the oldest entry (clamped), and if it is newer
    // than the latest it returns the latest entry.
    [[nodiscard]] std::optional<HistoricalPlayerState> rewind(uint32_t player_id,
                                                              uint32_t server_tick) const;

    // Newest tick at or before `server_tick` on which the player became grounded.
    [[nodiscard]] std::optional<uint32_t> latest_landing_tick(uint32_t player_id,
                                                              uint32_t server_tick) const;

    void expire_before(uint32_t server_tick);
    void remove_player(uint32_t player_id);
    [[nodiscard]] std::size_t size() const;
    [[nodiscard]] std::size_t player_count() const {
        return players_.size();
    }

  private:
    struct Entry {
        uint32_t server_tick = 0;
        MovementState state{};
        bool landed = false;
    };

    struct PlayerHistory {
        std::vector<Entry> entries;
        std::size_t head = 0;
        std::size_t size = 0;
    };

    std::unordered_map<uint32_t, PlayerHistory> players_;
    std::size_t max_ticks_per_player_;
};

} // namespace ose::net
