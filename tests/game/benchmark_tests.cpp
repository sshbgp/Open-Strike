#include "game/client/benchmark.h"

#include <gtest/gtest.h>

#include <string>

using namespace ose;

namespace {

RenderFrameStats make_stats(std::uint32_t draws, std::uint32_t triangles) {
    RenderFrameStats stats;
    stats.total_draw_calls = draws;
    stats.total_triangles = triangles;
    return stats;
}

GpuPassTimes ready_passes(double ms) {
    GpuPassTimes times;
    for (double& value : times.ms) {
        value = ms;
    }
    return times;
}

} // namespace

TEST(Benchmark, WarmupFramesAreDiscarded) {
    BenchmarkRun run(3);
    for (int i = 0; i < 3; ++i) {
        run.add(100.0, 10.0, 10.0, ready_passes(1.0), make_stats(10, 100));
    }
    EXPECT_EQ(run.frames_seen(), 3);
    EXPECT_EQ(run.samples(), 0);
    EXPECT_EQ(run.frame_ms().count(), 0u);

    run.add(8.0, 1.0, 2.0, ready_passes(0.5), make_stats(20, 200));
    EXPECT_EQ(run.frames_seen(), 4);
    EXPECT_EQ(run.samples(), 1);
    EXPECT_DOUBLE_EQ(run.frame_ms().average_ms(), 8.0);
    EXPECT_DOUBLE_EQ(run.draw_calls_average(), 20.0);
    EXPECT_EQ(run.draw_calls_max(), 20u);
    EXPECT_DOUBLE_EQ(run.triangles_average(), 200.0);
}

TEST(Benchmark, ZeroWarmupKeepsEveryFrame) {
    BenchmarkRun run(0);
    run.add(16.0, 2.0, 3.0, ready_passes(0.5), make_stats(1, 3));
    run.add(8.0, 4.0, 5.0, ready_passes(0.5), make_stats(3, 9));
    EXPECT_EQ(run.samples(), 2);
    EXPECT_DOUBLE_EQ(run.frame_ms().average_ms(), 12.0);
    EXPECT_DOUBLE_EQ(run.draw_calls_average(), 2.0);
    EXPECT_EQ(run.draw_calls_max(), 3u);
    EXPECT_DOUBLE_EQ(run.triangles_average(), 6.0);
    EXPECT_EQ(run.triangles_max(), 9u);
}

TEST(Benchmark, MissingGpuSamplesDoNotBecomeZero) {
    BenchmarkRun run(0);
    GpuPassTimes unavailable;
    RenderFrameStats stats;
    stats.total_draw_calls = 1;
    run.add(10.0, 2.0, -1.0, unavailable, stats);
    EXPECT_EQ(run.gpu_ms().count(), 0u);
    EXPECT_EQ(run.pass_ms()[0].count(), 0u);
    EXPECT_EQ(run.samples(), 1);
    const std::string json = benchmark_json(BenchmarkMeta{}, run);
    EXPECT_NE(json.find("\"gpu_avg_ms\": null"), std::string::npos);
    EXPECT_NE(json.find("\"shadow\": {\"avg_ms\": null"), std::string::npos);
}

TEST(Benchmark, JsonContainsMetaAndSamples) {
    BenchmarkMeta meta;
    meta.timestamp = "2026-12-08T12:00:00Z";
    meta.gpu = "Test GPU";
    meta.preset = "windows-gcc-release";
    meta.map = "assets/maps/render_bench.wmap";
    meta.width = 1920;
    meta.height = 1080;
    meta.render_scale = 1.0;
    meta.msaa = 4;
    meta.shadow_size = 4096;
    meta.texture_bytes = 123456;
    meta.mesh_bytes = 789;
    meta.material_layers = 135;
    meta.hero_layers = 32;
    meta.warmup_frames = 2;

    BenchmarkRun run(2);
    for (int i = 0; i < 4; ++i) {
        run.add(8.0, 2.0, 6.0, ready_passes(1.0), make_stats(40, 4000));
    }
    const std::string json = benchmark_json(meta, run);
    EXPECT_NE(json.find("\"schema\": 1"), std::string::npos);
    EXPECT_NE(json.find("\"gpu\": \"Test GPU\""), std::string::npos);
    EXPECT_NE(json.find("\"preset\": \"windows-gcc-release\""), std::string::npos);
    EXPECT_NE(json.find("\"map\": \"assets/maps/render_bench.wmap\""), std::string::npos);
    EXPECT_NE(json.find("\"width\": 1920"), std::string::npos);
    EXPECT_NE(json.find("\"msaa\": 4"), std::string::npos);
    EXPECT_NE(json.find("\"material_layers\": 135"), std::string::npos);
    EXPECT_NE(json.find("\"hero_layers\": 32"), std::string::npos);
    EXPECT_NE(json.find("\"warmup_frames\": 2"), std::string::npos);
    EXPECT_NE(json.find("\"frames\": 2"), std::string::npos);
    EXPECT_NE(json.find("\"fps_avg\": 125.00"), std::string::npos);
    EXPECT_NE(json.find("\"gpu_avg_ms\": 6.000"), std::string::npos);
    EXPECT_NE(json.find("\"draw_calls_avg\": 40.0"), std::string::npos);
    EXPECT_NE(json.find("\"triangles_max\": 4000"), std::string::npos);
    EXPECT_NE(json.find("\"viewmodel\": {\"avg_ms\": 1.000"), std::string::npos);
    // Balanced braces: the document is valid JSON shaped.
    int depth = 0;
    bool in_string = false;
    for (std::size_t i = 0; i < json.size(); ++i) {
        const char c = json[i];
        if (in_string) {
            if (c == '\\') {
                ++i;
            } else if (c == '"') {
                in_string = false;
            }
            continue;
        }
        if (c == '"') {
            in_string = true;
        } else if (c == '{') {
            ++depth;
        } else if (c == '}') {
            --depth;
        }
        EXPECT_GE(depth, 0);
    }
    EXPECT_EQ(depth, 0);
}

TEST(Benchmark, JsonEscapesStrings) {
    EXPECT_EQ(json_escape("plain"), "plain");
    EXPECT_EQ(json_escape("a\"b"), "a\\\"b");
    EXPECT_EQ(json_escape("a\\b"), "a\\\\b");
    EXPECT_EQ(json_escape("a\nb\tc"), "a\\nb\\tc");
    EXPECT_EQ(json_escape(std::string{"x\0y", 3}), "x\\u0000y");
    EXPECT_EQ(json_string(""), "null");
    EXPECT_EQ(json_string("gpu"), "\"gpu\"");
}

TEST(Benchmark, SummaryNamesTheRun) {
    BenchmarkMeta meta;
    meta.gpu = "Test GPU";
    meta.map = "assets/maps/render_bench.wmap";
    meta.width = 1280;
    meta.height = 720;
    meta.warmup_frames = 1;
    BenchmarkRun run(1);
    run.add(100.0, 10.0, 10.0, ready_passes(1.0), make_stats(1, 1));
    run.add(8.0, 2.0, 6.0, ready_passes(1.0), make_stats(2, 2));
    const std::string summary = benchmark_summary(meta, run);
    EXPECT_NE(summary.find("1 frames"), std::string::npos);
    EXPECT_NE(summary.find("125.0 fps"), std::string::npos);
    EXPECT_NE(summary.find("Test GPU"), std::string::npos);
    EXPECT_NE(summary.find("render_bench.wmap"), std::string::npos);
}
