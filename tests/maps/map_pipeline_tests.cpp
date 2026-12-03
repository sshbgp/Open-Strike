#include "game/maps/animation_state_machine.h"
#include "game/maps/asset_validation.h"
#include "game/maps/bsp.h"
#include "game/maps/gltf_loader.h"
#include "game/maps/map_geometry.h"
#include "game/maps/player_model.h"
#include "game/maps/skinned_gltf.h"
#include "game/maps/trenchbroom_import.h"
#include "game/maps/wmap_loader.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

[[nodiscard]] std::vector<ose::Plane> box_planes(const ose::Aabb& box) {
    return {{{1.0f, 0.0f, 0.0f}, box.max.x}, {{-1.0f, 0.0f, 0.0f}, -box.min.x},
            {{0.0f, 1.0f, 0.0f}, box.max.y}, {{0.0f, -1.0f, 0.0f}, -box.min.y},
            {{0.0f, 0.0f, 1.0f}, box.max.z}, {{0.0f, 0.0f, -1.0f}, -box.min.z}};
}

constexpr const char* kMap = R"({
"classname" "worldspawn"
{
( -64 -64 -64 ) ( -64 -64 -63 ) ( -64 -63 -64 ) "concrete" 0 0 0 1 1
( 64 -64 -64 ) ( 64 -63 -64 ) ( 64 -64 -63 ) "concrete" 0 0 0 1 1
( -64 -64 -64 ) ( -63 -64 -64 ) ( -64 -64 -63 ) "concrete" 0 0 0 1 1
( -64 64 -64 ) ( -64 64 -63 ) ( -63 64 -64 ) "concrete" 0 0 0 1 1
( -64 -64 -64 ) ( -64 -63 -64 ) ( -63 -64 -64 ) "concrete" 0 0 0 1 1
( -64 -64 64 ) ( -63 -64 64 ) ( -64 -63 64 ) "concrete" 0 0 0 1 1
}
}
{
"classname" "info_player_terrorist"
"origin" "0 0 32"
"angle" "90"
}
{
"classname" "func_bomb_target"
"site" "B"
{
( 128 128 0 ) ( 128 128 1 ) ( 128 129 0 ) "brick" 0 0 0 1 1
( 192 128 0 ) ( 192 129 0 ) ( 192 128 1 ) "brick" 0 0 0 1 1
( 128 128 0 ) ( 129 128 0 ) ( 128 128 1 ) "brick" 0 0 0 1 1
( 128 192 0 ) ( 128 192 1 ) ( 129 192 0 ) "brick" 0 0 0 1 1
( 128 128 0 ) ( 128 129 0 ) ( 129 128 0 ) "brick" 0 0 0 1 1
( 128 128 128 ) ( 129 128 128 ) ( 128 129 128 ) "brick" 0 0 0 1 1
}
}
)";

class MapPipelineTest : public testing::Test {
  protected:
    void SetUp() override {
        const auto* info = testing::UnitTest::GetInstance()->current_test_info();
        dir_ = std::filesystem::temp_directory_path() /
               ("openstrike_map_pipeline_" + std::string{info->name()});
        std::filesystem::remove_all(dir_);
        std::filesystem::create_directories(dir_);
    }

    void TearDown() override {
        std::error_code ignored;
        std::filesystem::remove_all(dir_, ignored);
    }

    void write(const std::string& name, const std::string& contents) {
        std::ofstream out{dir_ / name, std::ios::binary};
        out << contents;
    }

    std::filesystem::path dir_;
};

