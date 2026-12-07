#include "game/maps/animation_state_machine.h"
#include "game/maps/asset_validation.h"
#include "game/maps/bsp.h"
#include "game/maps/gltf_loader.h"
#include "game/maps/map_geometry.h"
#include "game/maps/player_model.h"
#include "game/maps/ragdoll.h"
#include "game/maps/skinned_gltf.h"
#include "game/maps/trenchbroom_import.h"
#include "game/maps/viewmodel_animator.h"
#include "game/maps/wmap_loader.h"

#include <gtest/gtest.h>

#include <tuple>

#include <algorithm>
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

TEST_F(MapPipelineTest, SlopeChunkBoundsCoverTheRaisedWedge) {
    ose::maps::RuntimeMap map;
    ose::maps::MapBrush brush;
    brush.box = {{0.0f, 0.0f, 0.0f}, {64.0f, 64.0f, 16.0f}};
    brush.slope_height = 32.0f;
    brush.material = "floor";
    map.brushes.push_back(brush);
    const std::vector<ose::maps::GeometryChunk> chunks = ose::maps::build_map_chunks(map);
    ASSERT_EQ(chunks.size(), 1u);
    EXPECT_FLOAT_EQ(chunks[0].bounds.max.z, 48.0f);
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

    // Firing plays on the upper-body layer; the legs keep their movement state.
    context.firing = true;
    context.horizontal_speed = 200.0f;
    machine.update(context, 0.016f);
    EXPECT_EQ(machine.state(), ose::maps::AnimationState::run);
    EXPECT_EQ(machine.upper_state(), ose::maps::AnimationState::fire);
    EXPECT_GT(machine.upper_weight(), 0.0f);
    EXPECT_LT(machine.upper_weight(), 1.0f);
    machine.update(context, 0.2f);
    EXPECT_EQ(machine.upper_weight(), 1.0f);
    context.firing = false;
    context.reloading = true;
    machine.update(context, 0.016f);
    EXPECT_EQ(machine.upper_state(), ose::maps::AnimationState::reload);
    EXPECT_FLOAT_EQ(machine.upper_time(), 0.016f);
    context.reloading = false;
    machine.update(context, 0.2f);
    EXPECT_EQ(machine.upper_weight(), 0.0f);
    EXPECT_EQ(machine.upper_state(), ose::maps::AnimationState::idle);
    context.horizontal_speed = 0.0f;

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

} // namespace

// The starter content built by tools/blender/build_defaults.py must load with everything the
// client relies on: all animation states, the weapon socket, and every default weapon model.
TEST(DefaultContent, MannequinWeaponsAndMapLoad) {
#ifdef OS_SOURCE_DIR
    const std::string root = OS_SOURCE_DIR;
    ose::maps::SkinnedModel mannequin;
    std::string error;
    ASSERT_TRUE(ose::maps::load_skinned_gltf(root + "/assets/models/characters/default.glb",
                                             mannequin, error))
        << error;
    EXPECT_LE(mannequin.joints.size(), 64u);
    EXPECT_GE(ose::maps::find_joint(mannequin, "weapon_socket"), 0);
    for (const char* clip : {"idle", "walk", "run", "crouch_idle", "crouch_walk", "jump", "fall",
                             "land", "death", "fire", "reload"}) {
        bool found = false;
        for (const auto& c : mannequin.clips) {
            found = found || c.name == clip;
        }
        EXPECT_TRUE(found) << clip;
    }
    for (const char* id : {"rifle", "shotgun", "usp_s", "glock17", "awp", "m9_bayonet", "butterfly",
                           "smg", "lmg", "zeus"}) {
        for (const char* folder : {"weapons", "viewmodels"}) {
            ose::maps::GeometryMesh mesh;
            EXPECT_TRUE(ose::maps::load_gltf_mesh(
                root + "/assets/models/" + folder + "/" + id + ".glb", mesh, error))
                << folder << "/" << id << ": " << error;
            EXPECT_FALSE(mesh.vertices.empty());
        }
    }
    ose::maps::RuntimeMap map;
    EXPECT_TRUE(ose::maps::load_runtime_map(root + "/assets/maps/default.wmap", map, error))
        << error;
    EXPECT_FALSE(map.terrorist_spawns.empty());
    EXPECT_FALSE(map.counter_terrorist_spawns.empty());
#endif
}

