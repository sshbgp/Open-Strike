#include "game/maps/wmap_loader.h"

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

} // namespace