TEST_F(MapPipelineTest, BuildsFacesNormalsUvsAndLighting) {
    ose::maps::RuntimeMap map;
    ose::maps::MapBrush brush;
    brush.box = {{-32.0f, -32.0f, 0.0f}, {32.0f, 32.0f, 64.0f}};
    brush.material = "crate";
    map.brushes.push_back(brush);
    ose::maps::MapLight light;
    light.position = {0.0f, 0.0f, 128.0f};
    light.radius = 512.0f;
    map.lights.push_back(light);

    const ose::maps::GeometryMesh geometry = ose::maps::build_map_geometry(map);
    const std::vector<ose::maps::GeometryChunk> chunks = ose::maps::build_map_chunks(map);
    ASSERT_EQ(chunks.size(), 1u);
    EXPECT_FLOAT_EQ(chunks[0].bounds.max.z, 64.0f);
    ASSERT_EQ(geometry.vertices.size(), 24u);
    ASSERT_EQ(geometry.indices.size(), 36u);
    EXPECT_GT(geometry.vertices[0].color.x, 0.1f);
    EXPECT_TRUE(std::isfinite(geometry.vertices[0].u));
    EXPECT_FLOAT_EQ(geometry.vertices[0].normal.z, 1.0f);
    EXPECT_GT(ose::maps::material_info("brick").color.x, ose::maps::material_info("metal").color.x);
}

TEST_F(MapPipelineTest, ImportsTrenchBroomEntitiesAndBrushBounds) {
    write("arena.map", kMap);
    ose::maps::RuntimeMap map;
    std::string error;

    ASSERT_TRUE(ose::maps::load_trenchbroom_map((dir_ / "arena.map").string(), map, error))
        << error;
    EXPECT_EQ(map.name, "arena");
    ASSERT_EQ(map.brushes.size(), 1u);
    EXPECT_FLOAT_EQ(map.brushes[0].box.min.x, -64.0f);
    EXPECT_FLOAT_EQ(map.brushes[0].box.max.z, 64.0f);
    ASSERT_EQ(map.brushes[0].planes.size(), 6u);
    bool found_top = false;
    for (const ose::Plane& plane : map.brushes[0].planes) {
        if (plane.normal.z > 0.99f && std::abs(plane.distance - 64.0f) < 0.01f) {
            found_top = true;
        }
    }
    EXPECT_TRUE(found_top);
    ASSERT_EQ(map.terrorist_spawns.size(), 1u);
    EXPECT_FLOAT_EQ(map.terrorist_spawns[0].position.z, 32.0f);
    ASSERT_EQ(map.bombsites.size(), 1u);
    EXPECT_EQ(map.bombsites[0].property, "B");
}

TEST_F(MapPipelineTest, SavesAndReloadsRuntimeMap) {
    write("arena.map", kMap);
    ose::maps::RuntimeMap imported;
    std::string error;
    ASSERT_TRUE(ose::maps::load_trenchbroom_map((dir_ / "arena.map").string(), imported, error))
        << error;
    ASSERT_TRUE(ose::maps::save_runtime_map((dir_ / "arena.wmap").string(), imported, error))
        << error;

    ose::maps::RuntimeMap loaded;
    ASSERT_TRUE(ose::maps::load_runtime_map((dir_ / "arena.wmap").string(), loaded, error))
        << error;
    EXPECT_EQ(loaded.name, imported.name);
    EXPECT_EQ(loaded.brushes.size(), imported.brushes.size());
    EXPECT_EQ(loaded.terrorist_spawns.size(), imported.terrorist_spawns.size());
    EXPECT_EQ(loaded.bombsites.size(), imported.bombsites.size());
    ASSERT_EQ(loaded.brushes.size(), 1u);
    ASSERT_EQ(loaded.brushes[0].planes.size(), imported.brushes[0].planes.size());
    for (const ose::Plane& plane : loaded.brushes[0].planes) {
        EXPECT_TRUE(ose::is_finite(plane.normal));
        EXPECT_TRUE(std::isfinite(plane.distance));
    }
}

