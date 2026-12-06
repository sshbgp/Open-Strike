#include "editor/wrench/brush_geometry.h"

#include <gtest/gtest.h>

#include <algorithm>

using namespace ose;
using namespace ose::editor;

namespace {

const Aabb kBox{{-64, 32, 0}, {64, 96, 128}};

void expect_box(const std::optional<Aabb>& got, const Aabb& want) {
    ASSERT_TRUE(got.has_value());
    for (std::size_t a = 0; a < 3; ++a) {
        EXPECT_NEAR(got->min[a], want.min[a], 1e-2f);
        EXPECT_NEAR(got->max[a], want.max[a], 1e-2f);
    }
}

} // namespace

TEST(BrushGeometry, BoxHasEightCornersAndSixQuadFaces) {
    const auto planes = box_planes(kBox);
    EXPECT_EQ(convex_vertices(planes).size(), 8u);
    for (std::size_t i = 0; i < planes.size(); ++i) {
        EXPECT_EQ(convex_face(planes, i).size(), 4u);
    }
    expect_box(convex_bounds(planes), kBox);
}

TEST(BrushGeometry, HullOfBoxCornersRebuildsTheBox) {
    const auto hull = hull_planes(convex_vertices(box_planes(kBox)));
    EXPECT_EQ(hull.size(), 6u);
    expect_box(convex_bounds(hull), kBox);
}

TEST(BrushGeometry, LocalSpaceRoundTripsAndFollowsMovedBox) {
    // A wedge: box with its top +X edge cut off at 45 degrees.
    auto wedge = box_planes(kBox);
    wedge.push_back({normalized(Vec3{1, 0, 1}), dot(normalized(Vec3{1, 0, 1}), Vec3{64, 0, 64})});
    const auto local = planes_to_local(wedge, kBox);
    expect_box(convex_bounds(planes_to_world(local, kBox)), kBox);
    EXPECT_EQ(convex_vertices(planes_to_world(local, kBox)).size(), 10u);

    const Aabb moved{{1000, 0, 0}, {1256, 64, 256}}; // moved and scaled x2 in X/Z
    const auto world = planes_to_world(local, moved);
    expect_box(convex_bounds(world), moved);
    EXPECT_EQ(convex_vertices(world).size(), 10u);
}

TEST(BrushGeometry, SplitDividesVolumeAndRejectsMisses) {
    const auto planes = box_planes(kBox);
    const auto split = split_convex(planes, {{1, 0, 0}, 0.0f});
    expect_box(convex_bounds(split.back), {{-64, 32, 0}, {0, 96, 128}});
    expect_box(convex_bounds(split.front), {{0, 32, 0}, {64, 96, 128}});

    const auto miss = split_convex(planes, {{1, 0, 0}, 500.0f});
    EXPECT_FALSE(miss.back.empty());
    EXPECT_TRUE(miss.front.empty());
}

TEST(BrushGeometry, DegenerateInputsAreRejected) {
    EXPECT_TRUE(hull_planes({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}}).empty()); // flat
    auto empty = box_planes(kBox);
    empty.push_back({{1, 0, 0}, -500.0f}); // outside everything
    EXPECT_FALSE(convex_bounds(empty).has_value());
}

#include "editor/wrench/document.h"

#include <filesystem>

TEST(BrushGeometry, MovedConvexBrushSavesItsShapeAtTheNewPlace) {
    auto wedge = box_planes(kBox);
    wedge.push_back({normalized(Vec3{1, 0, 1}), dot(normalized(Vec3{1, 0, 1}), Vec3{64, 0, 64})});
    WrenchMap map;
    MapObject brush;
    brush.id = "wedge";
    ASSERT_TRUE(set_world_planes(brush, wedge));
    brush.x += 512.0f; // plain box move, as the editor's drag/nudge code does
    map.objects.push_back(brush);

    const auto path = std::filesystem::temp_directory_path() / "os_brush_roundtrip.wmap";
    std::string error;
    ASSERT_TRUE(save_map(path.string(), map, error)) << error;
    WrenchMap loaded;
    ASSERT_TRUE(load_map(path.string(), loaded, error)) << error;
    std::filesystem::remove(path);

    ASSERT_EQ(loaded.objects.size(), 1u);
    const auto world = world_planes(loaded.objects[0]);
    EXPECT_EQ(convex_vertices(world).size(), 10u);
    expect_box(convex_bounds(world), {{448, 32, 0}, {576, 96, 128}});
}