TEST(DefaultContent, ValidatorRejectsUnskinnedCharacter) {
#ifdef OS_SOURCE_DIR
    const std::filesystem::path root = OS_SOURCE_DIR;
    const std::filesystem::path dir = root / "build" / "validator_test" / "characters";
    std::filesystem::create_directories(dir);
    std::filesystem::copy_file(root / "assets/models/weapons/rifle.glb", dir / "bad.glb",
                               std::filesystem::copy_options::overwrite_existing);
    ose::maps::AssetValidationReport bad;
    ose::maps::validate_asset_file(dir / "bad.glb", bad);
    EXPECT_FALSE(bad.ok());
    ose::maps::AssetValidationReport good;
    ose::maps::validate_asset_file(root / "assets/models/characters/default.glb", good);
    EXPECT_TRUE(good.ok()) << (good.issues.empty() ? "" : good.issues.front().message);
#endif
}

// The animated rifle viewmodel (tools/blender/build_defaults.py) must load as a rig with every
// viewmodel clip, and its reload must actually move the pose.
TEST(DefaultContent, AnimatedRifleViewmodelPlaysClips) {
#ifdef OS_SOURCE_DIR
    ose::maps::SkinnedModel rig;
    std::string error;
    ASSERT_TRUE(ose::maps::load_skinned_gltf(
        std::string{OS_SOURCE_DIR} + "/assets/models/viewmodels/rifle.glb", rig, error))
        << error;
    const auto clips = ose::maps::find_viewmodel_clips(rig);
    for (std::size_t i = 0; i < ose::maps::kCoreViewmodelActions; ++i) {
        EXPECT_GE(clips.index[i], 0) << ose::maps::kViewmodelClipNames[i];
    }
    const int reload = clips[ose::maps::ViewmodelAction::reload];
    ASSERT_GE(reload, 0);
    const auto start = ose::maps::sample_skin_palette(rig, reload, 0.0f);
    const auto middle = ose::maps::sample_skin_palette(rig, reload, 0.8f);
    ASSERT_EQ(start.size(), middle.size());
    float difference = 0.0f;
    for (std::size_t j = 0; j < start.size(); ++j) {
        for (std::size_t k = 0; k < 16; ++k) {
            difference = std::max(difference, std::abs(start[j][k] - middle[j][k]));
        }
    }
    EXPECT_GT(difference, 0.05f);
#endif
}

// The pump shotgun rig: its fore-end has its own bone and the fire clip racks it.
TEST(DefaultContent, AnimatedShotgunViewmodelRacksPump) {
#ifdef OS_SOURCE_DIR
    ose::maps::SkinnedModel rig;
    std::string error;
    ASSERT_TRUE(ose::maps::load_skinned_gltf(
        std::string{OS_SOURCE_DIR} + "/assets/models/viewmodels/shotgun.glb", rig, error))
        << error;
    const auto clips = ose::maps::find_viewmodel_clips(rig);
    const int fire = clips[ose::maps::ViewmodelAction::fire];
    ASSERT_GE(fire, 0);
    EXPECT_GE(clips[ose::maps::ViewmodelAction::reload], 0);
    const int pump = ose::maps::find_joint(rig, "pump");
    ASSERT_GE(pump, 0);
    const auto rest = ose::maps::sample_skin_palette(rig, fire, 0.0f);
    const auto racked = ose::maps::sample_skin_palette(rig, fire, 12.0f / 30.0f);
    float moved = 0.0f;
    for (std::size_t k = 12; k < 15; ++k) {
        moved = std::max(moved, std::abs(rest[static_cast<std::size_t>(pump)][k] -
                                         racked[static_cast<std::size_t>(pump)][k]));
    }
    EXPECT_GT(moved, 0.03f);
#endif
}

