#include "game/maps/wmap_loader.h"

#include "engine/renderer/material_layers.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace {

class WmapLoaderTest : public testing::Test {
  protected:
    void SetUp() override {
        path_ = std::filesystem::temp_directory_path() /
                ("openstrike_wmap_" +
                 std::to_string(std::hash<std::string>{}(
                     testing::UnitTest::GetInstance()->current_test_info()->name())) +
                 ".wmap");
    }

    void TearDown() override {
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }

    void write(const std::string& contents) {
        std::ofstream out{path_, std::ios::binary};
        out << contents;
    }

    std::filesystem::path path_;
};

constexpr const char* kValidMap = R"({
  "format": "openstrike-wmap",
  "version": 1,
  "name": "loader_test",
  "author": "test",
  "objects": [
    {"kind": "brush", "name": "floor", "x": -100, "y": -100, "z": -8,
     "w": 200, "d": 200, "h": 8, "material": "concrete"},
    {"kind": "brush", "x": 0, "y": 0, "z": 0, "w": 32, "d": 32, "h": 32},
    {"kind": "brush", "name": "ramp", "x": 200, "y": 0, "z": 0, "w": 128, "d": 128,
     "h": 8, "slope_height": 64},
    {"kind": "brush", "x": 10, "y": 10, "z": 10, "w": 0, "d": 32, "h": 32},
    {"kind": "terrorist_spawn", "x": 10, "y": 20, "z": 4, "angle": 90},
    {"kind": "counter_terrorist_spawn", "x": 30, "y": 40, "z": 4, "angle": 180},
    {"kind": "bombsite_a", "name": "A", "x": 0, "y": 0, "z": 0,
     "w": 64, "d": 64, "h": 64},
    {"kind": "bombsite_b", "x": 100, "y": 100, "z": 0, "w": 64, "d": 64, "h": 64},
    {"kind": "buyzone", "x": 5, "y": 5, "z": 0, "w": 20, "d": 20, "h": 20},
    {"kind": "light", "x": 1, "y": 2, "z": 3}
  ]
})";

TEST_F(WmapLoaderTest, LoadsBrushesSpawnsZonesAndLights) {
    write(kValidMap);
    ose::maps::RuntimeMap map;
    std::string error;

    ASSERT_TRUE(ose::maps::load_runtime_map(path_.string(), map, error)) << error;
    EXPECT_EQ(map.name, "loader_test");
    EXPECT_EQ(map.author, "test");
    ASSERT_EQ(map.brushes.size(), 3u);
    EXPECT_EQ(map.brushes[0].name, "floor");
    EXPECT_EQ(map.brushes[0].material, "concrete");
    EXPECT_FLOAT_EQ(map.brushes[0].box.min.x, -100.0f);
    EXPECT_FLOAT_EQ(map.brushes[0].box.max.z, 0.0f);
    EXPECT_FLOAT_EQ(map.brushes[2].slope_height, 64.0f);
    ASSERT_EQ(map.terrorist_spawns.size(), 1u);
    EXPECT_TRUE(map.terrorist_spawns[0].terrorist);
    EXPECT_FLOAT_EQ(map.terrorist_spawns[0].angle, 90.0f);
    ASSERT_EQ(map.counter_terrorist_spawns.size(), 1u);
    ASSERT_EQ(map.bombsites.size(), 2u);
    EXPECT_EQ(map.bombsites[0].property, "A");
    EXPECT_EQ(map.bombsites[1].property, "B");
    ASSERT_EQ(map.buyzones.size(), 1u);
    ASSERT_EQ(map.lights.size(), 1u);
    EXPECT_FLOAT_EQ(map.lights[0].position.z, 3.0f);
}

TEST_F(WmapLoaderTest, RejectsWrongFormat) {
    write(R"({"format":"something-else","version":1,"objects":[]})");
    ose::maps::RuntimeMap map;
    std::string error;

    EXPECT_FALSE(ose::maps::load_runtime_map(path_.string(), map, error));
    EXPECT_NE(error.find("Wrench"), std::string::npos);
}

TEST_F(WmapLoaderTest, RejectsUnsupportedVersion) {
    write(R"({"format":"openstrike-wmap","version":99,"objects":[]})");
    ose::maps::RuntimeMap map;
    std::string error;

    EXPECT_FALSE(ose::maps::load_runtime_map(path_.string(), map, error));
    EXPECT_NE(error.find("version"), std::string::npos);
}

