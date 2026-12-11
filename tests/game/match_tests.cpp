#include "game/rules/match.h"

#include <gtest/gtest.h>

#include <cmath>

namespace {

using namespace ose;
using namespace ose::game;

[[nodiscard]] MatchConfig fast_config() {
    MatchConfig config;
    config.freeze_time = 0.0;
    config.round_time = 1.0;
    config.bomb_timer = 5.0;
    config.round_end_delay = 0.1;
    config.halftime_delay = 0.1;
    config.buy_time = 0.5;
    config.max_rounds = 24;
    return config;
}

void enter_live(Match& match) {
    match.tick(0.01); // freeze -> live (freeze_time is 0)
}

TEST(Match, StartsInFreezeAndEntersLive) {
    MatchConfig config = fast_config();
    config.freeze_time = 1.0;
    config.round_time = 10.0;
    Match match{config};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::counter_terrorists);

    match.start();
    EXPECT_EQ(match.phase(), RoundPhase::freeze_time);
    EXPECT_NEAR(match.phase_time_left(), 1.0, 1.0e-6);
    EXPECT_EQ(match.round_number(), 1);

    match.tick(0.5);
    EXPECT_EQ(match.phase(), RoundPhase::freeze_time);
    match.tick(0.6);
    EXPECT_EQ(match.phase(), RoundPhase::live);
    EXPECT_NEAR(match.phase_time_left(), 10.0, 1.0e-6);
}

TEST(Match, TimeExpiryGivesCounterTerroristsTheRound) {
    Match match{fast_config()};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::counter_terrorists);
    match.start();
    enter_live(match);

    match.tick(1.1);
    EXPECT_EQ(match.phase(), RoundPhase::round_end);
    EXPECT_EQ(match.end_reason(), RoundEndReason::time_expired);
    EXPECT_EQ(match.score(Team::counter_terrorists), 1);

    match.tick(0.2); // round-end delay -> next round
    EXPECT_EQ(match.phase(), RoundPhase::freeze_time);
    EXPECT_EQ(match.round_number(), 2);
}

TEST(Match, EliminationEndsRound) {
    Match match{fast_config()};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::terrorists);
    match.add_player(3, Team::counter_terrorists);
    match.start();
    enter_live(match);

    match.on_player_killed(3, 1);
    EXPECT_EQ(match.phase(), RoundPhase::live);
    match.on_player_killed(3, 2);

    EXPECT_EQ(match.phase(), RoundPhase::round_end);
    EXPECT_EQ(match.end_reason(), RoundEndReason::elimination_counter_terrorists);
    EXPECT_EQ(match.score(Team::counter_terrorists), 1);
}

TEST(Match, BombExplodesForTerrorists) {
    Match match{fast_config()};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::counter_terrorists);
    match.start();
    enter_live(match);

    ASSERT_TRUE(match.plant_bomb(1, {100.0f, 0.0f, 0.0f}));
    EXPECT_TRUE(match.bomb().planted);
    EXPECT_FALSE(match.find_player(1)->has_bomb);

    match.tick(5.1);
    EXPECT_TRUE(match.bomb().exploded);
    EXPECT_EQ(match.end_reason(), RoundEndReason::bomb_exploded);
    EXPECT_EQ(match.score(Team::terrorists), 1);
}

TEST(Match, BombDefusalGivesCounterTerroristsTheRound) {
    Match match{fast_config()};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::counter_terrorists);
    match.start();
    enter_live(match);

    ASSERT_TRUE(match.plant_bomb(1, {0.0f, 0.0f, 0.0f}));
    ASSERT_TRUE(match.defuse_bomb(2));

    EXPECT_TRUE(match.bomb().defused);
    EXPECT_EQ(match.end_reason(), RoundEndReason::bomb_defused);
    EXPECT_EQ(match.score(Team::counter_terrorists), 1);
}

TEST(Match, BuyRequiresMoneyAndBuyWindow) {
    MatchConfig config = fast_config();
    config.starting_money = 800;
    config.buy_time = 0.5;
    config.round_time = 10.0;
    Match match{config};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::counter_terrorists);
    match.start();

    EXPECT_TRUE(match.can_buy());
    EXPECT_TRUE(match.try_buy(1, 700));
    EXPECT_EQ(match.find_player(1)->money, 100);
    EXPECT_FALSE(match.try_buy(1, 200));

    enter_live(match);
    EXPECT_TRUE(match.can_buy());
    match.tick(1.0); // beyond the 0.5 s buy window
    EXPECT_FALSE(match.can_buy());
    EXPECT_FALSE(match.try_buy(1, 10));
}

TEST(Match, KillRewardAndTeamKillPenalty) {
    Match match{fast_config()};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::terrorists);
    match.add_player(3, Team::counter_terrorists);
    match.add_player(4, Team::counter_terrorists);
    match.start();
    enter_live(match);

    const int before = match.find_player(1)->money;
    match.on_player_killed(1, 3);
    EXPECT_EQ(match.find_player(1)->money, before + 300);

    const int before_tk = match.find_player(2)->money;
    match.on_player_killed(2, 1);
    EXPECT_EQ(match.find_player(2)->money, before_tk - 300);
}

