#include "editor/wrench/assets.h"
#include "editor/wrench/compiler.h"
#include "editor/wrench/document.h"
#include "editor/wrench/model_preview.h"
#include "engine/collision/collision.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace {

using namespace ose;
using namespace ose::editor;

[[nodiscard]] std::filesystem::path temp_file(const char* name) {
    return std::filesystem::temp_directory_path() / name;
}

[[nodiscard]] std::vector<Plane> box_planes(const Aabb& box) {
    return {{{1.0f, 0.0f, 0.0f}, box.max.x}, {{-1.0f, 0.0f, 0.0f}, -box.min.x},
            {{0.0f, 1.0f, 0.0f}, box.max.y}, {{0.0f, -1.0f, 0.0f}, -box.min.y},
            {{0.0f, 0.0f, 1.0f}, box.max.z}, {{0.0f, 0.0f, -1.0f}, -box.min.z}};
}

TEST(WrenchDocument, MapRoundTrip) {
    WrenchMap map;
    map.name = "os_test";
    map.author = "Wrench tester";
    MapObject brush;
    brush.kind = ObjectKind::brush;
    brush.name = "floor";
    brush.x = -512.0f;
    brush.y = -256.0f;
    brush.z = 0.0f;
    brush.w = 1024.0f;
    brush.d = 512.0f;
    brush.h = 128.0f;
    brush.material = "concrete";
    ASSERT_TRUE(
        set_world_planes(brush, box_planes({{-512.0f, -256.0f, 0.0f}, {512.0f, 256.0f, 128.0f}})));
    map.objects.push_back(brush);

    MapObject spawn;
    spawn.kind = ObjectKind::terrorist_spawn;
    spawn.name = "t_spawn";
    spawn.x = -400.0f;
    spawn.y = 0.0f;
    spawn.angle = 90.0f;
    map.objects.push_back(spawn);

    const auto path = temp_file("os_wrench_map_test.wmap");
    std::string error;
    ASSERT_TRUE(save_map(path.string(), map, error)) << error;
    WrenchMap loaded;
    ASSERT_TRUE(load_map(path.string(), loaded, error)) << error;
    EXPECT_EQ(loaded.name, map.name);
    EXPECT_EQ(loaded.author, map.author);
    ASSERT_EQ(loaded.objects.size(), map.objects.size());
    EXPECT_EQ(loaded.objects[0].kind, ObjectKind::brush);
    EXPECT_FLOAT_EQ(loaded.objects[0].w, 1024.0f);
    EXPECT_EQ(loaded.objects[0].material, "concrete");
    const auto planes = world_planes(loaded.objects[0]);
    ASSERT_EQ(planes.size(), 6u);
    EXPECT_FLOAT_EQ(planes[0].normal.x, 1.0f);
    EXPECT_NEAR(planes[0].distance, 512.0f, 1e-2f);
    EXPECT_EQ(loaded.objects[1].kind, ObjectKind::terrorist_spawn);
    EXPECT_FLOAT_EQ(loaded.objects[1].angle, 90.0f);
    std::filesystem::remove(path);
}

TEST(WrenchDocument, WeaponRoundTrip) {
    WeaponDef weapon;
    weapon.id = "custom_rifle";
    weapon.damage = 34;
    weapon.rpm = 650.0f;
    weapon.magazine = 25;
    weapon.first_shot_spread = 0.15f;
    weapon.skin_name = "Test Skin";
    weapon.skin_texture = "assets/materials/wood.jpg";
    weapon.recoil_pattern = {{0.0f, 0.2f}, {0.1f, 0.3f}};

    const auto path = temp_file("os_wrench_weapon_test.osweapon");
    std::string error;
    ASSERT_TRUE(save_weapon(path.string(), weapon, error)) << error;
    WeaponDef loaded;
    ASSERT_TRUE(load_weapon(path.string(), loaded, error)) << error;
    EXPECT_EQ(loaded.id, weapon.id);
    EXPECT_EQ(loaded.damage, weapon.damage);
    EXPECT_FLOAT_EQ(loaded.rpm, weapon.rpm);
    EXPECT_FLOAT_EQ(loaded.first_shot_spread, weapon.first_shot_spread);
    EXPECT_EQ(loaded.skin_name, weapon.skin_name);
    EXPECT_EQ(loaded.skin_texture, weapon.skin_texture);
    ASSERT_EQ(loaded.recoil_pattern.size(), 2u);
    EXPECT_FLOAT_EQ(loaded.recoil_pattern[1].pitch_degrees, 0.3f);
    std::filesystem::remove(path);
}