// Pistol slide and sniper bolt each have a bone that the fire clip moves.
TEST(DefaultContent, PistolAndSniperRigsCycleOnFire) {
#ifdef OS_SOURCE_DIR
    for (const auto& [id, bone, frame] :
         {std::tuple{"usp_s", "slide", 1.0f}, std::tuple{"awp", "bolt", 25.0f}}) {
        ose::maps::SkinnedModel rig;
        std::string error;
        ASSERT_TRUE(ose::maps::load_skinned_gltf(
            std::string{OS_SOURCE_DIR} + "/assets/models/viewmodels/" + id + ".glb", rig, error))
            << error;
        const auto clips = ose::maps::find_viewmodel_clips(rig);
        for (std::size_t i = 0; i < ose::maps::kCoreViewmodelActions; ++i) {
            EXPECT_GE(clips.index[i], 0) << id << " " << ose::maps::kViewmodelClipNames[i];
        }
        const int joint = ose::maps::find_joint(rig, bone);
        ASSERT_GE(joint, 0) << id;
        const int fire = clips[ose::maps::ViewmodelAction::fire];
        const auto rest = ose::maps::sample_skin_palette(rig, fire, 0.0f);
        const auto moved = ose::maps::sample_skin_palette(rig, fire, frame / 30.0f);
        float delta = 0.0f;
        for (std::size_t k = 0; k < 16; ++k) {
            delta = std::max(delta, std::abs(rest[static_cast<std::size_t>(joint)][k] -
                                             moved[static_cast<std::size_t>(joint)][k]));
        }
        EXPECT_GT(delta, 0.02f) << id;
    }
#endif
}

[[nodiscard]] float longest_span(const ose::maps::GeometryMesh& mesh) {
    ose::Vec3 lo = mesh.vertices.front().position;
    ose::Vec3 hi = lo;
    for (const ose::maps::GeometryVertex& vertex : mesh.vertices) {
        lo.x = std::min(lo.x, vertex.position.x);
        lo.y = std::min(lo.y, vertex.position.y);
        lo.z = std::min(lo.z, vertex.position.z);
        hi.x = std::max(hi.x, vertex.position.x);
        hi.y = std::max(hi.y, vertex.position.y);
        hi.z = std::max(hi.z, vertex.position.z);
    }
    return std::max(hi.x - lo.x, std::max(hi.y - lo.y, hi.z - lo.z));
}

// The compact SMG is shorter than the rifle and the squad gun is longer. Neither file is the
// rifle mesh with a new name.
TEST(DefaultContent, SmgAndLmgHaveTheirOwnMeshes) {
#ifdef OS_SOURCE_DIR
    const std::string root = std::string{OS_SOURCE_DIR} + "/assets/models/";
    ose::maps::GeometryMesh rifle;
    ose::maps::GeometryMesh smg;
    ose::maps::GeometryMesh lmg;
    std::string error;
    ASSERT_TRUE(ose::maps::load_gltf_mesh(root + "weapons/rifle.glb", rifle, error)) << error;
    ASSERT_TRUE(ose::maps::load_gltf_mesh(root + "weapons/smg.glb", smg, error)) << error;
    ASSERT_TRUE(ose::maps::load_gltf_mesh(root + "weapons/lmg.glb", lmg, error)) << error;
    const float rifle_span = longest_span(rifle);
    EXPECT_LT(longest_span(smg), rifle_span * 0.75f);
    EXPECT_GT(longest_span(lmg), rifle_span * 1.05f);
    EXPECT_NE(smg.vertices.size(), rifle.vertices.size());
    EXPECT_NE(lmg.vertices.size(), rifle.vertices.size());

    ose::maps::GeometryMesh usp;
    ose::maps::GeometryMesh zeus;
    ASSERT_TRUE(ose::maps::load_gltf_mesh(root + "weapons/usp_s.glb", usp, error)) << error;
    ASSERT_TRUE(ose::maps::load_gltf_mesh(root + "weapons/zeus.glb", zeus, error)) << error;
    EXPECT_LT(longest_span(zeus), longest_span(usp) * 0.85f);
    EXPECT_NE(zeus.vertices.size(), usp.vertices.size());

    for (const char* id : {"smg", "lmg", "zeus"}) {
        ose::maps::SkinnedModel rig;
        ASSERT_TRUE(ose::maps::load_skinned_gltf(root + "viewmodels/" + id + ".glb", rig, error))
            << id << " " << error;
        const auto clips = ose::maps::find_viewmodel_clips(rig);
        for (std::size_t i = 0; i < ose::maps::kCoreViewmodelActions; ++i) {
            EXPECT_GE(clips.index[i], 0) << id << " " << ose::maps::kViewmodelClipNames[i];
        }
        const int bolt = ose::maps::find_joint(rig, "bolt");
        ASSERT_GE(bolt, 0) << id;
        const int fire = clips[ose::maps::ViewmodelAction::fire];
        const auto rest = ose::maps::sample_skin_palette(rig, fire, 0.0f);
        const auto moved = ose::maps::sample_skin_palette(rig, fire, 1.0f / 30.0f);
        float delta = 0.0f;
        for (std::size_t k = 0; k < 16; ++k) {
            delta = std::max(delta, std::abs(rest[static_cast<std::size_t>(bolt)][k] -
                                             moved[static_cast<std::size_t>(bolt)][k]));
        }
        EXPECT_GT(delta, 0.002f) << id;
    }

    for (const char* name : {"shot_smg.wav", "shot_lmg.wav", "shot_zeus.wav"}) {
        const std::filesystem::path path =
            std::filesystem::path{OS_SOURCE_DIR} / "assets" / "audio" / name;
        ose::maps::AssetValidationReport report;
        ose::maps::validate_asset_file(path, report);
        EXPECT_TRUE(report.ok()) << name;
    }
    std::ifstream smg_wav(std::filesystem::path{OS_SOURCE_DIR} / "assets" / "audio" /
                              "shot_smg.wav",
                          std::ios::binary);
    std::ifstream lmg_wav(std::filesystem::path{OS_SOURCE_DIR} / "assets" / "audio" /
                              "shot_lmg.wav",
                          std::ios::binary);
    const std::vector<char> smg_bytes((std::istreambuf_iterator<char>(smg_wav)), {});
    const std::vector<char> lmg_bytes((std::istreambuf_iterator<char>(lmg_wav)), {});
    EXPECT_GT(smg_bytes.size(), 44u);
    EXPECT_GT(lmg_bytes.size(), 44u);
    EXPECT_NE(smg_bytes, lmg_bytes);
    std::ifstream zeus_wav(std::filesystem::path{OS_SOURCE_DIR} / "assets" / "audio" /
                               "shot_zeus.wav",
                           std::ios::binary);
    const std::vector<char> zeus_bytes((std::istreambuf_iterator<char>(zeus_wav)), {});
    EXPECT_GT(zeus_bytes.size(), 44u);
    EXPECT_NE(zeus_bytes, smg_bytes);
#endif
}

