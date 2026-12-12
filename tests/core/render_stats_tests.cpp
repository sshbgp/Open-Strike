#include "engine/renderer/render_stats.h"

#include <gtest/gtest.h>

using namespace ose;

namespace {

constexpr std::uint64_t kMib = 1024 * 1024;

} // namespace

TEST(RenderStats, Bc7ChainMatchesKnownFigures) {
    // 512 px, 10 mips, one layer: the size AGENTS.md quotes for the world arrays.
    EXPECT_EQ(texture_bytes(TextureFormatClass::bc7, 512, 512, 10, 1, 1), 349552u);
    // 1024 px, 11 mips is exactly the 512 chain plus one 1 MiB top level.
    const std::uint64_t hero = texture_bytes(TextureFormatClass::bc7, 1024, 1024, 11, 1, 1);
    EXPECT_EQ(hero, 1398128u);
    EXPECT_GT(hero, 1392000u);
}

TEST(RenderStats, UncompressedChainsAreFourBytesPerPixel) {
    EXPECT_EQ(texture_bytes(TextureFormatClass::rgba8, 4, 4, 1, 1, 1), 64u);
    EXPECT_EQ(texture_bytes(TextureFormatClass::depth32, 4, 4, 1, 1, 1), 64u);
    EXPECT_EQ(texture_bytes(TextureFormatClass::rgba16f, 4, 4, 1, 1, 1), 128u);
    EXPECT_EQ(texture_bytes(TextureFormatClass::rgba8, 1024, 1024, 11, 1, 1), 5592404u);
    EXPECT_EQ(texture_bytes(TextureFormatClass::rgba16f, 1920, 1080, 1, 1, 1), 1920u * 1080u * 8u);
}

TEST(RenderStats, LayersAndSamplesMultiply) {
    const std::uint64_t one = texture_bytes(TextureFormatClass::bc7, 512, 512, 10, 1, 1);
    EXPECT_EQ(texture_bytes(TextureFormatClass::bc7, 512, 512, 10, 4, 1), one * 4);
    const std::uint64_t msaa = texture_bytes(TextureFormatClass::rgba8, 512, 512, 1, 1, 1);
    EXPECT_EQ(texture_bytes(TextureFormatClass::rgba8, 512, 512, 1, 1, 4), msaa * 4);
}

TEST(RenderStats, ZeroMipsAndNonSquareSizesAreSafe) {
    EXPECT_GT(texture_bytes(TextureFormatClass::bc7, 1024, 512, 0, 1, 1), 0u);
    EXPECT_EQ(texture_bytes(TextureFormatClass::rgba8, 2, 2, 0, 1, 1), 16u);
    // 1024x512 has twice the blocks per row of a 512 square at the top level.
    EXPECT_GT(texture_bytes(TextureFormatClass::bc7, 1024, 512, 11, 1, 1),
              texture_bytes(TextureFormatClass::bc7, 512, 512, 10, 1, 1));
}

TEST(RenderStats, AllocationBytesUseTheSameMath) {
    TextureAllocation allocation;
    allocation.name = "material_colour";
    allocation.format = TextureFormatClass::bc7;
    allocation.width = 512;
    allocation.height = 512;
    allocation.mips = 10;
    allocation.layers = 111;
    EXPECT_EQ(allocation.bytes(), 349552u * 111u);
}

TEST(RenderStats, PassNamesAndCountAreStable) {
    EXPECT_EQ(kGpuPassCount, 8);
    EXPECT_EQ(gpu_pass_name(GpuPass::shadow), "shadow");
    EXPECT_EQ(gpu_pass_name(GpuPass::world), "world");
    EXPECT_EQ(gpu_pass_name(GpuPass::characters), "characters");
    EXPECT_EQ(gpu_pass_name(GpuPass::ssao), "ssao");
    EXPECT_EQ(gpu_pass_name(GpuPass::smoke), "smoke");
    EXPECT_EQ(gpu_pass_name(GpuPass::viewmodel), "viewmodel");
    EXPECT_EQ(gpu_pass_name(GpuPass::post), "post");
    EXPECT_EQ(gpu_pass_name(GpuPass::ui), "ui");
    EXPECT_EQ(gpu_pass_name(GpuPass::count), "unknown");
    for (std::string_view name : kGpuPassNames) {
        EXPECT_FALSE(name.empty());
    }
}

