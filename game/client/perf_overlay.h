#pragma once

// the reference game cl_showfps and net_graph placement. Source draws the fps line with
// CFPSPanel at (2, 2) as "%3i fps on %s", and net_graph from the bottom edge.

#include "engine/renderer/render_stats.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>

namespace ose {

struct FpsColor {
    unsigned char r = 255;
    unsigned char g = 0;
    unsigned char b = 0;
};

// Source GetFPSColor at DX9, which is what the reference game used: green from 60, yellow from 50.
[[nodiscard]] inline FpsColor showfps_color(int fps) {
    if (fps >= 60) {
        return {0, 255, 0};
    }
    if (fps >= 50) {
        return {255, 255, 0};
    }
    return {255, 0, 0};
}

// engine->GetLevelName() is "maps/<name>.omap", the compiled map name.
[[nodiscard]] inline std::string showfps_level_name(std::string_view map_path) {
    std::string stem{std::filesystem::path{std::string{map_path}}.stem().string()};
    if (stem.empty()) {
        stem = "unknown";
    }
    return "maps/" + stem + ".omap";
}

[[nodiscard]] inline std::string showfps_text(int fps, std::string_view level_name) {
    return std::format("{:3} fps on {}", fps, level_name);
}

// cl_showfps 2: smoothed fps, then the lowest and highest frame seen, then the map.
[[nodiscard]] inline std::string showfps_text_smooth(int fps, int low, int high,
                                                     std::string_view level_name) {
    return std::format("{:3} fps ({:3}, {:3}) on {}", fps, low, high, level_name);
}

struct PerfOverlayLines {
    std::string fps;
    std::string cpu;
    std::string gpu;
};

// r_perf_overlay. FPS and the 1% low come from the wall-clock frame interval.
// CPU and GPU are separate. gpu_ready is false until a timestamp query completes.
[[nodiscard]] inline PerfOverlayLines perf_overlay_lines(int fps, double one_percent_low_fps,
                                                         double cpu_avg_ms, double cpu_p99_ms,
                                                         bool gpu_ready, double gpu_avg_ms,
                                                         double gpu_p99_ms) {
    PerfOverlayLines lines;
    lines.fps = std::format("{} fps  1% low {:.0f}", fps, one_percent_low_fps);
    lines.cpu = std::format("cpu {:.2f} ms  p99 {:.2f}", cpu_avg_ms, cpu_p99_ms);
    lines.gpu = gpu_ready ? std::format("gpu {:.2f} ms  p99 {:.2f}", gpu_avg_ms, gpu_p99_ms)
                          : std::string{"gpu n/a"};
    return lines;
}

// r_perf_overlay 2: one line with the per-pass GPU milliseconds. Values are negative until a
// timestamp sample completes; the line says so instead of printing garbage.
[[nodiscard]] inline std::string perf_pass_line(const GpuPassTimes& times) {
    if (!times.ready()) {
        return "gpu passes n/a";
    }
    std::string text = "passes";
    for (int pass = 0; pass < kGpuPassCount; ++pass) {
        text += std::format(" {} {:.2f}", kGpuPassNames[static_cast<std::size_t>(pass)],
                            times.ms[static_cast<std::size_t>(pass)]);
    }
    return text;
}

// r_perf_overlay 2: draws, triangles and resident renderer memory for the last frame.
[[nodiscard]] inline std::string perf_draw_line(const RenderFrameStats& stats,
                                                std::uint64_t texture_bytes,
                                                std::uint64_t mesh_bytes) {
    return std::format("draws {}  tris {}  tex {}  mesh {}", stats.total_draw_calls,
                       stats.total_triangles, format_mib(texture_bytes), format_mib(mesh_bytes));
}

struct OverlayAnchor {
    float x = 0.0f;
    float y = 0.0f;
    float pivot_x = 1.0f;
    float pivot_y = 1.0f;
};

// net_graphpos: 0 left, 1 right, 2 center, 3+ pixels from the left.
// net_graphheight: pixels from the bottom of the screen up to the bottom of the panel.
[[nodiscard]] inline OverlayAnchor net_graph_anchor(float screen_w, float screen_h, int pos,
                                                    int height_px) {
    OverlayAnchor anchor;
    const int lifted = std::clamp(height_px, 0, static_cast<int>(std::max(screen_h, 0.0f)));
    anchor.y = screen_h - static_cast<float>(lifted);
    anchor.pivot_y = 1.0f;
    if (pos <= 0) {
        anchor.x = 2.0f;
        anchor.pivot_x = 0.0f;
    } else if (pos == 2) {
        anchor.x = screen_w * 0.5f;
        anchor.pivot_x = 0.5f;
    } else if (pos >= 3) {
        anchor.x = static_cast<float>(pos);
        anchor.pivot_x = 0.0f;
    } else {
        anchor.x = std::max(screen_w - 2.0f, 0.0f);
        anchor.pivot_x = 1.0f;
    }
    return anchor;
}

} // namespace ose