// One-handed knife rig: draw, slash and inspect move the weapon bone; no reload clip needed.
TEST(DefaultContent, KnifeRigSlashes) {
#ifdef OS_SOURCE_DIR
    ose::maps::SkinnedModel rig;
    std::string error;
    ASSERT_TRUE(ose::maps::load_skinned_gltf(
        std::string{OS_SOURCE_DIR} + "/assets/models/viewmodels/m9_bayonet.glb", rig, error))
        << error;
    const auto clips = ose::maps::find_viewmodel_clips(rig);
    for (const auto action :
         {ose::maps::ViewmodelAction::idle, ose::maps::ViewmodelAction::draw,
          ose::maps::ViewmodelAction::fire, ose::maps::ViewmodelAction::inspect}) {
        EXPECT_GE(clips[action], 0);
    }
    const int weapon = ose::maps::find_joint(rig, "weapon");
    ASSERT_GE(weapon, 0);
    const int fire = clips[ose::maps::ViewmodelAction::fire];
    const auto rest = ose::maps::sample_skin_palette(rig, fire, 0.0f);
    const auto slash = ose::maps::sample_skin_palette(rig, fire, 7.0f / 30.0f);
    float delta = 0.0f;
    for (std::size_t k = 0; k < 16; ++k) {
        delta = std::max(delta, std::abs(rest[static_cast<std::size_t>(weapon)][k] -
                                         slash[static_cast<std::size_t>(weapon)][k]));
    }
    EXPECT_GT(delta, 0.1f);
#endif
}

TEST(AnimationStateMachine, RemoteActivityFromSnapshots) {
    ose::maps::RemoteWeaponActivity activity;
    activity.observe(2, 30, 0.0);
    EXPECT_FALSE(activity.firing(0.0));
    activity.observe(2, 29, 1.0); // a round left the magazine
    EXPECT_TRUE(activity.firing(1.1));
    EXPECT_FALSE(activity.firing(1.5));
    activity.observe(1, 20, 2.0); // switched weapon: not a shot even though ammo changed
    EXPECT_TRUE(activity.switching(2.1));
    EXPECT_FALSE(activity.firing(2.1));
    activity.observe(1, 20, 3.0);
    EXPECT_FALSE(activity.switching(3.0));
}

