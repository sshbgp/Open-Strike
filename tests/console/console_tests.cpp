#include "engine/console/console.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <ranges>
#include <string>

namespace {

using namespace ose;

TEST(Console, CvarsSetGetAndReset) {
    Console console;
    console.register_default_commands();
    console.register_cvar("sensitivity", "2.5", "test", CvarFlags::archive);

    EXPECT_TRUE(console.execute("sensitivity 1.25"));
    EXPECT_FLOAT_EQ(console.get_float("sensitivity"), 1.25f);

    EXPECT_TRUE(console.execute("reset sensitivity"));
    EXPECT_FLOAT_EQ(console.get_float("sensitivity"), 2.5f);
}

TEST(Console, CheatCvarsRequireSvCheats) {
    Console console;
    console.register_default_commands();
    console.register_cvar("sv_gravity", "800", "test", CvarFlags::cheat);

    EXPECT_TRUE(console.execute("sv_cheats 0"));
    EXPECT_FALSE(console.execute("sv_gravity 100"));
    EXPECT_EQ(console.get_int("sv_gravity"), 800);

    EXPECT_TRUE(console.execute("sv_cheats 1"));
    EXPECT_TRUE(console.execute("sv_gravity 100"));
    EXPECT_EQ(console.get_int("sv_gravity"), 100);
}

TEST(Console, EchoAndFindPopulateOutput) {
    Console console;
    console.register_default_commands();
    console.register_cvar("cl_test_value", "7", "unique test cvar");

    EXPECT_TRUE(console.execute("echo hello world"));
    EXPECT_TRUE(std::ranges::any_of(console.output(),
                                    [](const std::string& line) { return line == "hello world"; }));

    console.clear();
    EXPECT_TRUE(console.execute("find unique"));
    EXPECT_FALSE(console.output().empty());
}

TEST(Console, UnknownCommandFails) {
    Console console;
    console.register_default_commands();
    EXPECT_FALSE(console.execute("this_command_does_not_exist"));
}

} // namespace

TEST(Console, ConfigRoundTrip) {
    const auto path = std::filesystem::temp_directory_path() / "openstrike_console_roundtrip.cfg";
    {
        Console console;
        console.register_default_commands();
        console.register_cvar("test_archived", "12.5", "test", CvarFlags::archive);
        ASSERT_TRUE(console.execute("test_archived 42"));
        std::string error;
        ASSERT_TRUE(console.save_config(path.string(), error)) << error;
    }
    {
        Console console;
        console.register_default_commands();
        console.register_cvar("test_archived", "12.5", "test", CvarFlags::archive);
        std::string error;
        ASSERT_TRUE(console.exec_file(path.string(), error)) << error;
        EXPECT_FLOAT_EQ(console.get_float("test_archived"), 42.0f);
    }
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}