TEST(Match, WinAndLossRewardsApply) {
    Match match{fast_config()};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::counter_terrorists);
    match.start();
    enter_live(match);

    const int t_money = match.find_player(1)->money;
    const int ct_money = match.find_player(2)->money;
    match.tick(1.1); // CT wins by time

    EXPECT_EQ(match.find_player(2)->money, ct_money + 3250);
    EXPECT_EQ(match.find_player(1)->money, t_money + 1900);
}

TEST(Match, HalftimeSwapsSidesAndScores) {
    MatchConfig config = fast_config();
    config.max_rounds = 4;
    config.round_time = 0.1;
    config.round_end_delay = 0.1;
    config.halftime_delay = 0.1;
    Match match{config};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::counter_terrorists);
    match.start();

    auto win_ct_round = [&] {
        enter_live(match);
        match.tick(0.2); // time expiry, CT win
        match.tick(0.2); // round-end transition
    };

    win_ct_round();
    win_ct_round(); // round 2 ends, halftime next
    EXPECT_EQ(match.score(Team::counter_terrorists), 2);
    EXPECT_EQ(match.phase(), RoundPhase::halftime);

    match.tick(0.2); // halftime -> swap and round 3
    EXPECT_EQ(match.phase(), RoundPhase::freeze_time);
    EXPECT_EQ(match.find_player(1)->team, Team::counter_terrorists);
    EXPECT_EQ(match.find_player(2)->team, Team::terrorists);
    EXPECT_EQ(match.score(Team::terrorists), 2);
    EXPECT_EQ(match.score(Team::counter_terrorists), 0);
}

TEST(Match, MatchEndsAtRoundsToWin) {
    MatchConfig config = fast_config();
    config.max_rounds = 2; // first to 2
    config.round_time = 0.1;
    config.round_end_delay = 0.1;
    config.halftime_delay = 0.1;
    Match match{config};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::counter_terrorists);
    match.start();

    auto win_ct_round = [&] {
        enter_live(match);
        match.tick(0.2);
        match.tick(0.2);
    };

    win_ct_round();  // round 1: CT (player 2) wins, then halftime
    match.tick(0.2); // halftime: sides swap, player 2 becomes T

    enter_live(match);
    ASSERT_TRUE(match.plant_bomb(2, {10.0f, 0.0f, 0.0f}));
    match.tick(5.1); // bomb explodes; the same side now has 2 rounds
    match.tick(0.2); // round-end transition -> match end

    EXPECT_EQ(match.phase(), RoundPhase::match_end);
    EXPECT_EQ(match.score(Team::terrorists), 2);
}

TEST(Match, BombPlantRequiresLiveTerroristWithBomb) {
    Match match{fast_config()};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::terrorists);
    match.add_player(3, Team::counter_terrorists);
    match.start();

    EXPECT_FALSE(match.plant_bomb(3, {0.0f, 0.0f, 0.0f}));
    EXPECT_FALSE(match.plant_bomb(1, {0.0f, 0.0f, 0.0f})); // still freeze

    int carriers = 0;
    for (const MatchPlayer& player : match.players()) {
        if (player.has_bomb) {
            ++carriers;
        }
    }
    EXPECT_EQ(carriers, 1);

    enter_live(match);
    const MatchPlayer* carrier = nullptr;
    for (const MatchPlayer& player : match.players()) {
        if (player.has_bomb) {
            carrier = &player;
        }
    }
    ASSERT_NE(carrier, nullptr);
    EXPECT_TRUE(match.plant_bomb(carrier->id, {10.0f, 0.0f, 0.0f}));
    EXPECT_FALSE(match.plant_bomb(carrier->id, {20.0f, 0.0f, 0.0f}));
}

TEST(Match, BombDropsOnDeathAndAnotherTerroristPicksItUp) {
    Match match{fast_config()};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::terrorists);
    match.add_player(3, Team::counter_terrorists);
    match.start();
    enter_live(match);
    ASSERT_TRUE(match.find_player(1)->has_bomb);

    match.on_player_killed(3, 1, -1, {40.0f, 5.0f, 0.0f});
    EXPECT_EQ(match.phase(), RoundPhase::live);
    EXPECT_FALSE(match.find_player(1)->has_bomb);
    EXPECT_TRUE(match.bomb().dropped);
    EXPECT_FLOAT_EQ(match.bomb().position.x, 40.0f);
    EXPECT_FLOAT_EQ(match.bomb().position.y, 5.0f);

    EXPECT_FALSE(match.try_pickup_bomb(3, {40.0f, 5.0f, 0.0f}));
    EXPECT_FALSE(match.try_pickup_bomb(1, {40.0f, 5.0f, 0.0f}));
    EXPECT_FALSE(match.try_pickup_bomb(2, {40.0f + kBombPickupRadius + 5.0f, 5.0f, 0.0f}));
    EXPECT_TRUE(match.try_pickup_bomb(2, {40.0f, 5.0f, 0.0f}));
    EXPECT_TRUE(match.find_player(2)->has_bomb);
    EXPECT_FALSE(match.bomb().dropped);
    EXPECT_TRUE(match.plant_bomb(2, {0.0f, 0.0f, 0.0f}));
}

