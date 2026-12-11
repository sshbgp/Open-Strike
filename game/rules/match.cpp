#include "game/rules/match.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ose::game {
namespace {

void place_on_ground(BombState& bomb, MatchPlayer& carrier, const Vec3& position) {
    carrier.has_bomb = false;
    bomb.dropped = true;
    bomb.position = position;
    bomb.dropped_by = carrier.id;
}

[[nodiscard]] float bomb_distance(const Vec3& feet, const Vec3& bomb) {
    return std::hypot(feet.x - bomb.x, feet.y - bomb.y, (feet.z - bomb.z) * 0.5f);
}

[[nodiscard]] Team opposite(Team team) {
    if (team == Team::terrorists) {
        return Team::counter_terrorists;
    }
    if (team == Team::counter_terrorists) {
        return Team::terrorists;
    }
    return Team::none;
}

} // namespace

Match::Match(MatchConfig config) : config_(config) {}

void Match::add_player(uint32_t player_id, Team team, std::string name) {
    if (MatchPlayer* existing = find_player(player_id)) {
        existing->team = team;
        if (!name.empty()) {
            existing->name = std::move(name);
        }
        return;
    }
    MatchPlayer player;
    player.id = player_id;
    player.name = std::move(name);
    player.team = team;
    player.money = config_.starting_money;
    player.loss_streak = config_.start_loss_streak;
    players_.push_back(player);

    if (phase_ == RoundPhase::freeze_time && team == Team::terrorists) {
        bool has_carrier = false;
        for (const MatchPlayer& existing : players_) {
            if (existing.has_bomb) {
                has_carrier = true;
                break;
            }
        }
        if (!has_carrier) {
            players_.back().has_bomb = true;
        }
    }
}

void Match::remove_player(uint32_t player_id) {
    players_.erase(
        std::remove_if(players_.begin(), players_.end(),
                       [player_id](const MatchPlayer& player) { return player.id == player_id; }),
        players_.end());
}

MatchPlayer* Match::find_player(uint32_t player_id) {
    for (MatchPlayer& player : players_) {
        if (player.id == player_id) {
            return &player;
        }
    }
    return nullptr;
}

const MatchPlayer* Match::find_player(uint32_t player_id) const {
    for (const MatchPlayer& player : players_) {
        if (player.id == player_id) {
            return &player;
        }
    }
    return nullptr;
}

void Match::start() {
    if (phase_ != RoundPhase::warmup) {
        return;
    }
    round_number_ = 0;
    score_t_ = 0;
    score_ct_ = 0;
    halftime_done_ = false;
    in_overtime_ = false;
    overtime_period_ = 0;
    overtime_round_ = 0;
    overtime_base_t_ = 0;
    overtime_base_ct_ = 0;
    overtime_halftime_done_ = false;
    reset_economy(config_.starting_money, config_.start_loss_streak);
    begin_round();
}

void Match::begin_round() {
    ++round_number_;
    pistol_round_ = (round_number_ == 1) || (halftime_done_ && !in_overtime_ &&
                                             round_number_ == config_.max_rounds / 2 + 1);

    if (in_overtime_) {
        ++overtime_round_;
        if (!overtime_halftime_done_ && overtime_round_ == config_.overtime_halftime_round + 1) {
            swap_sides();
            std::swap(overtime_base_t_, overtime_base_ct_);
            reset_economy(config_.overtime_start_money, 0);
            overtime_halftime_done_ = true;
        }
    }

    phase_ = RoundPhase::freeze_time;
    phase_time_left_ = config_.freeze_time;
    end_reason_ = RoundEndReason::none;
    bomb_ = BombState{};

    for (MatchPlayer& player : players_) {
        player.has_bomb = false;
        player.alive = player.team != Team::none;
    }
    for (MatchPlayer& player : players_) {
        if (player.team == Team::terrorists) {
            player.has_bomb = true;
            break;
        }
    }
}