// Upper-body layering: legs keep the base clip, masked bones take the layer.
TEST(SkinnedModel, UpperBodyLayerOnlyMovesMaskedBones) {
#ifdef OS_SOURCE_DIR
    ose::maps::SkinnedModel model;
    std::string error;
    ASSERT_TRUE(ose::maps::load_skinned_gltf(
        std::string{OS_SOURCE_DIR} + "/assets/models/characters/default.glb", model, error))
        << error;
    const auto mask = ose::maps::upper_body_mask(model);
    int run = -1;
    int reload = -1;
    for (std::size_t i = 0; i < model.clips.size(); ++i) {
        run = model.clips[i].name == "run" ? static_cast<int>(i) : run;
        reload = model.clips[i].name == "reload" ? static_cast<int>(i) : reload;
    }
    ASSERT_GE(run, 0);
    ASSERT_GE(reload, 0);
    const int hand = ose::maps::find_joint(model, "hand_r");
    const int foot = ose::maps::find_joint(model, "foot_l");
    ASSERT_GE(hand, 0);
    ASSERT_GE(foot, 0);
    EXPECT_TRUE(mask[static_cast<std::size_t>(hand)]);
    EXPECT_FALSE(mask[static_cast<std::size_t>(foot)]);

    const float t = 0.3f;
    const auto base = ose::maps::sample_bone_world_matrices(model, run, t);
    const auto action = ose::maps::sample_bone_world_matrices(model, reload, 0.8f);
    const ose::maps::ClipLayer layer{reload, 0.8f, 1.0f, &mask};
    const auto mixed = ose::maps::sample_bone_world_matrices_layered(model, run, t, layer);
    const auto diff = [](const auto& a, const auto& b) {
        float d = 0.0f;
        for (std::size_t k = 0; k < 16; ++k) {
            d = std::max(d, std::abs(a[k] - b[k]));
        }
        return d;
    };
    const auto f = static_cast<std::size_t>(foot);
    const auto h = static_cast<std::size_t>(hand);
    EXPECT_LT(diff(mixed[f], base[f]), 1e-4f);  // legs keep running
    EXPECT_GT(diff(base[h], action[h]), 0.01f); // the clips really differ at the hand
    EXPECT_GT(diff(mixed[h], base[h]), 0.01f);  // the hand follows the reload
#endif
}

TEST(AnimationStateMachine, TurnsInPlaceWithPlantedFeet) {
    ose::maps::AnimationStateMachine machine{0.1f};
    ose::maps::AnimationContext context;
    machine.update(context, 0.016f);
    // Small look turn standing still: feet stay, the spine twists.
    context.facing_yaw_degrees = 40.0f;
    machine.update(context, 0.016f);
    EXPECT_FLOAT_EQ(machine.body_yaw(), 0.0f);
    EXPECT_NEAR(machine.aim_twist(), 40.0f, 1e-3f);
    EXPECT_EQ(machine.turning(), 0);
    // Past the limit the body shuffles round (to the left) until it faces the aim.
    context.facing_yaw_degrees = 120.0f;
    machine.update(context, 0.016f);
    EXPECT_EQ(machine.turning(), 1);
    for (int i = 0; i < 40; ++i) {
        machine.update(context, 0.016f);
    }
    EXPECT_EQ(machine.turning(), 0);
    EXPECT_NEAR(machine.body_yaw(), 120.0f, 2.5f);
    // Wraps the short way across +-180 and turns right.
    context.facing_yaw_degrees = 20.0f;
    machine.update(context, 0.016f);
    EXPECT_EQ(machine.turning(), -1);
    // Moving, the body follows the aim and strafing leans the body.
    context.horizontal_speed = 250.0f;
    context.move_angle_degrees = 90.0f;
    for (int i = 0; i < 60; ++i) {
        machine.update(context, 0.016f);
    }
    EXPECT_NEAR(machine.aim_twist(), 0.0f, 1.0f);
    EXPECT_GT(machine.lean(), 5.0f);
    // Taking damage flinches, then recovers.
    context.health = 70.0f;
    machine.update(context, 0.016f);
    EXPECT_FLOAT_EQ(machine.flinch(), 1.0f);
    machine.update(context, 0.3f);
    EXPECT_FLOAT_EQ(machine.flinch(), 0.0f);
}

