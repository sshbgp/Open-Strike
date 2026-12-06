#include "server/simulation/server_cfg.h"

#include <gtest/gtest.h>

namespace {

using namespace ose;

TEST(ServerCfg, CompetitiveFileSetsMatchRules) {
    Console console;
    server::register_match_cvars(console);
    std::string error;
    ASSERT_TRUE(console.exec_text("mp_freezetime 10\nmp_roundtime 1.75 // minutes\n"
                                  "mp_c4timer 35\nmp_maxrounds 30\nmp_startmoney 1000\n",
                                  "test.cfg", error))
        << error;
    const game::MatchConfig config = server::match_config_from_cvars(console);
    EXPECT_DOUBLE_EQ(config.freeze_time, 10.0);
    EXPECT_NEAR(config.round_time, 105.0, 1.0e-3);
    EXPECT_DOUBLE_EQ(config.bomb_timer, 35.0);
    EXPECT_EQ(config.max_rounds, 30);
    EXPECT_EQ(config.starting_money, 1000);
}

TEST(ServerCfg, DefaultsAreCompetitiveAndBadValuesAreClamped) {
    Console console;
    server::register_match_cvars(console);
    const game::MatchConfig defaults = server::match_config_from_cvars(console);
    EXPECT_DOUBLE_EQ(defaults.freeze_time, 15.0);
    EXPECT_NEAR(defaults.round_time, 115.0, 1.0e-3);
    EXPECT_EQ(defaults.max_rounds, 24);

    (void)console.set_cvar("mp_c4timer", "-5");
    (void)console.set_cvar("mp_maxrounds", "100000");
    const game::MatchConfig clamped = server::match_config_from_cvars(console);
    EXPECT_GE(clamped.bomb_timer, 10.0);
    EXPECT_LE(clamped.max_rounds, 60);
}

TEST(ServerCfg, RepositoryCfgFilesLoad) {
    Console console;
    server::register_match_cvars(console);
    std::string error;
    ASSERT_TRUE(
        console.exec_file(std::string{OS_SOURCE_DIR} + "/cfg/gamemode_competitive.cfg", error))
        << error;
    ASSERT_TRUE(console.exec_file(std::string{OS_SOURCE_DIR} + "/cfg/server.cfg", error)) << error;
    const game::MatchConfig config = server::match_config_from_cvars(console);
    EXPECT_DOUBLE_EQ(config.freeze_time, 15.0);
    EXPECT_EQ(console.get_cvar("hostname"), "Open-Strike");
}

} // namespace