void Match::tick(double dt) {
    if (dt <= 0.0 || phase_ == RoundPhase::warmup || phase_ == RoundPhase::match_end) {
        return;
    }

    switch (phase_) {
    case RoundPhase::freeze_time: {
        phase_time_left_ -= dt;
        if (phase_time_left_ <= 0.0) {
            phase_ = RoundPhase::live;
            phase_time_left_ = config_.round_time;
        }
        break;
    }

    case RoundPhase::live: {
        if (bomb_.planted && !bomb_.defused && !bomb_.exploded) {
            bomb_.timer -= dt;
            phase_time_left_ = std::max(0.0, bomb_.timer);
            if (bomb_.timer <= 0.0) {
                bomb_.exploded = true;
                end_round(Team::terrorists, RoundEndReason::bomb_exploded);
            }
        } else if (!bomb_.planted) {
            phase_time_left_ -= dt;
            if (phase_time_left_ <= 0.0) {
                end_round(Team::counter_terrorists, RoundEndReason::time_expired);
            }
        }
        break;
    }

    case RoundPhase::round_end: {
        phase_time_left_ -= dt;
        if (phase_time_left_ > 0.0) {
            break;
        }

        if (in_overtime_) {
            if (score_t_ >= overtime_base_t_ + config_.overtime_win_rounds ||
                score_ct_ >= overtime_base_ct_ + config_.overtime_win_rounds) {
                phase_ = RoundPhase::match_end;
                phase_time_left_ = 0.0;
            } else if (overtime_round_ >= config_.overtime_max_rounds) {
                start_next_overtime();
            } else {
                begin_round();
            }
            break;
        }

        if (score_t_ >= rounds_to_win() || score_ct_ >= rounds_to_win()) {
            phase_ = RoundPhase::match_end;
            phase_time_left_ = 0.0;
        } else if (!halftime_done_ && round_number_ == config_.max_rounds / 2) {
            phase_ = RoundPhase::halftime;
            phase_time_left_ = config_.halftime_delay;
        } else if (round_number_ >= config_.max_rounds) {
            if (score_t_ == score_ct_ && config_.overtime_enabled) {
                start_overtime();
            } else {
                phase_ = RoundPhase::match_end;
                phase_time_left_ = 0.0;
            }
        } else {
            begin_round();
        }
        break;
    }

    case RoundPhase::halftime: {
        phase_time_left_ -= dt;
        if (phase_time_left_ <= 0.0) {
            swap_sides();
            reset_economy(config_.starting_money, config_.start_loss_streak);
            halftime_done_ = true;
            begin_round();
        }
        break;
    }

    case RoundPhase::warmup:
    case RoundPhase::match_end:
        break;
    }
}

void Match::start_overtime() {
    in_overtime_ = true;
    overtime_period_ = 1;
    overtime_round_ = 0;
    overtime_base_t_ = score_t_;
    overtime_base_ct_ = score_ct_;
    overtime_halftime_done_ = false;
    reset_economy(config_.overtime_start_money, 0);
    begin_round();
}

void Match::start_next_overtime() {
    ++overtime_period_;
    overtime_round_ = 0;
    overtime_base_t_ = score_t_;
    overtime_base_ct_ = score_ct_;
    overtime_halftime_done_ = false;
    reset_economy(config_.overtime_start_money, 0);
    begin_round();
}

void Match::end_round(Team winner, RoundEndReason reason) {
    if (phase_ != RoundPhase::live || winner == Team::none) {
        return;
    }
    if (winner == Team::terrorists) {
        ++score_t_;
    } else {
        ++score_ct_;
    }
    award_round(winner, reason);
    end_reason_ = reason;
    phase_ = RoundPhase::round_end;
    phase_time_left_ = config_.round_end_delay;
}

void Match::award_round(Team winner, RoundEndReason reason) {
    const Team loser = opposite(winner);
    const bool objective_win =
        reason == RoundEndReason::bomb_exploded || reason == RoundEndReason::bomb_defused;
    const int win_reward = objective_win ? config_.objective_win_reward : config_.win_reward;

    for (MatchPlayer& player : players_) {
        if (player.team == winner) {
            player.money += win_reward;
            player.loss_streak = std::max(0, player.loss_streak - 1);
        } else if (player.team == loser) {
            const int level = std::min(player.loss_streak, config_.max_loss_streak);
            const int reward = std::min(config_.loss_reward_base + config_.loss_reward_step * level,
                                        config_.loss_reward_max);
            player.money += reward;
            if (loser == Team::terrorists && bomb_.planted &&
                reason != RoundEndReason::bomb_exploded) {
                player.money += config_.bomb_plant_loss_bonus;
            }
            player.loss_streak = std::min(player.loss_streak + 1, config_.max_loss_streak);
        }
        clamp_money(player);
    }
}

void Match::swap_sides() {
    for (MatchPlayer& player : players_) {
        player.team = opposite(player.team);
    }
    std::swap(score_t_, score_ct_);
}

void Match::reset_economy(int money, int loss_streak) {
    for (MatchPlayer& player : players_) {
        player.money = money;
        player.loss_streak = loss_streak;
        clamp_money(player);
    }
}

bool Match::can_buy() const {
    if (phase_ == RoundPhase::freeze_time) {
        return true;
    }
    if (phase_ == RoundPhase::live && !bomb_.planted) {
        const double elapsed = config_.round_time - phase_time_left_;
        return elapsed <= config_.buy_time;
    }
    return false;
}

bool Match::try_buy(uint32_t player_id, int cost) {
    if (cost < 0 || !can_buy()) {
        return false;
    }
    MatchPlayer* player = find_player(player_id);
    if (player == nullptr || !player->alive || player->money < cost) {
        return false;
    }
    player->money -= cost;
    clamp_money(*player);
    return true;
}

bool Match::plant_bomb(uint32_t player_id, const Vec3& position) {
    if (phase_ != RoundPhase::live || bomb_.planted) {
        return false;
    }
    MatchPlayer* player = find_player(player_id);
    if (player == nullptr || !player->alive || player->team != Team::terrorists ||
        !player->has_bomb) {
        return false;
    }

    player->has_bomb = false;
    player->money += config_.bomb_plant_reward;
    clamp_money(*player);

    bomb_.planted = true;
    bomb_.dropped = false;
    bomb_.dropped_by = 0;
    bomb_.position = position;
    bomb_.timer = config_.bomb_timer;
    bomb_.planter_id = player_id;
    phase_time_left_ = bomb_.timer;
    return true;
}