TEST(WrenchDocument, RejectsWrongFormat) {
    const auto path = temp_file("os_bad_document.wmap");
    {
        std::ofstream out{path};
        out << "{\"format\":\"something-else\",\"version\":1}";
    }
    WrenchMap map;
    std::string error;
    EXPECT_FALSE(load_map(path.string(), map, error));
    std::filesystem::remove(path);
}

TEST(WrenchDocument, VersionOneMigratesStableIdsAndLayers) {
    const auto path = temp_file("os_wrench_v1_migration.wmap");
    {
        std::ofstream out{path};
        out << R"({"format":"openstrike-wmap","version":1,"name":"legacy","objects":[{"kind":"brush","name":"floor","x":0,"y":0,"z":0,"w":64,"d":64,"h":16}]})";
    }
    WrenchMap map;
    std::string error;
    ASSERT_TRUE(load_map(path.string(), map, error)) << error;
    ASSERT_EQ(map.layers.size(), 1u);
    EXPECT_EQ(map.layers.front().id, "default");
    ASSERT_EQ(map.objects.size(), 1u);
    EXPECT_FALSE(map.objects.front().id.empty());
    EXPECT_EQ(map.objects.front().layer, "default");
    std::filesystem::remove(path);
}

TEST(WrenchDocument, PropertiesRoundTripAndIdsAreUnique) {
    WrenchMap map;
    map.name = "properties";
    for (int i = 0; i < 2; ++i) {
        MapObject brush;
        brush.kind = ObjectKind::brush;
        brush.name = "brush";
        brush.w = 64.0f;
        brush.d = 64.0f;
        brush.h = 64.0f;
        brush.properties.push_back({"targetname", "door"});
        map.objects.push_back(brush);
    }
    ensure_document_ids(map);
    ASSERT_EQ(map.objects.size(), 2u);
    EXPECT_NE(map.objects[0].id, map.objects[1].id);

    const auto path = temp_file("os_wrench_properties.wmap");
    std::string error;
    ASSERT_TRUE(save_map(path.string(), map, error)) << error;
    WrenchMap loaded;
    ASSERT_TRUE(load_map(path.string(), loaded, error)) << error;
    ASSERT_EQ(loaded.objects.size(), 2u);
    ASSERT_EQ(loaded.objects[0].properties.size(), 1u);
    EXPECT_EQ(loaded.objects[0].properties[0].key, "targetname");
    EXPECT_EQ(loaded.objects[0].properties[0].value, "door");
    std::filesystem::remove(path);
}

TEST(WrenchDocument, HollowCreatesPositiveWalls) {
    MapObject brush;
    brush.kind = ObjectKind::brush;
    brush.name = "room";
    brush.w = 256.0f;
    brush.d = 192.0f;
    brush.h = 128.0f;
    const auto parts = hollow_brush(brush, 16.0f);
    ASSERT_EQ(parts.size(), 6u);
    for (const MapObject& part : parts) {
        EXPECT_GT(part.w, 0.0f);
        EXPECT_GT(part.d, 0.0f);
        EXPECT_GT(part.h, 0.0f);
        EXPECT_NE(part.id, brush.id);
    }
}