TEST_F(WmapLoaderTest, ReportsMissingFile) {
    ose::maps::RuntimeMap map;
    std::string error;

    EXPECT_FALSE(ose::maps::load_runtime_map(path_.string(), map, error));
    EXPECT_NE(error.find("cannot open"), std::string::npos);
}

TEST_F(WmapLoaderTest, LoadsPracticeBotSpawnsWithoutBombsites) {
    write(R"({
  "format": "openstrike-wmap",
  "version": 2,
  "name": "aim_test",
  "objects": [
    {"kind": "brush", "x": -100, "y": -100, "z": -8, "w": 200, "d": 200, "h": 8},
    {"kind": "terrorist_spawn", "x": 0, "y": 0, "z": 0},
    {"kind": "counter_terrorist_spawn", "x": 0, "y": 32, "z": 0},
    {"kind": "bot_spawn", "x": 64, "y": 8, "z": 128, "angle": 180, "property": "strafe"},
    {"kind": "bot_spawn", "x": 96, "y": -8, "z": 0},
    {"kind": "bot_spawn", "x": 96, "y": 40, "z": 0, "property": "teleport"}
  ]
})");
    ose::maps::RuntimeMap map;
    std::string error;

    ASSERT_TRUE(ose::maps::load_runtime_map(path_.string(), map, error)) << error;
    ASSERT_EQ(map.bot_spawns.size(), 3u);
    EXPECT_FLOAT_EQ(map.bot_spawns[0].position.z, 128.0f);
    EXPECT_FLOAT_EQ(map.bot_spawns[0].angle, 180.0f);
    EXPECT_EQ(map.bot_spawns[0].motion, "strafe");
    EXPECT_EQ(map.bot_spawns[1].motion, "static");
    EXPECT_EQ(map.bot_spawns[2].motion, "static"); // unknown motion falls back to static
    for (const std::string& issue : ose::maps::validate_runtime_map(map)) {
        EXPECT_EQ(issue.find("bombsite"), std::string::npos) << issue;
    }
}

TEST(WmapValidation, OnlyPracticeMapsSkipBombsites) {
    ose::maps::RuntimeMap map;
    map.brushes.push_back({});
    map.brushes.back().box = {{0.0f, 0.0f, 0.0f}, {64.0f, 64.0f, 8.0f}};
    map.terrorist_spawns.push_back({});
    map.counter_terrorist_spawns.push_back({});

    const auto has_bombsite_issue = [&] {
        for (const std::string& issue : ose::maps::validate_runtime_map(map)) {
            if (issue.find("bombsite") != std::string::npos) {
                return true;
            }
        }
        return false;
    };
    map.name = "de_test";
    EXPECT_TRUE(has_bombsite_issue());
    map.name = "wrench_map"; // unprefixed maps are still validated as competitive
    EXPECT_TRUE(has_bombsite_issue());
    map.name = "aim_test";
    EXPECT_FALSE(has_bombsite_issue());
    EXPECT_FALSE(ose::maps::is_practice_map("surf_test", false));
    EXPECT_FALSE(ose::maps::is_practice_map("kz_test", false));
    map.name = "custom_range";
    map.bot_spawns.push_back({});
    EXPECT_FALSE(has_bombsite_issue());
}

// The reproducible renderer benchmark scene must stay loadable and practice-ready.
TEST(WmapLoader, RenderBenchMapIsPracticeReady) {
    ose::maps::RuntimeMap map;
    std::string error;
    const std::string path = std::string{OS_SOURCE_DIR} + "/assets/maps/render_bench.wmap";
    ASSERT_TRUE(ose::maps::load_runtime_map(path, map, error)) << error;
    EXPECT_EQ(map.name, "render_bench");
    EXPECT_EQ(map.bot_spawns.size(), 4u);
    EXPECT_EQ(map.lights.size(), 2u);
    EXPECT_FALSE(map.terrorist_spawns.empty());
    EXPECT_GE(map.brushes.size(), 13u);
    EXPECT_TRUE(ose::maps::is_practice_map(map.name, !map.bot_spawns.empty()));
    EXPECT_TRUE(ose::maps::validate_runtime_map(map).empty());
    for (const ose::maps::MapBrush& brush : map.brushes) {
        EXPECT_GE(ose::material_layer_index(brush.material), 0) << brush.material;
    }
}

} // namespace