TEST(AnimationStateMachine, TracksMoveDirectionAndStrideRate) {
    ose::maps::AnimationStateMachine machine{0.1f};
    ose::maps::AnimationContext context;
    context.horizontal_speed = 100.0f;
    context.move_angle_degrees = 90.0f; // strafing left
    for (int i = 0; i < 60; ++i) {
        machine.update(context, 0.016f);
    }
    EXPECT_NEAR(machine.move_angle(), 90.0f, 1.0f);
    context.move_angle_degrees = -170.0f; // turning to back-right takes the short way round
    machine.update(context, 0.016f);
    EXPECT_GT(std::abs(machine.move_angle()), 90.0f);
    context.horizontal_speed = 0.0f; // stopping keeps the last direction
    const float kept = machine.move_angle();
    machine.update(context, 0.5f);
    EXPECT_FLOAT_EQ(machine.move_angle(), kept);

    // Locomotion time runs at the stride-matching rate.
    ose::maps::AnimationStateMachine walker{0.1f};
    context.horizontal_speed = 100.0f;
    context.locomotion_rate = 2.0f;
    walker.update(context, 0.0f);
    ASSERT_EQ(walker.state(), ose::maps::AnimationState::walk);
    walker.update(context, 0.1f);
    EXPECT_NEAR(walker.state_time(), 0.2f, 1e-5f);
    context.aim_pitch_degrees = 200.0f;
    walker.update(context, 0.0f);
    EXPECT_FLOAT_EQ(walker.aim_pitch(), 89.0f);
}

// Aim pitch bends the spine and lifts the arms (and the weapon socket) when looking up.
TEST(SkinnedModel, BodyPosePitchesArms) {
#ifdef OS_SOURCE_DIR
    ose::maps::SkinnedModel model;
    std::string error;
    ASSERT_TRUE(ose::maps::load_skinned_gltf(
        std::string{OS_SOURCE_DIR} + "/assets/models/characters/default.glb", model, error))
        << error;
    int idle = -1;
    for (std::size_t i = 0; i < model.clips.size(); ++i) {
        idle = model.clips[i].name == "idle" ? static_cast<int>(i) : idle;
    }
    ASSERT_GE(idle, 0);
    const ose::maps::ClipLayer none;
    const auto held = ose::maps::sample_bone_world_matrices_layered(model, idle, 0.0f, none);
    const auto aimed = ose::maps::sample_bone_world_matrices_layered(model, idle, 0.0f, none, [] {
        ose::maps::BodyPose b;
        b.pitch_degrees = 45.0f;
        return b;
    }());
    const auto hand = static_cast<std::size_t>(ose::maps::find_joint(model, "hand_r"));
    const auto foot = static_cast<std::size_t>(ose::maps::find_joint(model, "foot_l"));
    EXPECT_GT(aimed[hand][14], held[hand][14] + 0.02f); // engine Z up
    EXPECT_NEAR(aimed[foot][14], held[foot][14], 1e-4f);
    // Twisting toward the aim turns the chest but leaves the feet.
    const auto twisted = ose::maps::sample_bone_world_matrices_layered(model, idle, 0.0f, none, [] {
        ose::maps::BodyPose b;
        b.twist_degrees = 60.0f;
        return b;
    }());
    EXPECT_GT(std::abs(twisted[hand][13] - held[hand][13]), 0.05f);
    EXPECT_NEAR(twisted[foot][13], held[foot][13], 1e-4f);
    // Foot planting: the left foot on a 0.15 m step rises onto it, the right stays down.
    ose::maps::BodyPose step;
    step.ground = [](const std::array<float, 3>& p) {
        return p[2] < 0.0f ? 0.15f : 0.0f;
    }; // glTF -Z = left
    const auto planted =
        ose::maps::sample_bone_world_matrices_layered(model, idle, 0.0f, none, step);
    const auto foot_r = static_cast<std::size_t>(ose::maps::find_joint(model, "foot_r"));
    EXPECT_NEAR(planted[foot][14] - held[foot][14], 0.15f, 0.02f);
    EXPECT_NEAR(planted[foot_r][14], held[foot_r][14], 1e-3f);
#endif
}