TEST(WrenchDocument, SubtractRemovesOverlap) {
    MapObject target;
    target.kind = ObjectKind::brush;
    target.name = "target";
    target.w = 128.0f;
    target.d = 128.0f;
    target.h = 128.0f;
    MapObject cutter;
    cutter.kind = ObjectKind::brush;
    cutter.name = "cutter";
    cutter.x = 32.0f;
    cutter.y = 32.0f;
    cutter.z = 32.0f;
    cutter.w = 64.0f;
    cutter.d = 64.0f;
    cutter.h = 64.0f;
    const auto parts = subtract_brush(target, cutter);
    ASSERT_FALSE(parts.empty());
    for (const MapObject& part : parts) {
        EXPECT_GT(part.w, 0.0f);
        EXPECT_GT(part.d, 0.0f);
        EXPECT_GT(part.h, 0.0f);
    }
}

TEST(WrenchDocument, CompileValidatesAndIsDeterministic) {
    WrenchMap map;
    map.name = "compile_test";
    auto add = [&](ObjectKind kind, const char* name, float x, float y, float z, float w, float d,
                   float h) {
        MapObject object;
        object.kind = kind;
        object.name = name;
        object.x = x;
        object.y = y;
        object.z = z;
        object.w = w;
        object.d = d;
        object.h = h;
        map.objects.push_back(object);
    };
    add(ObjectKind::brush, "floor", -512, -512, -16, 1024, 1024, 16);
    add(ObjectKind::terrorist_spawn, "t", -128, 0, 0, 0, 0, 0);
    add(ObjectKind::counter_terrorist_spawn, "ct", 128, 0, 0, 0, 0, 0);
    add(ObjectKind::bombsite_a, "a", -300, 200, 0, 128, 128, 64);
    add(ObjectKind::bombsite_b, "b", 300, 200, 0, 128, 128, 64);
    add(ObjectKind::buyzone, "buy", 0, -300, 0, 256, 128, 64);
    ensure_document_ids(map);

    const auto first = compile_document(map);
    const auto second = compile_document(map);
    ASSERT_TRUE(first.ok) << (first.issues.empty() ? "" : first.issues.front());
    EXPECT_EQ(first.checksum, second.checksum);
    EXPECT_EQ(first.stats.brushes, 1u);
    EXPECT_EQ(first.stats.chunks, 1u);
    EXPECT_EQ(first.stats.triangles, 12u);
    EXPECT_EQ(first.stats.spawns, 2u);
    EXPECT_FALSE(first.document.empty());
}

TEST(WrenchDocument, PracticeBotSpawnsRoundTripAndCompileWithoutBombsites) {
    WrenchMap map;
    map.name = "aim_compile_test";
    auto add = [&](ObjectKind kind, const char* name, float x, float y, float z, float w, float d,
                   float h) {
        MapObject object;
        object.kind = kind;
        object.name = name;
        object.x = x;
        object.y = y;
        object.z = z;
        object.w = w;
        object.d = d;
        object.h = h;
        map.objects.push_back(object);
    };
    add(ObjectKind::brush, "floor", -512, -512, -16, 1024, 1024, 16);
    add(ObjectKind::terrorist_spawn, "t", -128, 0, 0, 0, 0, 0);
    add(ObjectKind::counter_terrorist_spawn, "ct", -128, 64, 0, 0, 0, 0);
    add(ObjectKind::bot_spawn, "bot", 256, 0, 0, 0, 0, 0);
    map.objects.back().property = "strafe";
    ensure_document_ids(map);

    const CompileResult compiled = compile_document(map);
    ASSERT_TRUE(compiled.ok) << (compiled.issues.empty() ? "" : compiled.issues.front());
    EXPECT_EQ(compiled.stats.spawns, 3u);

    const auto path = temp_file("openstrike_wrench_bot_spawn.wmap");
    std::string error;
    ASSERT_TRUE(save_map(path.string(), map, error)) << error;
    WrenchMap loaded;
    ASSERT_TRUE(load_map(path.string(), loaded, error)) << error;
    std::filesystem::remove(path);
    ASSERT_EQ(loaded.objects.size(), map.objects.size());
    EXPECT_EQ(loaded.objects.back().kind, ObjectKind::bot_spawn);
    EXPECT_EQ(loaded.objects.back().property, "strafe");
    EXPECT_STREQ(object_kind_name(ObjectKind::bot_spawn), "bot_spawn");

    map.objects.erase(map.objects.begin() + 3); // no bots + no sites: competitive rules apply
    map.name = "unnamed_map";
    EXPECT_FALSE(compile_document(map).ok);
}

