#include "game/client/perf_overlay.h"

#include <gtest/gtest.h>

namespace {

TEST(PerfOverlay, ShowFpsMatchesSourceTextAndColor) {
    EXPECT_EQ(ose::showfps_level_name("assets/maps/de_dust2.wmap"), "maps/de_dust2.omap");
    EXPECT_EQ(ose::showfps_level_name("assets/maps/de_dust2.omap"), "maps/de_dust2.omap");
    EXPECT_EQ(ose::showfps_text(69, "maps/de_dust2.omap"), " 69 fps on maps/de_dust2.omap");
    EXPECT_EQ(ose::showfps_text(299, "maps/de_dust2.omap"), "299 fps on maps/de_dust2.omap");
    EXPECT_EQ(ose::showfps_text_smooth(128, 90, 200, "maps/de_dust2.omap"),
              "128 fps ( 90, 200) on maps/de_dust2.omap");

    const ose::FpsColor green = ose::showfps_color(60);
    EXPECT_EQ(green.r, 0);
    EXPECT_EQ(green.g, 255);
    EXPECT_EQ(green.b, 0);
    const ose::FpsColor yellow = ose::showfps_color(50);
    EXPECT_EQ(yellow.r, 255);
    EXPECT_EQ(yellow.g, 255);
    EXPECT_EQ(yellow.b, 0);
    const ose::FpsColor red = ose::showfps_color(49);
    EXPECT_EQ(red.r, 255);
    EXPECT_EQ(red.g, 0);
    EXPECT_EQ(red.b, 0);
}

TEST(PerfOverlay, PerfOverlayShowsCpuGpuAndOnePercentLow) {
    const ose::PerfOverlayLines on =
        ose::perf_overlay_lines(240, 180.0, 1.25, 3.5, true, 2.0, 4.25);
    EXPECT_EQ(on.fps, "240 fps  1% low 180");
    EXPECT_EQ(on.cpu, "cpu 1.25 ms  p99 3.50");
    EXPECT_EQ(on.gpu, "gpu 2.00 ms  p99 4.25");

    const ose::PerfOverlayLines waiting =
        ose::perf_overlay_lines(60, 55.0, 4.0, 8.0, false, 0.0, 0.0);
    EXPECT_EQ(waiting.fps, "60 fps  1% low 55");
    EXPECT_EQ(waiting.gpu, "gpu n/a");
}

TEST(PerfOverlay, PassAndDrawLinesDescribeTheFrame) {
    ose::GpuPassTimes times;
    EXPECT_EQ(ose::perf_pass_line(times), "gpu passes n/a");
    for (double& value : times.ms) {
        value = 0.5;
    }
    EXPECT_EQ(ose::perf_pass_line(times),
              "passes shadow 0.50 world 0.50 characters 0.50 ssao 0.50 smoke 0.50 viewmodel 0.50 "
              "post 0.50 ui 0.50");

    ose::RenderFrameStats stats;
    stats.total_draw_calls = 120;
    stats.total_triangles = 25000;
    const std::string draws = ose::perf_draw_line(stats, 16u * 1024u * 1024u, 2u * 1024u * 1024u);
    EXPECT_EQ(draws, "draws 120  tris 25000  tex 16.0 MiB  mesh 2.0 MiB");
}

TEST(PerfOverlay, NetGraphSitsOnTheBottomLikeTheReference) {
    const ose::OverlayAnchor right = ose::net_graph_anchor(1920.0f, 1080.0f, 1, 64);
    EXPECT_FLOAT_EQ(right.x, 1918.0f);
    EXPECT_FLOAT_EQ(right.y, 1016.0f);
    EXPECT_FLOAT_EQ(right.pivot_x, 1.0f);
    EXPECT_FLOAT_EQ(right.pivot_y, 1.0f);

    const ose::OverlayAnchor left = ose::net_graph_anchor(1920.0f, 1080.0f, 0, 64);
    EXPECT_FLOAT_EQ(left.x, 2.0f);
    EXPECT_FLOAT_EQ(left.pivot_x, 0.0f);

    const ose::OverlayAnchor center = ose::net_graph_anchor(1920.0f, 1080.0f, 2, 64);
    EXPECT_FLOAT_EQ(center.x, 960.0f);
    EXPECT_FLOAT_EQ(center.pivot_x, 0.5f);

    const ose::OverlayAnchor pixels = ose::net_graph_anchor(1920.0f, 1080.0f, 300, 128);
    EXPECT_FLOAT_EQ(pixels.x, 300.0f);
    EXPECT_FLOAT_EQ(pixels.y, 952.0f);
    EXPECT_FLOAT_EQ(pixels.pivot_x, 0.0f);
}

} // namespace