// The original mannequin: directional gaits exist, the hand socket faces forward in the aim pose
// (a +90 degree turn about Z, which puts a barrel authored along -X pointing forward), and a
// forward walk moves the feet along X while a left strafe moves them along Y.
TEST(DefaultContent, MannequinGaitsAndWeaponSocket) {
#ifdef OS_SOURCE_DIR
    ose::maps::SkinnedModel model;
    std::string error;
    ASSERT_TRUE(ose::maps::load_skinned_gltf(
        std::string{OS_SOURCE_DIR} + "/assets/models/characters/default.glb", model, error))
        << error;
    const auto clip = [&](std::string_view name) {
        for (std::size_t i = 0; i < model.clips.size(); ++i) {
            if (model.clips[i].name == name) {
                return static_cast<int>(i);
            }
        }
        return -1;
    };
    for (const char* gait : {"walk", "run", "crouch_walk"}) {
        for (const char* dir : {"", "_left", "_back", "_right"}) {
            EXPECT_GE(clip(std::string{gait} + dir), 0) << gait << dir;
        }
    }
    for (const char* kind : {"rifle", "shotgun", "sniper", "pistol", "knife"}) {
        for (const char* action : {"hold_", "fire_", "switching_"}) {
            EXPECT_GE(clip(std::string{action} + kind), 0) << action << kind;
        }
    }
    EXPECT_GE(clip("reload_shotgun"), 0);
    EXPECT_GE(clip("reload_pistol"), 0);
    const ose::maps::ClipLayer none;
    const auto idle =
        ose::maps::sample_bone_world_matrices_layered(model, clip("idle"), 0.0f, none);
    const auto socket = static_cast<std::size_t>(ose::maps::find_joint(model, "weapon_socket"));
    // Engine-space socket frame in the aim pose (column-major): X -> +Y, Y -> -Z, Z -> -X. The
    // client's fixed weapon-in-socket rotation (game/client/main.cpp) is derived from this.
    EXPECT_NEAR(idle[socket][1], 1.0f, 0.05f);
    EXPECT_NEAR(idle[socket][6], -1.0f, 0.05f);
    EXPECT_NEAR(idle[socket][8], -1.0f, 0.05f);
    EXPECT_GT(idle[socket][12], 0.08f); // held in front of the body (hips sit back in the stance)
    EXPECT_GT(idle[socket][14], 1.1f);  // at chest height (metres)

    const auto foot = static_cast<std::size_t>(ose::maps::find_joint(model, "foot_l"));
    const auto travel = [&](int c, std::size_t axis) {
        const float duration = model.clips[static_cast<std::size_t>(c)].duration;
        const auto a = ose::maps::sample_bone_world_matrices_layered(model, c, 0.0f, none);
        const auto b =
            ose::maps::sample_bone_world_matrices_layered(model, c, duration * 0.25f, none);
        return std::abs(a[foot][12 + axis] - b[foot][12 + axis]);
    };
    EXPECT_GT(travel(clip("walk"), 0), 0.15f);
    EXPECT_LT(travel(clip("walk"), 1), 0.05f);
    EXPECT_GT(travel(clip("walk_left"), 1), 0.08f);
    EXPECT_LT(travel(clip("walk_left"), 0), 0.05f);
#endif
}

// Regression: vertices weighted to the glTF exporter's static neutral_bone stayed at the T-pose
// and stretched thin triangles out of the hands. The validator rejects it; the mannequin is clean.
TEST(DefaultContent, MannequinHasNoUnweightedVertices) {
#ifdef OS_SOURCE_DIR
    ose::maps::SkinnedModel model;
    std::string error;
    ASSERT_TRUE(ose::maps::load_skinned_gltf(
        std::string{OS_SOURCE_DIR} + "/assets/models/characters/default.glb", model, error));
    const int neutral = ose::maps::find_joint(model, "neutral_bone");
    for (const auto& v : model.vertices) {
        for (std::size_t k = 0; k < 4; ++k) {
            EXPECT_FALSE(v.weights[k] > 0.0f && static_cast<int>(v.joints[k]) == neutral);
        }
    }
#endif
}