TEST(WrenchAssets, DefaultRootsIncludePrefabsAndImportedContent) {
    const std::vector<std::string> roots = AssetDatabase::default_roots();
    EXPECT_NE(std::find(roots.begin(), roots.end(), "assets/prefabs"), roots.end());
    EXPECT_NE(std::find(roots.begin(), roots.end(), "assets/imported"), roots.end());
}

TEST(WrenchAssets, ClassifiesEditorCategories) {
    EXPECT_EQ(AssetDatabase::classify("model.glb"), AssetKind::model);
    EXPECT_EQ(AssetDatabase::classify("wall.png"), AssetKind::texture);
    EXPECT_EQ(AssetDatabase::classify("wall.wmat"), AssetKind::material);
    EXPECT_EQ(AssetDatabase::classify("map.wmap"), AssetKind::map);
    EXPECT_EQ(AssetDatabase::classify("gun.osweapon"), AssetKind::weapon);
    EXPECT_EQ(AssetDatabase::classify("room.wprefab"), AssetKind::prefab);
    EXPECT_EQ(AssetDatabase::classify("shot.ogg"), AssetKind::audio);
    EXPECT_EQ(AssetDatabase::classify("README.txt"), AssetKind::other);
}

} // namespace

// The Wrench model inspector previews static and skinned GLBs through one skinned path.
TEST(ModelPreview, LoadsStaticAndSkinnedModels) {
#ifdef OS_SOURCE_DIR
    const std::string root = OS_SOURCE_DIR;
    ose::editor::ModelPreview gun;
    std::string error;
    ASSERT_TRUE(
        ose::editor::load_model_preview(root + "/assets/models/weapons/usp_s.glb", gun, error))
        << error;
    EXPECT_FALSE(gun.skinned);
    EXPECT_EQ(gun.model.joints.size(), 1u);
    EXPECT_GT(gun.triangles, 0u);

    ose::editor::ModelPreview rig;
    ASSERT_TRUE(
        ose::editor::load_model_preview(root + "/assets/models/viewmodels/rifle.glb", rig, error))
        << error;
    EXPECT_TRUE(rig.skinned);
    EXPECT_GE(rig.model.clips.size(), 6u);
    EXPECT_FALSE(rig.materials.empty());

    // The preview places the model in front of the camera (negative view Z) at unit scale.
    const auto palette = ose::editor::model_preview_palette(gun, -1, 0.0f, 0.0f, 0.0f, 3.0f);
    ASSERT_EQ(palette.size(), 1u);
    EXPECT_LT(palette[0][14], -2.0f);
#endif
}

#include "editor/wrench/interop.h"

#include <filesystem>
#include <fstream>

TEST(WrenchInterop, FindsBlenderSourceOfAnExportedAsset) {
    const auto root = std::filesystem::temp_directory_path() / "wrench_interop_test";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "weapons" / "rifles" / "galil" / "source");
    std::ofstream(root / "weapons" / "rifles" / "galil" / "source" / "galil.blend") << "x";
    const std::string sources = root.generic_string();
    EXPECT_TRUE(ose::editor::blender_source_for("assets/models/viewmodels/galil.glb", sources)
                    .ends_with("galil.blend"));
    EXPECT_TRUE(ose::editor::blender_source_for("assets/models/weapons/galil_dropped.glb", sources)
                    .ends_with("galil.blend"));
    EXPECT_TRUE(
        ose::editor::blender_source_for("assets/models/weapons/missing.glb", sources).empty());
    std::filesystem::remove_all(root);
}

#include "editor/wrench/viewmodel_hold.h"

