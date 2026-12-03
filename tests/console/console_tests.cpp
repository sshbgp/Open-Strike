#include "engine/console/console.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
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

TEST(Console, SuggestionLabelShowsPresentAndDefaultValues) {
    Console console;
    console.register_cvar("suggestion_test", "12", "test", CvarFlags::archive);
    ASSERT_TRUE(console.execute("suggestion_test 42"));
    EXPECT_EQ(console.suggestion_label("suggestion_test"), "suggestion_test = 42  (default 12)");
    EXPECT_EQ(console.suggestion_label("missing"), "missing");
}

TEST(Console, NotConnectedCvarsLockWhileConnected) {
    Console console;
    console.register_default_commands();
    console.register_cvar("mp_test_lock", "1", "locked while connected", CvarFlags::not_connected);

    console.set_connected(true);
    EXPECT_FALSE(console.execute("mp_test_lock 2"));
    EXPECT_EQ(console.get_cvar("mp_test_lock"), "1");

    console.set_connected(false);
    EXPECT_TRUE(console.execute("mp_test_lock 3"));
    EXPECT_EQ(console.get_cvar("mp_test_lock"), "3");
}

} // namespace

TEST(Console, OutputTracksColorsAndClears) {
    Console console;
    console.print("normal");
    console.print("bad", ConsoleColor::error);
    console.print("ok", ConsoleColor::success);
    ASSERT_EQ(console.output().size(), 3u);
    ASSERT_EQ(console.output_colors().size(), 3u);
    EXPECT_EQ(console.output_colors()[0], ConsoleColor::normal);
    EXPECT_EQ(console.output_colors()[1], ConsoleColor::error);
    EXPECT_EQ(console.output_colors()[2], ConsoleColor::success);

    console.clear();
    EXPECT_TRUE(console.output().empty());
    EXPECT_TRUE(console.output_colors().empty());
}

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

TEST(Console, ConfigParserHandlesCommentsQuotesAndSemicolons) {
    Console console;
    console.register_default_commands();
    console.register_cvar("test_value", "0", "test", CvarFlags::archive);

    EXPECT_TRUE(console.execute("  // indented comment"));
    EXPECT_TRUE(console.execute("# leading comment"));
    EXPECT_TRUE(console.execute("test_value 1 // trailing comment; test_value 9"));
    EXPECT_EQ(console.get_cvar("test_value"), "1");

    EXPECT_TRUE(console.execute("test_value 2; test_value 3"));
    EXPECT_EQ(console.get_cvar("test_value"), "3");

    EXPECT_TRUE(console.execute("test_value \"a;b // c\""));
    EXPECT_EQ(console.get_cvar("test_value"), "a;b // c");
}

TEST(Console, HiddenCvarsAreNotListedOrCompleted) {
    Console console;
    console.register_default_commands();
    console.register_cvar("hidden_test", "1", "hidden test",
                          CvarFlags::hidden | CvarFlags::archive);

    EXPECT_TRUE(console.complete("hidden").empty());
    EXPECT_TRUE(console.execute("cvarlist"));
    EXPECT_TRUE(std::ranges::none_of(console.output(), [](const std::string& line) {
        return line.find("hidden_test") != std::string::npos;
    }));

    console.clear();
    EXPECT_TRUE(console.execute("find hidden"));
    EXPECT_TRUE(std::ranges::none_of(console.output(), [](const std::string& line) {
        return line.find("hidden_test") != std::string::npos;
    }));
}

TEST(Console, CvarRangesClampAndRejectNonNumericValues) {
    Console console;
    console.register_default_commands();
    console.register_cvar("range_test", "10", "range test", CvarFlags::none, {},
                          CvarRange{true, 0.0f, true, 5.0f});

    EXPECT_TRUE(console.execute("range_test 99"));
    EXPECT_EQ(console.get_cvar("range_test"), "5");
    EXPECT_TRUE(console.execute("range_test -2"));
    EXPECT_EQ(console.get_cvar("range_test"), "0");
    EXPECT_FALSE(console.execute("range_test nope"));
    EXPECT_EQ(console.get_cvar("range_test"), "0");
}

TEST(Console, PrintableCvarsRejectControlCharacters) {
    Console console;
    console.register_default_commands();
    console.register_cvar("printable_test", "ok", "printable test", CvarFlags::printable);

    EXPECT_FALSE(console.execute("printable_test \"bad\\nvalue\""));
    EXPECT_EQ(console.get_cvar("printable_test"), "ok");
    EXPECT_TRUE(console.execute("printable_test printable"));
    EXPECT_EQ(console.get_cvar("printable_test"), "printable");
}

TEST(Console, ConfigSaveEscapesValuesAndAppendsWriterOutput) {
    const auto path = std::filesystem::temp_directory_path() / "openstrike_console_escaping.cfg";
    const std::string value = "a\\b\"c\nline";
    {
        Console console;
        console.register_default_commands();
        console.register_cvar("escaped_test", "", "escaping test", CvarFlags::archive);
        ASSERT_TRUE(console.set_cvar("escaped_test", value));
        console.set_config_writer([]() { return "bind \"W\" \"+forward\"\n"; });
        std::string error;
        ASSERT_TRUE(console.save_config(path.string(), error)) << error;
    }
    {
        std::ifstream in{path};
        ASSERT_TRUE(in);
        const std::string contents{std::istreambuf_iterator<char>{in},
                                   std::istreambuf_iterator<char>{}};
        EXPECT_NE(contents.find("bind \"W\" \"+forward\""), std::string::npos);
        EXPECT_NE(contents.find("escaped_test \"a\\\\b\\\"c\\nline\""), std::string::npos);
    }
    {
        Console console;
        console.register_default_commands();
        console.register_cvar("escaped_test", "", "escaping test", CvarFlags::archive);
        console.register_command("bind", "test bind",
                                 [](Console&, const std::vector<std::string>&) {});
        std::string error;
        ASSERT_TRUE(console.exec_file(path.string(), error)) << error;
        EXPECT_EQ(console.get_cvar("escaped_test"), value);
    }
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    std::filesystem::remove(path.string() + ".tmp", ignored);
}

TEST(Console, HostWriteconfigUsesConfiguredPath) {
    const auto path = std::filesystem::temp_directory_path() / "openstrike_console_writeconfig.cfg";
    Console console;
    console.set_config_path(path.string());
    console.register_default_commands();
    console.register_cvar("write_test", "1", "write test", CvarFlags::archive);
    EXPECT_TRUE(console.execute("write_test 7"));
    EXPECT_TRUE(console.execute("host_writeconfig"));

    std::ifstream in{path};
    ASSERT_TRUE(in);
    const std::string contents{std::istreambuf_iterator<char>{in},
                               std::istreambuf_iterator<char>{}};
    EXPECT_NE(contents.find("write_test \"7\""), std::string::npos);

    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    std::filesystem::remove(path.string() + ".tmp", ignored);
}

TEST(Console, ExecRecursionIsBounded) {
    const auto path = std::filesystem::temp_directory_path() / "openstrike_console_recursive.cfg";
    {
        std::ofstream out{path};
        ASSERT_TRUE(out);
        out << "exec \"" << path.generic_string() << "\"\n";
    }
    Console console;
    console.register_default_commands();
    (void)console.execute("exec \"" + path.generic_string() + "\"");
    EXPECT_TRUE(std::ranges::any_of(console.output(), [](const std::string& line) {
        return line.find("exec recursion limit") != std::string::npos;
    }));

    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}