TEST(Match, DropKeyPutsTheBombDownUntilTheCarrierStepsAway) {
    MatchConfig config = fast_config();
    config.freeze_time = 1.0;
    Match match{config};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::terrorists);
    match.start();
    EXPECT_EQ(match.phase(), RoundPhase::freeze_time);
    EXPECT_FALSE(match.drop_bomb(2, {0.0f, 0.0f, 0.0f}));
    ASSERT_TRUE(match.drop_bomb(1, {10.0f, 0.0f, 0.0f}));
    EXPECT_FALSE(match.find_player(1)->has_bomb);
    EXPECT_TRUE(match.bomb().dropped);
    EXPECT_FALSE(match.drop_bomb(1, {10.0f, 0.0f, 0.0f}));

    EXPECT_FALSE(match.try_pickup_bomb(1, {10.0f, 0.0f, 0.0f}));
    EXPECT_FALSE(match.try_pickup_bomb(1, {10.0f + kBombPickupRadius + 5.0f, 0.0f, 0.0f}));
    EXPECT_TRUE(match.try_pickup_bomb(1, {10.0f, 0.0f, 0.0f}));
    EXPECT_TRUE(match.find_player(1)->has_bomb);

    enter_live(match);
    ASSERT_TRUE(match.drop_bomb(1, {0.0f, 0.0f, 0.0f}));
    EXPECT_TRUE(match.try_pickup_bomb(2, {0.0f, 0.0f, 0.0f}));
    EXPECT_TRUE(match.find_player(2)->has_bomb);
    EXPECT_FALSE(match.find_player(1)->has_bomb);
}

} // namespace

TEST(Match, ReferenceLossLadderStartsAtTierOne) {
    MatchConfig config = fast_config();
    config.round_time = 0.1;
    config.round_end_delay = 0.1;
    Match match{config};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::counter_terrorists);
    match.start();

    auto ct_time_win = [&] {
        enter_live(match);
        match.tick(0.2);
        match.tick(0.2);
    };

    ct_time_win();
    EXPECT_EQ(match.find_player(1)->money, 800 + 1900); // pistol-round loss
    EXPECT_EQ(match.find_player(2)->money, 800 + 3250);

    ct_time_win();
    EXPECT_EQ(match.find_player(1)->money, 800 + 1900 + 2400);
}

TEST(Match, BombPlantLossPaysLossBonusPlusPlantBonus) {
    Match match{fast_config()};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::counter_terrorists);
    match.start();
    enter_live(match);

    ASSERT_TRUE(match.plant_bomb(1, {0.0f, 0.0f, 0.0f}));
    ASSERT_TRUE(match.defuse_bomb(2));

    EXPECT_EQ(match.find_player(1)->money, 800 + 300 + 1900 + 600);
    EXPECT_EQ(match.find_player(2)->money, 800 + 300 + 3500);
}

TEST(Match, ObjectiveWinUsesReferenceObjectiveReward) {
    Match match{fast_config()};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::counter_terrorists);
    match.start();
    enter_live(match);

    ASSERT_TRUE(match.plant_bomb(1, {0.0f, 0.0f, 0.0f}));
    match.tick(5.1);

    EXPECT_EQ(match.find_player(1)->money, 800 + 300 + 3500);
    EXPECT_EQ(match.find_player(2)->money, 800 + 1900);
}

TEST(Match, CounterTerroristTeamKillBonus) {
    Match match{fast_config()};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::terrorists);
    match.add_player(3, Team::counter_terrorists);
    match.add_player(4, Team::counter_terrorists);
    match.start();
    enter_live(match);

    match.on_player_killed(3, 1);

    EXPECT_EQ(match.find_player(3)->money, 800 + 300 + 50);
    EXPECT_EQ(match.find_player(4)->money, 800 + 50);
}

TEST(Match, PistolRoundsAndHalftimeEconomyReset) {
    MatchConfig config = fast_config();
    config.max_rounds = 4; // first to 3, halftime after 2
    config.round_time = 0.1;
    config.round_end_delay = 0.1;
    config.halftime_delay = 0.1;
    Match match{config};
    match.add_player(1, Team::terrorists);
    match.add_player(2, Team::counter_terrorists);
    match.start();

    EXPECT_TRUE(match.is_pistol_round());
    EXPECT_EQ(match.find_player(1)->money, 800);
    EXPECT_EQ(match.find_player(1)->loss_streak, 1);

    auto ct_time_win = [&] {
        enter_live(match);
        match.tick(0.2);
        match.tick(0.2);
    };

    ct_time_win(); // round 1, then round 2 freeze
    EXPECT_FALSE(match.is_pistol_round());
    ct_time_win(); // round 2, then halftime
    EXPECT_EQ(match.phase(), RoundPhase::halftime);

    match.tick(0.2); // halftime -> pistol round 3
    EXPECT_TRUE(match.is_pistol_round());
    EXPECT_EQ(match.find_player(1)->money, 800);
    EXPECT_EQ(match.find_player(1)->loss_streak, 1);
}