TEST(WrenchViewmodelHold, SavesOffsetsAndKeepsOtherKeys) {
    const auto dir = std::filesystem::temp_directory_path() / "wrench_hold_test";
    std::filesystem::remove_all(dir);
    const std::string path = ose::editor::hold_path("galil", dir.generic_string());
    ose::editor::ViewmodelHold hold;
    std::string error;
    ASSERT_TRUE(ose::editor::load_hold(path, hold, error)) << "missing file is the preset";
    EXPECT_EQ(hold.left.grip[0], 0.0f);
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::ofstream(path) << R"({"l": {"palm": [0.2, 0.0, 1.0]}})";
    hold.left.grip = {0.01f, -0.02f, 0.03f};
    hold.right.shoulder = {0.0f, 0.05f, 0.0f};
    ASSERT_TRUE(ose::editor::save_hold(path, hold, error)) << error;
    ose::editor::ViewmodelHold loaded;
    ASSERT_TRUE(ose::editor::load_hold(path, loaded, error)) << error;
    EXPECT_FLOAT_EQ(loaded.left.grip[1], -0.02f);
    EXPECT_FLOAT_EQ(loaded.right.shoulder[1], 0.05f);
    std::string text;
    {
        std::ifstream in(path);
        text.assign(std::istreambuf_iterator<char>(in), {});
    }
    EXPECT_NE(text.find("palm"), std::string::npos) << "unedited keys survive";
    std::filesystem::remove_all(dir);
}

#include "engine/networking/control_server.h"

TEST(ControlServer, JsonQuoteEscapes) {
    EXPECT_EQ(ose::net::json_quote("a\"b\\c\n\x01"), R"("a\"b\\c\n\u0001")");
}

#include <atomic>
#include <thread>

TEST(ControlServer, RequestRoundTripsThroughLocalServer) {
    ose::net::ControlServer server;
    std::string error;
    ASSERT_TRUE(server.listen(27950, error)) << error;
    std::string reply;
    std::atomic<bool> done{false};
    bool ok = false;
    std::thread client([&] {
        std::string client_error;
        ok = ose::net::control_request(27950, "ping", reply, client_error);
        done = true;
    });
    for (int i = 0; i < 400 && !done; ++i) {
        server.poll([](const std::string& line) { return R"({"echo":")" + line + "\"}"; });
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    client.join();
    EXPECT_TRUE(ok);
    EXPECT_EQ(reply, "{\"echo\":\"ping\"}\n");
    std::string refused;
    EXPECT_FALSE(ose::net::control_request(27951, "ping", reply, refused)) << "nothing listening";
}

TEST(WrenchDocument, LightColorIntensityAndRadiusSurviveSaveAndCompile) {
    WrenchMap map;
    map.name = "light_roundtrip";
    MapObject light;
    light.kind = ObjectKind::light;
    light.name = "lamp";
    light.x = 64.0f;
    light.y = -32.0f;
    light.z = 128.0f;
    light.light_color = {0.2f, 0.4f, 0.6f};
    light.light_intensity = 2.5f;
    light.light_radius = 300.0f;
    map.objects.push_back(light);
    ensure_document_ids(map);

    const auto path = temp_file("os_light_roundtrip.wmap");
    std::string error;
    ASSERT_TRUE(save_map(path.string(), map, error)) << error;
    WrenchMap loaded;
    ASSERT_TRUE(load_map(path.string(), loaded, error)) << error;
    ASSERT_EQ(loaded.objects.size(), 1u);
    EXPECT_FLOAT_EQ(loaded.objects[0].light_color.y, 0.4f);
    EXPECT_FLOAT_EQ(loaded.objects[0].light_intensity, 2.5f);
    EXPECT_FLOAT_EQ(loaded.objects[0].light_radius, 300.0f);

    const maps::RuntimeMap runtime = runtime_map_from_editor(loaded);
    ASSERT_EQ(runtime.lights.size(), 1u);
    EXPECT_FLOAT_EQ(runtime.lights[0].color.z, 0.6f);
    EXPECT_FLOAT_EQ(runtime.lights[0].intensity, 2.5f);
    EXPECT_FLOAT_EQ(runtime.lights[0].radius, 300.0f);
}
