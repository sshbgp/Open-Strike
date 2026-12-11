#pragma once

#include "engine/core/math.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ose::game {

enum class Team {
    none = 0,
    terrorists,
    counter_terrorists,
};

enum class RoundPhase {
    warmup = 0,
    freeze_time,
    live,
    round_end,
    halftime,
    match_end,
};

enum class RoundEndReason {
    none = 0,
    elimination_terrorists,
    elimination_counter_terrorists,
    bomb_exploded,
    bomb_defused,
    time_expired,
};

struct MatchConfig {
    // MR12: 24 regulation rounds, first to 13, halftime after 12.
    int max_rounds = 24;
    double freeze_time = 15.0;
    double round_time = 115.0;
    double bomb_timer = 40.0;
    // reference plant is 200 ticks at 64 Hz (3.125 s). That is 400 ticks at 128 Hz.
    double plant_time = 3.125;
    double defuse_time = 10.0;    // hold use, still, within reach of the planted bomb
    double defuse_time_kit = 5.0; // same hold with a defuse kit
    double round_end_delay = 5.0;
    double halftime_delay = 5.0;
    double buy_time = 20.0;

    int starting_money = 800;
    int max_money = 16000;
    int start_loss_streak = 1; // reference halves start at loss-bonus tier 1
    int max_loss_streak = 4;

    int win_reward = 3250;
    int objective_win_reward = 3500; // bomb explosion or defuse
    int loss_reward_base = 1400;
    int loss_reward_step = 500;
    int loss_reward_max = 3400;
    int kill_reward = 300;
    int team_kill_penalty = 300;
    int ct_kill_team_bonus = 50; // July 2025 reference change
    int bomb_plant_reward = 300;
    int bomb_defuse_reward = 300;
    int bomb_plant_loss_bonus = 600; // reference: down from the reference game's 800

    // Overtime: MR3, 6 rounds, first to 4, money reset each OT half.
    bool overtime_enabled = true;
    int overtime_max_rounds = 6;
    int overtime_win_rounds = 4;
    int overtime_halftime_round = 3;
    int overtime_start_money = 10000; // tournament configs often use 12500
};

struct MatchPlayer {
    uint32_t id = 0;
    std::string name;
    Team team = Team::none;
    bool alive = true;
    int money = 0;
    int loss_streak = 0;
    bool has_bomb = false;
    uint16_t kills = 0;
    uint16_t deaths = 0;
};

// A dropped bomb is picked up by a living terrorist inside this distance of its position.
inline constexpr float kBombPickupRadius = 48.0f;

struct BombState {
    bool planted = false;
    bool defused = false;
    bool exploded = false;
    bool dropped = false; // on the ground; position is where it lies
    Vec3 position{};
    double timer = 0.0;
    uint32_t planter_id = 0;
    uint32_t defuser_id = 0;
    uint32_t dropped_by = 0; // that player must leave the pickup radius before taking it back
};

class Match {
  public:
    explicit Match(MatchConfig config = {});

    void add_player(uint32_t player_id, Team team, std::string name = {});
    void remove_player(uint32_t player_id);
    [[nodiscard]] MatchPlayer* find_player(uint32_t player_id);
    [[nodiscard]] const MatchPlayer* find_player(uint32_t player_id) const;

    void start();
    void tick(double dt);

    [[nodiscard]] bool can_buy() const;
    bool try_buy(uint32_t player_id, int cost);

    bool plant_bomb(uint32_t player_id, const Vec3& position);
    bool defuse_bomb(uint32_t player_id);
    // Living carrier, freeze or live, bomb not planted. Puts it at `position`.
    bool drop_bomb(uint32_t player_id, const Vec3& position);
    // Living terrorist near a dropped bomb. The player who just dropped it must step outside
    // `kBombPickupRadius` first. Counter-terrorists cannot carry it.
    bool try_pickup_bomb(uint32_t player_id, const Vec3& feet);
    // `kill_reward` < 0 uses MatchConfig::kill_reward (weapon-specific rewards otherwise).
    // A live carrier drops the bomb at `position`.
    void on_player_killed(uint32_t killer_id, uint32_t victim_id, int kill_reward = -1,
                          Vec3 position = {});
    // Leaves the round without a death or a kill. Drops the bomb if the caller has not already.
    // During a live round, an empty team loses the same way a wipe does.
    void retire_from_round(uint32_t player_id);

    [[nodiscard]] RoundPhase phase() const {
        return phase_;
    }
    [[nodiscard]] RoundEndReason end_reason() const {
        return end_reason_;
    }
    [[nodiscard]] int round_number() const {
        return round_number_;
    }
    [[nodiscard]] double phase_time_left() const {
        return phase_time_left_;
    }
    [[nodiscard]] int score(Team team) const;
    [[nodiscard]] int alive_count(Team team) const;
    [[nodiscard]] int rounds_to_win() const;
    [[nodiscard]] bool is_pistol_round() const {
        return pistol_round_;
    }
    [[nodiscard]] bool in_overtime() const {
        return in_overtime_;
    }
    [[nodiscard]] int overtime_period() const {
        return overtime_period_;
    }
    [[nodiscard]] int overtime_round() const {
        return overtime_round_;
    }
    [[nodiscard]] const BombState& bomb() const {
        return bomb_;
    }
    [[nodiscard]] const MatchConfig& config() const {
        return config_;
    }
    [[nodiscard]] const std::vector<MatchPlayer>& players() const {
        return players_;
    }

  private:
    void begin_round();
    void end_round(Team winner, RoundEndReason reason);
    void award_round(Team winner, RoundEndReason reason);
    void start_overtime();
    void start_next_overtime();
    void swap_sides();
    void reset_economy(int money, int loss_streak);
    void clamp_money(MatchPlayer& player) const;
    [[nodiscard]] bool is_enemy(Team a, Team b) const;

    MatchConfig config_;
    std::vector<MatchPlayer> players_;
    RoundPhase phase_ = RoundPhase::warmup;
    RoundEndReason end_reason_ = RoundEndReason::none;
    BombState bomb_;
    int round_number_ = 0;
    int score_t_ = 0;
    int score_ct_ = 0;
    double phase_time_left_ = 0.0;
    bool halftime_done_ = false;
    bool pistol_round_ = false;

    bool in_overtime_ = false;
    int overtime_period_ = 0;
    int overtime_round_ = 0;
    int overtime_base_t_ = 0;
    int overtime_base_ct_ = 0;
    bool overtime_halftime_done_ = false;
};

} // namespace ose::game