TEST_F(MapPipelineTest, RendersConvexBrushFaces) {
    ose::maps::RuntimeMap map;
    ose::maps::MapBrush brush;
    brush.box = {{-32.0f, -32.0f, 0.0f}, {32.0f, 32.0f, 64.0f}};
    brush.planes = box_planes(brush.box);
    brush.material = "dev_grey";
    map.brushes.push_back(brush);

    const ose::maps::GeometryMesh geometry = ose::maps::build_map_geometry(map);
    ASSERT_EQ(geometry.vertices.size(), 24u);
    ASSERT_EQ(geometry.indices.size(), 36u);
    float min_x = geometry.vertices.front().position.x;
    float max_z = geometry.vertices.front().position.z;
    for (const ose::maps::GeometryVertex& vertex : geometry.vertices) {
        min_x = std::min(min_x, vertex.position.x);
        max_z = std::max(max_z, vertex.position.z);
        EXPECT_NEAR(ose::length(vertex.normal), 1.0f, 0.001f);
    }
    EXPECT_FLOAT_EQ(min_x, -32.0f);
    EXPECT_FLOAT_EQ(max_z, 64.0f);
    for (const std::uint32_t index : geometry.indices) {
        EXPECT_LT(index, geometry.vertices.size());
    }
}

TEST_F(MapPipelineTest, LoadsGltfTriangle) {
    const std::array<float, 9> positions{-1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    const std::array<std::uint16_t, 3> indices{0, 1, 2};
    {
        std::ofstream bin{dir_ / "tri.bin", std::ios::binary};
        bin.write(reinterpret_cast<const char*>(positions.data()),
                  static_cast<std::streamsize>(sizeof(positions)));
        bin.write(reinterpret_cast<const char*>(indices.data()),
                  static_cast<std::streamsize>(sizeof(indices)));
    }
    write("tri.gltf", R"({
  "asset": {"version": "2.0"},
  "scene": 0,
  "scenes": [{"nodes": [0]}],
  "nodes": [{"mesh": 0}],
  "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1}]}],
  "buffers": [{"uri": "tri.bin", "byteLength": 42}],
  "bufferViews": [
    {"buffer": 0, "byteOffset": 0, "byteLength": 36},
    {"buffer": 0, "byteOffset": 36, "byteLength": 6}
  ],
  "accessors": [
    {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
    {"bufferView": 1, "componentType": 5123, "count": 3, "type": "SCALAR"}
  ]
})");

    ose::maps::GeometryMesh mesh;
    std::string error;
    ASSERT_TRUE(ose::maps::load_gltf_mesh((dir_ / "tri.gltf").string(), mesh, error)) << error;
    ASSERT_EQ(mesh.vertices.size(), 3u);
    ASSERT_EQ(mesh.indices.size(), 3u);
    EXPECT_FLOAT_EQ(mesh.vertices[0].position.x, -1.0f);
    EXPECT_FLOAT_EQ(mesh.vertices[2].position.z, 1.0f);
}

TEST_F(MapPipelineTest, AssetValidationAcceptsBundledAssets) {
#ifdef OS_SOURCE_DIR
    const std::filesystem::path previous = std::filesystem::current_path();
    std::filesystem::current_path(OS_SOURCE_DIR);
    ose::maps::AssetValidationReport report;
    ose::maps::validate_asset_tree(std::filesystem::path{OS_SOURCE_DIR} / "assets", report);
    std::filesystem::current_path(previous);
    EXPECT_TRUE(report.ok()) << (report.issues.empty() ? "" : report.issues.front().message);
    EXPECT_GT(report.scanned, 40u);
#else
    GTEST_SKIP() << "OS_SOURCE_DIR is not defined";
#endif
}

TEST_F(MapPipelineTest, AssetValidationRejectsCorruptModelAndMissingProp) {
    write("bad.glb", "not a valid glb");
    ose::maps::AssetValidationReport model_report;
    ose::maps::validate_asset_file(dir_ / "bad.glb", model_report);
    EXPECT_FALSE(model_report.ok());
    ASSERT_FALSE(model_report.issues.empty());
    EXPECT_NE(model_report.issues.front().message.find("parse"), std::string::npos);

    write("missing_prop.wprefab", R"({
  "format": "openstrike-wmap",
  "version": 2,
  "name": "missing_prop",
  "objects": [
    {"kind": "prop_static", "name": "missing", "model": "assets/models/does_not_exist.glb"}
  ]
})");
    ose::maps::AssetValidationReport map_report;
    ose::maps::validate_asset_file(dir_ / "missing_prop.wprefab", map_report);
    EXPECT_FALSE(map_report.ok());
}