// Death ragdoll: falls from standing, comes to rest lying on the floor (head low), keeps its
// bones their length, and never sinks through the floor.
TEST(Ragdoll, FallsAndLiesOnTheFloor) {
#ifdef OS_SOURCE_DIR
    ose::maps::SkinnedModel model;
    std::string error;
    ASSERT_TRUE(ose::maps::load_skinned_gltf(
        std::string{OS_SOURCE_DIR} + "/assets/models/characters/default.glb", model, error))
        << error;
    int idle = -1;
    for (std::size_t i = 0; i < model.clips.size(); ++i) {
        idle = model.clips[i].name == "idle" ? static_cast<int>(i) : idle;
    }
    const auto standing = ose::maps::sample_bone_world_matrices_layered(model, idle, 0.0f, {});
    ose::maps::Ragdoll ragdoll;
    ragdoll.start(model, standing, {0.0f, 0.0f, 0.0f}, {-2.6f, 0.3f, 0.6f});
    const auto flat = [](const std::array<float, 3>&) { return 0.0f; };
    for (int i = 0; i < 360; ++i) {
        ragdoll.step(1.0f / 120.0f, flat);
    }
    const auto head = static_cast<std::size_t>(ose::maps::find_joint(model, "head"));
    const auto knee = static_cast<std::size_t>(ose::maps::find_joint(model, "calf_l"));
    const auto foot = static_cast<std::size_t>(ose::maps::find_joint(model, "foot_l"));
    EXPECT_LT(ragdoll.point(head)[2], 0.45f); // lying down (was 1.6 m)
    EXPECT_LT(ragdoll.point(head)[0], 0.0f);  // fell backwards
    for (std::size_t j = 0; j < model.joints.size(); ++j) {
        EXPECT_GE(ragdoll.point(j)[2], 0.0f) << model.joints[j].name;
    }
    const auto dist = [](std::array<float, 3> a, std::array<float, 3> b) {
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    };
    const float shin = dist({standing[knee][12], standing[knee][13], standing[knee][14]},
                            {standing[foot][12], standing[foot][13], standing[foot][14]});
    EXPECT_NEAR(dist(ragdoll.point(knee), ragdoll.point(foot)), shin, 0.02f);
    // The posed matrices put each joint at its particle.
    const auto posed = ragdoll.world_matrices();
    EXPECT_NEAR(posed[head][14], ragdoll.point(head)[2], 1e-5f);
#endif
}

// The AK-47 rig names its clips "ak47_<action>" and provides every action, extras included,
// plus the muzzle/eject/magazine/hand sockets.
TEST(DefaultContent, Ak47ViewmodelHasAllClipsAndSockets) {
#ifdef OS_SOURCE_DIR
    ose::maps::SkinnedModel rig;
    std::string error;
    ASSERT_TRUE(ose::maps::load_skinned_gltf(
        std::string{OS_SOURCE_DIR} + "/assets/models/viewmodels/ak47.glb", rig, error))
        << error;
    EXPECT_LT(ose::maps::find_viewmodel_clips(rig)[ose::maps::ViewmodelAction::reload], 0)
        << "prefixed names need the weapon id";
    const auto clips = ose::maps::find_viewmodel_clips(rig, "ak47");
    for (std::size_t i = 0; i < clips.index.size(); ++i) {
        EXPECT_GE(clips.index[i], 0) << ose::maps::kViewmodelClipNames[i];
    }
    for (const char* bone : {"magazine", "bolt", "trigger", "socket_muzzle", "socket_eject",
                             "socket_magazine", "socket_hand_r", "socket_hand_l", "index_02_l"}) {
        EXPECT_GE(ose::maps::find_joint(rig, bone), 0) << bone;
    }
#endif
}

// Game and Wrench share this mapping: 1 m forward -> 39.37 in along -Z (into the screen),
// 1 m up -> +Y, 1 m right -> +X (screen right: right-handed viewmodels sit on the right).
TEST(Viewmodel, FirstPersonViewMapping) {
    std::vector<std::array<float, 16>> palette{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 2, 3, 1}};
    ose::maps::to_first_person_view(palette);
    EXPECT_NEAR(palette[0][12], 39.37f, 1e-3f);
    EXPECT_NEAR(palette[0][13], 3 * 39.37f, 1e-3f);
    EXPECT_NEAR(palette[0][14], -2 * 39.37f, 1e-3f);
}