#include "game/maps/map_geometry.h"

TEST(BrushGeometry, FaceTexturesSurviveReshapeAndSaveLoad) {
    MapObject brush;
    brush.id = "faces";
    ASSERT_TRUE(set_world_planes(brush, box_planes(kBox)));
    brush.faces.resize(brush.planes.size());
    const auto top = std::find_if(brush.planes.begin(), brush.planes.end(),
                                  [](const Plane& p) { return p.normal.z > 0.9f; });
    brush.faces[static_cast<std::size_t>(top - brush.planes.begin())] = {"grass", 0.25f, 0,
                                                                         2,       2,     90};

    // Rebuilding the shape reorders planes; the top face must keep its texture.
    ASSERT_TRUE(set_world_planes(brush, hull_planes(convex_vertices(world_planes(brush)))));
    WrenchMap map;
    map.objects.push_back(brush);
    const auto path = std::filesystem::temp_directory_path() / "os_faces_roundtrip.wmap";
    std::string error;
    ASSERT_TRUE(save_map(path.string(), map, error)) << error;
    WrenchMap loaded;
    ASSERT_TRUE(load_map(path.string(), loaded, error)) << error;
    std::filesystem::remove(path);

    const auto planes = world_planes(loaded.objects[0]);
    ASSERT_EQ(loaded.objects[0].faces.size(), planes.size());
    for (std::size_t i = 0; i < planes.size(); ++i) {
        const auto& face = loaded.objects[0].faces[i];
        if (planes[i].normal.z > 0.9f) {
            EXPECT_EQ(face.material, "grass");
            EXPECT_FLOAT_EQ(face.scale_u, 2.0f);
            EXPECT_FLOAT_EQ(face.rotation, 90.0f);
        } else {
            EXPECT_TRUE(face.material.empty());
        }
    }
}

TEST(BrushGeometry, FaceUvIsWorldAlignedAndHonoursOffsetScale) {
    const ose::maps::FaceTexture plain{};
    const auto a = ose::maps::face_uv({64, 0, 128}, {0, 0, 1}, plain);
    const auto b = ose::maps::face_uv({128, 0, 999}, {0, 0, 1}, plain); // height ignored on floors
    EXPECT_FLOAT_EQ(b.first - a.first, 1.0f);                           // one tile per 64 units
    const ose::maps::FaceTexture scaled{"", 0.5f, 0, 2, 1, 0};
    const auto c = ose::maps::face_uv({128, 0, 0}, {0, 0, 1}, scaled);
    EXPECT_FLOAT_EQ(c.first, 128.0f / 128.0f + 0.5f);
}

#include "engine/renderer/material_layers.h"

TEST(MaterialLayers, KeysAndBuiltinIndicesAreStable) {
    EXPECT_EQ(ose::material_key("os_Gravel.001"), "gravel");
    EXPECT_EQ(ose::material_layer_index("dev_orange"), 9);
    EXPECT_EQ(ose::material_layer_index("OS_GRASS_BLADES"), 28);
    EXPECT_EQ(ose::material_layer_index("does_not_exist_xyz"), -1);
    for (const std::string& name : ose::material_layer_names()) {
        EXPECT_FALSE(name.ends_with("_normal")) << name;
    }
    EXPECT_GE(ose::material_layer_names().size(), ose::kBuiltinMaterialNames.size());
}

TEST(MaterialLayers, NormalAndOrmMapsAreNotLayers) {
    EXPECT_TRUE(ose::is_material_map_key("rifle_metal_normal"));
    EXPECT_TRUE(ose::is_material_map_key("rifle_metal_orm"));
    EXPECT_FALSE(ose::is_material_map_key("rifle_metal"));
    EXPECT_FALSE(ose::is_material_map_key("normalized_tiles"));
    EXPECT_EQ(ose::material_key("os_Rifle_Metal_ORM.001"), "rifle_metal_orm");
}