TEST_F(MapPipelineTest, ResolvesMaterialPathsAndCombatResistance) {
    const ose::maps::MaterialInfo by_name = ose::maps::material_info("brick");
    const ose::maps::MaterialInfo by_path = ose::maps::material_info("assets/materials/brick.jpg");
    EXPECT_FLOAT_EQ(by_name.color.x, by_path.color.x);
    EXPECT_FLOAT_EQ(by_name.color.y, by_path.color.y);
    EXPECT_GT(ose::maps::combat_resistance("metal"), ose::maps::combat_resistance("wood"));
    EXPECT_GT(ose::maps::combat_resistance("concrete"), ose::maps::combat_resistance("glass"));
}

TEST_F(MapPipelineTest, CompilesAndLoadsOriginalBsp) {
    write("bsp_source.wmap", R"({
  "format": "openstrike-wmap",
  "version": 2,
  "name": "bsp_test",
  "author": "test",
  "objects": [
    {"kind": "brush", "name": "floor", "x": -64, "y": -64, "z": -16, "w": 128, "d": 128,
     "h": 16, "material": "concrete"},
    {"kind": "terrorist_spawn", "x": 0, "y": -32, "z": 0, "angle": 90},
    {"kind": "counter_terrorist_spawn", "x": 0, "y": 32, "z": 0, "angle": 270},
    {"kind": "bombsite_a", "x": -48, "y": -48, "z": 0, "w": 32, "d": 32, "h": 32},
    {"kind": "bombsite_b", "x": 16, "y": 16, "z": 0, "w": 32, "d": 32, "h": 32},
    {"kind": "buyzone", "x": -48, "y": -48, "z": 0, "w": 96, "d": 96, "h": 64,
     "property": "both"}
  ]
})");
    std::string error;
    ASSERT_TRUE(ose::maps::compile_bsp_file((dir_ / "bsp_source.wmap").string(),
                                            (dir_ / "bsp_source.bsp").string(), error))
        << error;

    ose::maps::RuntimeMap loaded;
    ASSERT_TRUE(ose::maps::load_runtime_map((dir_ / "bsp_source.bsp").string(), loaded, error))
        << error;
    EXPECT_EQ(loaded.name, "bsp_test");
    ASSERT_EQ(loaded.brushes.size(), 1u);
    ASSERT_EQ(loaded.bombsites.size(), 2u);
    EXPECT_EQ(loaded.buyzones.size(), 1u);

    ose::maps::BspInfo info;
    std::string payload;
    ASSERT_TRUE(
        ose::maps::load_bsp_payload((dir_ / "bsp_source.bsp").string(), payload, info, error))
        << error;
    EXPECT_EQ(info.version, 1u);
    EXPECT_GT(info.node_count, 0u);
    EXPECT_EQ(info.brush_index_count, 1u);

    std::vector<uint8_t> corrupt;
    {
        std::ifstream in{dir_ / "bsp_source.bsp", std::ios::binary};
        corrupt.assign(std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{});
    }
    ASSERT_FALSE(corrupt.empty());
    corrupt.back() ^= 0xFF;
    {
        std::ofstream out{dir_ / "corrupt.bsp", std::ios::binary};
        out.write(reinterpret_cast<const char*>(corrupt.data()),
                  static_cast<std::streamsize>(corrupt.size()));
    }
    ose::maps::RuntimeMap rejected;
    EXPECT_FALSE(ose::maps::load_runtime_map((dir_ / "corrupt.bsp").string(), rejected, error));
    EXPECT_NE(error.find("checksum"), std::string::npos);
}