TEST(RenderStats, GpuPassTimesAreNegativeUntilReady) {
    GpuPassTimes times;
    EXPECT_FALSE(times.ready());
    EXPECT_DOUBLE_EQ(times.total_ms(), 0.0);
    times.ms[0] = 1.5;
    times.ms[1] = 2.0;
    EXPECT_FALSE(times.ready());
    EXPECT_DOUBLE_EQ(times.total_ms(), 3.5);
    for (double& value : times.ms) {
        value = 0.5;
    }
    EXPECT_TRUE(times.ready());
    EXPECT_DOUBLE_EQ(times.total_ms(), 4.0);
}

TEST(RenderStats, FrameStatsCountDrawsAndTriangles) {
    RenderFrameStats stats;
    stats.add(GpuPass::world, 300); // 100 triangles
    stats.add(GpuPass::world, 6);   // 2 triangles
    stats.add(GpuPass::viewmodel, 30);
    EXPECT_EQ(stats.draw_calls[static_cast<std::size_t>(GpuPass::world)], 2u);
    EXPECT_EQ(stats.triangles[static_cast<std::size_t>(GpuPass::world)], 102u);
    EXPECT_EQ(stats.draw_calls[static_cast<std::size_t>(GpuPass::viewmodel)], 1u);
    EXPECT_EQ(stats.total_draw_calls, 3u);
    EXPECT_EQ(stats.total_triangles, 112u);
    stats.reset();
    EXPECT_EQ(stats.total_draw_calls, 0u);
    EXPECT_EQ(stats.total_triangles, 0u);
    // Out-of-range passes are ignored rather than corrupting memory.
    stats.add(GpuPass::count, 3);
    EXPECT_EQ(stats.total_draw_calls, 0u);
}

TEST(RenderStats, FormattingIsHumanReadable) {
    EXPECT_EQ(format_mib(0), "0.0 MiB");
    EXPECT_EQ(format_mib(kMib), "1.0 MiB");
    EXPECT_EQ(format_mib(3 * kMib / 2), "1.5 MiB");
    EXPECT_EQ(texture_format_name(TextureFormatClass::bc7), "BC7");
    EXPECT_EQ(texture_format_name(TextureFormatClass::bc5), "BC5");
    EXPECT_EQ(texture_format_name(TextureFormatClass::rgba8), "RGBA8");
    EXPECT_EQ(texture_format_name(TextureFormatClass::rgba16f), "RGBA16");
    EXPECT_EQ(texture_format_name(TextureFormatClass::depth32), "D32");
}

TEST(RenderStats, ReportListsTotalsAndBudget) {
    std::vector<TextureAllocation> items(2);
    items[0].name = "world_colour";
    items[0].format = TextureFormatClass::bc7;
    items[0].width = 512;
    items[0].height = 512;
    items[0].mips = 10;
    items[0].layers = 2;
    items[1].name = "shadow_map";
    items[1].format = TextureFormatClass::depth32;
    items[1].width = 4096;
    items[1].height = 4096;
    items[1].mips = 1;

    const std::uint64_t hero = 1398128;
    const std::uint64_t budget = 64 * kMib;
    const std::string report = texture_memory_report(items, hero, budget);
    EXPECT_NE(report.find("world_colour"), std::string::npos);
    EXPECT_NE(report.find("shadow_map"), std::string::npos);
    EXPECT_NE(report.find("total"), std::string::npos);
    EXPECT_NE(report.find("hero arrays"), std::string::npos);
    EXPECT_NE(report.find("budget"), std::string::npos);
    const std::uint64_t expected = 349552u * 2u + 4096u * 4096u * 4u;
    EXPECT_NE(report.find(format_mib(expected)), std::string::npos);

    const std::string empty = texture_memory_report({}, 0, 0);
    EXPECT_NE(empty.find("total"), std::string::npos);
}
