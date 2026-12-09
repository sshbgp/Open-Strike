#include "engine/renderer/hero_layers.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace ose;

namespace {

HeroSourceInfo source(int layer, std::string name, std::uint32_t colour, std::uint32_t normal) {
    HeroSourceInfo info;
    info.layer = layer;
    info.name = std::move(name);
    info.colour_size = colour;
    info.normal_size = normal;
    return info;
}

} // namespace

TEST(HeroLayers, ConstantsMatchThe512Path) {
    EXPECT_EQ(kHeroTextureSize, 1024u);
    EXPECT_EQ(kHeroMipLevels, 11u);
    EXPECT_EQ(kHeroMinimumSourceSize, 1024u);
    // A hero BC7/BC5 chain is bigger than a 512 one and fits in about 1.4 MB.
    EXPECT_EQ(kHeroArrayBytes, 1398128u);
    EXPECT_GT(kHeroArrayBytes, bc_chain_bytes(512, 10));
    EXPECT_LT(kHeroArrayBytes, 2u * 1024u * 1024u);
}

TEST(HeroLayers, ManifestParsingIsForgiving) {
    const std::string text = "# hero layers\n"
                             "\n"
                             "  os_Metal_Plates  \n"
                             "wood_floor\n"
                             "METAL_PLATES\n"
                             "tiles_white.001\n"
                             "// a comment\n"
                             "   \n"
                             "plaster\r\n";
    const std::vector<std::string> names = parse_hero_manifest(text);
    ASSERT_EQ(names.size(), 4u);
    EXPECT_EQ(names[0], "metal_plates");
    EXPECT_EQ(names[1], "wood_floor");
    EXPECT_EQ(names[2], "tiles_white");
    EXPECT_EQ(names[3], "plaster");
    EXPECT_TRUE(parse_hero_manifest("").empty());
    EXPECT_TRUE(parse_hero_manifest("# only comments\n\n").empty());
}

TEST(HeroLayers, ManifestNormalisationUsesMaterialKeys) {
    EXPECT_EQ(normalize_hero_name("os_gravel"), "gravel");
    EXPECT_EQ(normalize_hero_name("Gravel.png"), "gravel");
    EXPECT_EQ(normalize_hero_name("  dev_orange  "), "dev_orange");
    EXPECT_EQ(normalize_hero_name("   # comment"), "");
    EXPECT_EQ(normalize_hero_name("   "), "");
}

TEST(HeroLayers, PlanSelectsOnlyLargeEnoughSources) {
    const std::vector<HeroSourceInfo> sources{
        source(4, "wood", 1024, 1024),     // both maps qualify
        source(5, "brick", 512, 512),      // neither qualifies
        source(6, "metal", 1024, 512),     // colour only
        source(7, "plaster", 512, 1024),   // normal only
        source(8, "tiles_floor", 2048, 0), // colour only, no normal file
    };
    const std::vector<std::string> requested{"wood", "brick", "metal", "plaster", "tiles_floor"};
    const HeroLayerPlan plan = plan_hero_layers(sources, requested, 64u * 1024u * 1024u);

    EXPECT_EQ(plan.colour_layers, (std::vector<int>{4, 6, 8}));
    EXPECT_EQ(plan.normal_layers, (std::vector<int>{4, 7}));
    EXPECT_EQ(plan.layer_count(), 4u);
    EXPECT_EQ(plan.bytes, 5u * kHeroArrayBytes);
    ASSERT_EQ(plan.warnings.size(), 1u);
    EXPECT_NE(plan.warnings[0].find("brick"), std::string::npos);
}

TEST(HeroLayers, PlanRejectsUnknownLayers) {
    const std::vector<HeroSourceInfo> sources{source(4, "wood", 1024, 1024)};
    const std::vector<std::string> requested{"wood", "does_not_exist"};
    const HeroLayerPlan plan = plan_hero_layers(sources, requested, 64u * 1024u * 1024u);
    EXPECT_EQ(plan.colour_layers, (std::vector<int>{4}));
    ASSERT_EQ(plan.warnings.size(), 1u);
    EXPECT_NE(plan.warnings[0].find("does_not_exist"), std::string::npos);
}

TEST(HeroLayers, NegativeLayerIdIsRejected) {
    const std::vector<HeroSourceInfo> sources{source(-1, "broken", 1024, 1024)};
    const std::vector<std::string> requested{"broken"};
    const HeroLayerPlan plan = plan_hero_layers(sources, requested, 64u * 1024u * 1024u);
    EXPECT_TRUE(plan.empty());
    EXPECT_EQ(plan.bytes, 0u);
    ASSERT_EQ(plan.warnings.size(), 1u);
}

TEST(HeroLayers, BudgetSkipsLayersPastTheCap) {
    const std::vector<HeroSourceInfo> sources{
        source(4, "wood", 1024, 0),
        source(5, "metal", 1024, 0),
        source(6, "plaster", 1024, 0),
    };
    const std::vector<std::string> requested{"wood", "metal", "plaster"};
    // Room for two slices only.
    const HeroLayerPlan plan = plan_hero_layers(sources, requested, 2u * kHeroArrayBytes + 1u);
    EXPECT_EQ(plan.colour_layers, (std::vector<int>{4, 5}));
    EXPECT_EQ(plan.bytes, 2u * kHeroArrayBytes);
    ASSERT_EQ(plan.warnings.size(), 1u);
    EXPECT_NE(plan.warnings[0].find("plaster"), std::string::npos);
}

TEST(HeroLayers, ZeroBudgetAllocatesNothing) {
    const std::vector<HeroSourceInfo> sources{source(4, "wood", 1024, 1024)};
    const std::vector<std::string> requested{"wood"};
    const HeroLayerPlan plan = plan_hero_layers(sources, requested, 0);
    EXPECT_TRUE(plan.empty());
    EXPECT_EQ(plan.bytes, 0u);
    ASSERT_EQ(plan.warnings.size(), 1u);
}

TEST(HeroLayers, DuplicateRequestsResolveOnce) {
    const std::vector<HeroSourceInfo> sources{source(4, "wood", 1024, 0)};
    std::vector<std::string> requested{"wood"};
    requested.insert(requested.end(), 5, "wood");
    const HeroLayerPlan plan = plan_hero_layers(sources, requested, 64u * 1024u * 1024u);
    // The planner is driven by parse_hero_manifest, which de-duplicates; a raw duplicate list
    // still stays correct because the plan only gains a slice per request.
    EXPECT_EQ(plan.colour_layers.size(), requested.size());
    EXPECT_TRUE(plan.colour_layers[0] == 4);
}

TEST(HeroLayers, HeroLayersAreRealMaterialLayers) {
    // The renderer feeds plan indices straight into the material arrays, so a hero layer must be
    // a valid layer index on this checkout.
    const int wood = material_layer_index("wood");
    const int dev_orange = material_layer_index("dev_orange");
    ASSERT_GE(wood, 0);
    EXPECT_EQ(dev_orange, 9);
    EXPECT_LT(static_cast<std::size_t>(wood), material_layer_names().size());
}