TEST_F(MapPipelineTest, ValidatesRuntimeMapRequirements) {
    ose::maps::RuntimeMap map;
    EXPECT_EQ(ose::maps::validate_runtime_map(map).size(), 4u);

    ose::maps::MapBrush brush;
    brush.box = {{0.0f, 0.0f, 0.0f}, {64.0f, 64.0f, 64.0f}};
    map.brushes.push_back(brush);
    ose::maps::MapSpawn spawn;
    spawn.position = {1.0f, 1.0f, 0.0f};
    map.terrorist_spawns.push_back(spawn);
    map.counter_terrorist_spawns.push_back(spawn);
    ose::maps::MapZone site;
    site.box = {{0.0f, 0.0f, 0.0f}, {32.0f, 32.0f, 32.0f}};
    map.bombsites.push_back(site);
    EXPECT_TRUE(ose::maps::validate_runtime_map(map).empty());
}

TEST(AnimationStateMachine, ChoosesStatesAndCrossfades) {
    ose::maps::AnimationStateMachine machine{0.1f};
    ose::maps::AnimationContext context;
    machine.update(context, 0.016f);
    EXPECT_EQ(machine.state(), ose::maps::AnimationState::idle);
    EXPECT_EQ(machine.blend(), 1.0f);

    context.firing = true;
    machine.update(context, 0.016f);
    EXPECT_EQ(machine.state(), ose::maps::AnimationState::fire);
    EXPECT_EQ(machine.previous_state(), ose::maps::AnimationState::idle);
    EXPECT_LT(machine.blend(), 1.0f);
    machine.update(context, 0.2f);
    EXPECT_EQ(machine.blend(), 1.0f);

    context.firing = false;
    context.grounded = false;
    context.vertical_speed = 100.0f;
    machine.update(context, 0.016f);
    EXPECT_EQ(machine.state(), ose::maps::AnimationState::jump);
    context.vertical_speed = -100.0f;
    machine.update(context, 0.016f);
    EXPECT_EQ(machine.state(), ose::maps::AnimationState::fall);

    context.grounded = true;
    context.ducking = 1.0f;
    context.horizontal_speed = 0.0f;
    machine.update(context, 0.016f);
    EXPECT_EQ(machine.state(), ose::maps::AnimationState::crouch_idle);
    context.horizontal_speed = 50.0f;
    machine.update(context, 0.016f);
    EXPECT_EQ(machine.state(), ose::maps::AnimationState::crouch_walk);

    context.ducking = 0.0f;
    context.horizontal_speed = 200.0f;
    machine.update(context, 0.016f);
    EXPECT_EQ(machine.state(), ose::maps::AnimationState::run);

    context.dead = true;
    machine.update(context, 0.016f);
    EXPECT_EQ(machine.state(), ose::maps::AnimationState::death);
}

TEST(PlayerModel, BuildsBlockoutSkeletonAndAnimatedPalette) {
    const ose::maps::SkinnedModel model = ose::maps::make_blockout_player_model();
    EXPECT_GE(model.vertices.size(), 100u);
    EXPECT_FALSE(model.indices.empty());
    EXPECT_EQ(model.joints.size(), 12u);
    EXPECT_GE(ose::maps::find_joint(model, "weapon_socket"), 0);
    EXPECT_GE(ose::maps::find_joint(model, "hand_right"), 0);
    EXPECT_EQ(ose::maps::find_joint(model, "missing_socket"), -1);
    ASSERT_GE(model.clips.size(), 2u);

    const auto bind = ose::maps::sample_skin_palette(model, -1, 0.0f);
    const auto run = ose::maps::sample_skin_palette(model, 1, 0.2f);
    ASSERT_EQ(bind.size(), model.joints.size());
    ASSERT_EQ(run.size(), model.joints.size());
    bool differs = false;
    for (std::size_t joint = 0; joint < bind.size(); ++joint) {
        for (std::size_t i = 0; i < 16; ++i) {
            if (std::abs(bind[joint][i] - run[joint][i]) > 1.0e-4f) {
                differs = true;
            }
        }
    }
    EXPECT_TRUE(differs);

    const auto blended = ose::maps::blend_skin_palettes(bind, run, 0.5f);
    ASSERT_EQ(blended.size(), bind.size());
    EXPECT_TRUE(std::isfinite(blended.front().front()));

    const auto bind_bones = ose::maps::sample_bone_world_matrices(model, -1, 0.0f);
    const auto run_bones = ose::maps::sample_bone_world_matrices(model, 1, 0.2f);
    ASSERT_EQ(bind_bones.size(), model.joints.size());
    ASSERT_EQ(run_bones.size(), model.joints.size());
    const int socket = ose::maps::find_joint(model, "weapon_socket");
    ASSERT_GE(socket, 0);
    bool socket_moves = false;
    for (std::size_t i = 0; i < 16; ++i) {
        if (std::abs(bind_bones[static_cast<std::size_t>(socket)][i] -
                     run_bones[static_cast<std::size_t>(socket)][i]) > 1.0e-4f) {
            socket_moves = true;
        }
    }
    EXPECT_TRUE(socket_moves);
}