bool Match::defuse_bomb(uint32_t player_id) {
    if (phase_ != RoundPhase::live || !bomb_.planted || bomb_.defused || bomb_.exploded) {
        return false;
    }
    MatchPlayer* player = find_player(player_id);
    if (player == nullptr || !player->alive || player->team != Team::counter_terrorists) {
        return false;
    }

    bomb_.defused = true;
    bomb_.defuser_id = player_id;
    player->money += config_.bomb_defuse_reward;
    clamp_money(*player);
    end_round(Team::counter_terrorists, RoundEndReason::bomb_defused);
    return true;
}

bool Match::drop_bomb(uint32_t player_id, const Vec3& position) {
    if ((phase_ != RoundPhase::freeze_time && phase_ != RoundPhase::live) || bomb_.planted ||
        bomb_.dropped) {
        return false;
    }
    MatchPlayer* player = find_player(player_id);
    if (player == nullptr || !player->alive || !player->has_bomb) {
        return false;
    }
    place_on_ground(bomb_, *player, position);
    return true;
}

bool Match::try_pickup_bomb(uint32_t player_id, const Vec3& feet) {
    if ((phase_ != RoundPhase::freeze_time && phase_ != RoundPhase::live) || !bomb_.dropped ||
        bomb_.planted) {
        return false;
    }
    MatchPlayer* player = find_player(player_id);
    if (player == nullptr || !player->alive || player->team != Team::terrorists ||
        player->has_bomb) {
        return false;
    }
    const float distance = bomb_distance(feet, bomb_.position);
    if (player->id == bomb_.dropped_by) {
        if (distance > kBombPickupRadius) {
            bomb_.dropped_by = 0;
        }
        return false;
    }
    if (distance > kBombPickupRadius) {
        return false;
    }
    player->has_bomb = true;
    bomb_.dropped = false;
    bomb_.dropped_by = 0;
    bomb_.position = {};
    return true;
}

void Match::on_player_killed(uint32_t killer_id, uint32_t victim_id, int kill_reward,
                             Vec3 position) {
    if (phase_ != RoundPhase::live) {
        return;
    }
    MatchPlayer* victim = find_player(victim_id);
    if (victim == nullptr || !victim->alive) {
        return;
    }
    victim->alive = false;
    if (victim->has_bomb) {
        place_on_ground(bomb_, *victim, position);
    }

    victim->deaths = static_cast<uint16_t>(victim->deaths + 1);
    if (MatchPlayer* killer = find_player(killer_id);
        killer != nullptr && killer->id != victim->id) {
        killer->kills = static_cast<uint16_t>(killer->kills + 1);
        if (is_enemy(killer->team, victim->team)) {
            killer->money += kill_reward >= 0 ? kill_reward : config_.kill_reward;

            // reference July 2025: every living CT gets a small team award per T killed.
            if (killer->team == Team::counter_terrorists && victim->team == Team::terrorists) {
                for (MatchPlayer& player : players_) {
                    if (player.team == Team::counter_terrorists && player.alive) {
                        player.money += config_.ct_kill_team_bonus;
                        clamp_money(player);
                    }
                }
            }
        } else if (killer->team != Team::none && killer->team == victim->team) {
            killer->money -= config_.team_kill_penalty;
        }
        clamp_money(*killer);
    }

    if (alive_count(Team::counter_terrorists) == 0) {
        end_round(Team::terrorists, RoundEndReason::elimination_terrorists);
    } else if (alive_count(Team::terrorists) == 0 && !bomb_.planted) {
        end_round(Team::counter_terrorists, RoundEndReason::elimination_counter_terrorists);
    }
}

void Match::retire_from_round(uint32_t player_id) {
    MatchPlayer* player = find_player(player_id);
    if (player == nullptr || !player->alive) {
        return;
    }
    player->alive = false;
    player->has_bomb = false;
    if (phase_ != RoundPhase::live) {
        return;
    }
    if (alive_count(Team::counter_terrorists) == 0) {
        end_round(Team::terrorists, RoundEndReason::elimination_terrorists);
    } else if (alive_count(Team::terrorists) == 0 && !bomb_.planted) {
        end_round(Team::counter_terrorists, RoundEndReason::elimination_counter_terrorists);
    }
}

int Match::score(Team team) const {
    if (team == Team::terrorists) {
        return score_t_;
    }
    if (team == Team::counter_terrorists) {
        return score_ct_;
    }
    return 0;
}

int Match::alive_count(Team team) const {
    int count = 0;
    for (const MatchPlayer& player : players_) {
        if (player.team == team && player.alive) {
            ++count;
        }
    }
    return count;
}

int Match::rounds_to_win() const {
    return config_.max_rounds / 2 + 1;
}

void Match::clamp_money(MatchPlayer& player) const {
    player.money = std::clamp(player.money, 0, config_.max_money);
}

bool Match::is_enemy(Team a, Team b) const {
    return a != Team::none && b != Team::none && a != b;
}

} // namespace ose::game