TEST(SkinnedGltf, LoadsAndSamplesGeneratedViewmodel) {
#ifdef OS_SOURCE_DIR
    const std::filesystem::path path =
        std::filesystem::path{OS_SOURCE_DIR} / "assets" / "models" / "vm_knife.glb";
    ose::maps::SkinnedModel model;
    std::string error;
    ASSERT_TRUE(ose::maps::load_skinned_gltf(path.string(), model, error)) << error;
    EXPECT_GT(model.vertices.size(), 20u);
    EXPECT_GE(model.clips.size(), 3u);
    EXPECT_FALSE(model.joints.empty());

    ose::maps::GeometryMesh bind;
    ose::maps::sample_skinned_model(model, -1, 0.0f, bind);
    ASSERT_EQ(bind.vertices.size(), model.vertices.size());
    EXPECT_TRUE(std::isfinite(bind.vertices.front().position.x));

    ose::maps::GeometryMesh posed;
    ose::maps::sample_skinned_model(model, 1, 0.05f, posed);
    ASSERT_EQ(posed.vertices.size(), bind.vertices.size());
#else
    GTEST_SKIP() << "OS_SOURCE_DIR is not defined";
#endif
}

} // namespace

TEST(GltfAssets, LoadsExternalCc0WeaponModels) {
#ifdef OS_SOURCE_DIR
    for (const char* name : {"m9_bayonet_cc0.glb", "ak47_quaternius_cc0.glb"}) {
        const std::filesystem::path path =
            std::filesystem::path{OS_SOURCE_DIR} / "assets" / "models" / "external" / name;
        ose::maps::GeometryMesh mesh;
        std::string error;
        ASSERT_TRUE(ose::maps::load_gltf_mesh(path.string(), mesh, error)) << name << ": " << error;
        EXPECT_FALSE(mesh.vertices.empty()) << name;
        EXPECT_FALSE(mesh.indices.empty()) << name;
    }
#else
    GTEST_SKIP() << "OS_SOURCE_DIR is not defined";
#endif
}

TEST(SkinnedGltf, LoadsCombinedCc0Viewmodels) {
#ifdef OS_SOURCE_DIR
    for (const char* name : {"vm_m9.glb", "vm_ak47.glb", "vm_knife.glb"}) {
        const std::filesystem::path path =
            std::filesystem::path{OS_SOURCE_DIR} / "assets" / "models" / name;
        ose::maps::SkinnedModel model;
        std::string error;
        ASSERT_TRUE(ose::maps::load_skinned_gltf(path.string(), model, error))
            << name << ": " << error;
        EXPECT_GT(model.vertices.size(), 100u) << name;
        EXPECT_GE(model.clips.size(), 3u) << name;
        for (const std::uint32_t index : model.indices) {
            ASSERT_LT(index, model.vertices.size()) << name;
        }
        ose::maps::GeometryMesh mesh;
        ose::maps::sample_skinned_model(model, 0, 0.1f, mesh);
        EXPECT_EQ(mesh.vertices.size(), model.vertices.size()) << name;
    }
#else
    GTEST_SKIP() << "OS_SOURCE_DIR is not defined";
#endif
}
