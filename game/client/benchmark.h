#pragma once

// Reproducible renderer benchmark: accumulation of frame samples after a warm-up and a JSON
// report that tools/dev/render_bench_compare.py can diff. Pure (no SDL, D3D or console), so the
// logic is unit-tested headlessly.

#include "engine/core/frame_stats.h"
#include "engine/renderer/render_stats.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <vector>

namespace ose {

inline constexpr int kBenchmarkSchema = 1;

struct BenchmarkMeta {
    std::string timestamp; // caller supplies a UTC string; empty is written as null
    std::string gpu;       // adapter description
    std::string preset;    // build preset or "unknown"
    std::string map;       // map path
    int width = 0;
    int height = 0;
    double render_scale = 1.0;
    int msaa = 1;
    int shadow_size = 0;
    std::uint64_t texture_bytes = 0;
    std::uint64_t mesh_bytes = 0;
    std::uint32_t material_layers = 0;
    std::uint32_t hero_layers = 0;
    bool hero_enabled = true;
    int warmup_frames = 0;
};

// A benchmark covers the complete capture, unlike the overlay's rolling FrameStats.
// Reserve before capture; sorting/copying happens only when generating the final report.
class BenchmarkStats {
  public:
    void reserve(std::size_t count) {
        samples_.reserve(std::min(count, std::size_t{100000}));
    }
    void add(double milliseconds) {
        if (std::isfinite(milliseconds) && milliseconds >= 0.0) {
            samples_.push_back(milliseconds);
            sum_ += milliseconds;
        }
    }
    [[nodiscard]] std::size_t count() const {
        return samples_.size();
    }
    [[nodiscard]] double average_ms() const {
        return samples_.empty() ? 0.0 : sum_ / static_cast<double>(samples_.size());
    }
    [[nodiscard]] double percentile_ms(double p) const {
        if (samples_.empty() || !std::isfinite(p)) {
            return 0.0;
        }
        auto sorted = samples_;
        const auto index = static_cast<std::size_t>(std::clamp(p, 0.0, 1.0) *
                                                    static_cast<double>(sorted.size() - 1));
        std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(index),
                         sorted.end());
        return sorted[index];
    }
    // Preserve the existing inverse-p99 definition (not the mean of the slowest 1%).
    [[nodiscard]] double one_percent_low_fps() const {
        const double ms = percentile_ms(0.99);
        return ms > 0.0 ? 1000.0 / ms : 0.0;
    }

  private:
    std::vector<double> samples_;
    double sum_ = 0.0;
};

// Frames are dropped until `warmup_frames` have been supplied, so shader compilation and the
// first allocation burst never reach the report. The caller is responsible for feeding one
// sample per rendered frame, in order.
class BenchmarkRun {
  public:
    explicit BenchmarkRun(int warmup_frames = 120, std::size_t expected_samples = 0)
        : warmup_frames_(std::max(0, warmup_frames)) {
        frame_ms_.reserve(expected_samples);
        cpu_ms_.reserve(expected_samples);
        gpu_ms_.reserve(expected_samples);
        for (auto& pass : pass_ms_) {
            pass.reserve(expected_samples);
        }
    }

    // `gpu_serial` is Renderer::gpu_sample_serial(). GPU timings are kept only on frames where it
    // changed: the renderer repeats its last sample until a new one completes, and counting those
    // repeats would weight stale frames into the GPU distributions.
    void add(double frame_ms, double cpu_ms, double gpu_ms, const GpuPassTimes& passes,
             const RenderFrameStats& stats, std::uint64_t gpu_serial) {
        ++frames_seen_;
        const bool fresh = gpu_serial != last_gpu_serial_;
        last_gpu_serial_ = gpu_serial;
        if (frames_seen_ <= warmup_frames_) {
            return;
        }
        ++samples_;
        frame_ms_.add(frame_ms);
        cpu_ms_.add(cpu_ms);
        if (fresh) {
            ++gpu_fresh_frames_;
        }
        if (fresh && gpu_ms >= 0.0) {
            gpu_ms_.add(gpu_ms);
        }
        if (fresh && passes.ready()) {
            for (int pass = 0; pass < kGpuPassCount; ++pass) {
                pass_ms_[static_cast<std::size_t>(pass)].add(
                    passes.ms[static_cast<std::size_t>(pass)]);
            }
        }
        draw_sum_ += stats.total_draw_calls;
        draw_max_ = std::max(draw_max_, stats.total_draw_calls);
        triangle_sum_ += stats.total_triangles;
        triangle_max_ = std::max(triangle_max_, stats.total_triangles);
    }

    [[nodiscard]] int warmup_frames() const {
        return warmup_frames_;
    }
    [[nodiscard]] int frames_seen() const {
        return frames_seen_;
    }
    [[nodiscard]] int samples() const {
        return samples_;
    }
    [[nodiscard]] const BenchmarkStats& frame_ms() const {
        return frame_ms_;
    }
    [[nodiscard]] const BenchmarkStats& cpu_ms() const {
        return cpu_ms_;
    }
    [[nodiscard]] const BenchmarkStats& gpu_ms() const {
        return gpu_ms_;
    }
    // Measured frames in which the renderer delivered a new GPU sample.
    [[nodiscard]] int gpu_fresh_frames() const {
        return gpu_fresh_frames_;
    }
    [[nodiscard]] const std::array<BenchmarkStats, kGpuPassCount>& pass_ms() const {
        return pass_ms_;
    }
    [[nodiscard]] double draw_calls_average() const {
        return samples_ > 0 ? draw_sum_ / static_cast<double>(samples_) : 0.0;
    }
    [[nodiscard]] std::uint32_t draw_calls_max() const {
        return draw_max_;
    }
    [[nodiscard]] double triangles_average() const {
        return samples_ > 0 ? triangle_sum_ / static_cast<double>(samples_) : 0.0;
    }
    [[nodiscard]] std::uint32_t triangles_max() const {
        return triangle_max_;
    }

  private:
    int warmup_frames_ = 0;
    int frames_seen_ = 0;
    int samples_ = 0;
    int gpu_fresh_frames_ = 0;
    std::uint64_t last_gpu_serial_ = 0;
    BenchmarkStats frame_ms_{};
    BenchmarkStats cpu_ms_{};
    BenchmarkStats gpu_ms_{};
    std::array<BenchmarkStats, kGpuPassCount> pass_ms_{};
    double draw_sum_ = 0.0;
    std::uint32_t draw_max_ = 0;
    double triangle_sum_ = 0.0;
    std::uint32_t triangle_max_ = 0;
};

[[nodiscard]] inline std::string json_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    for (const char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                out += std::format("\\u{:04x}", static_cast<unsigned char>(c));
            } else {
                out.push_back(c);
            }
            break;
        }
    }
    return out;
}

[[nodiscard]] inline std::string json_string(std::string_view text) {
    if (text.empty()) {
        return "null";
    }
    return "\"" + json_escape(text) + "\"";
}

// A statistic that may have no samples yet. Empty statistics print as null so a consumer can
// tell "not measured" from "0.000".
[[nodiscard]] inline std::string json_stat(std::size_t count, std::string_view field, double value,
                                           bool last) {
    if (count == 0) {
        return std::format("\"{}\": null{}", field, last ? "" : ",");
    }
    return std::format("\"{}\": {:.3f}{}", field, value, last ? "" : ",");
}

[[nodiscard]] inline std::string benchmark_json(const BenchmarkMeta& meta,
                                                const BenchmarkRun& run) {
    const double fps_average =
        run.frame_ms().average_ms() > 0.0 ? 1000.0 / run.frame_ms().average_ms() : 0.0;
    std::string text = "{\n";
    text += std::format("  \"schema\": {},\n", kBenchmarkSchema);
    text += std::format("  \"timestamp\": {},\n", json_string(meta.timestamp));
    text += std::format("  \"gpu\": {},\n", json_string(meta.gpu));
    text += std::format("  \"preset\": {},\n", json_string(meta.preset));
    text += std::format("  \"map\": {},\n", json_string(meta.map));
    text += std::format("  \"width\": {},\n", meta.width);
    text += std::format("  \"height\": {},\n", meta.height);
    text += std::format("  \"render_scale\": {:.3f},\n", meta.render_scale);
    text += std::format("  \"msaa\": {},\n", meta.msaa);
    text += std::format("  \"shadow_size\": {},\n", meta.shadow_size);
    text += std::format("  \"texture_bytes\": {},\n", meta.texture_bytes);
    text += std::format("  \"mesh_bytes\": {},\n", meta.mesh_bytes);
    text += std::format("  \"material_layers\": {},\n", meta.material_layers);
    text += std::format("  \"hero_layers\": {},\n", meta.hero_layers);
    text += std::format("  \"hero_enabled\": {},\n", meta.hero_enabled ? "true" : "false");
    text += std::format("  \"warmup_frames\": {},\n", meta.warmup_frames);
    text += std::format("  \"frames\": {},\n", run.samples());
    text += "  \"timing_window\": \"full_run\",\n";
    text += "  \"gpu_sample_policy\": \"fresh_only\",\n";
    text += std::format("  \"gpu_fresh_frames\": {},\n", run.gpu_fresh_frames());
    text += std::format("  \"fps_avg\": {:.2f},\n", fps_average);
    text += std::format("  \"fps_1pct_low\": {:.2f},\n", run.frame_ms().one_percent_low_fps());
    const std::size_t frame_count = run.frame_ms().count();
    text +=
        "  " + json_stat(frame_count, "frame_avg_ms", run.frame_ms().average_ms(), false) + "\n";
    text += "  " +
            json_stat(frame_count, "frame_p99_ms", run.frame_ms().percentile_ms(0.99), false) +
            "\n";
    text += "  " + json_stat(run.cpu_ms().count(), "cpu_avg_ms", run.cpu_ms().average_ms(), false) +
            "\n";
    text += "  " +
            json_stat(run.cpu_ms().count(), "cpu_p99_ms", run.cpu_ms().percentile_ms(0.99), false) +
            "\n";
    text += "  " + json_stat(run.gpu_ms().count(), "gpu_avg_ms", run.gpu_ms().average_ms(), false) +
            "\n";
    text += "  " +
            json_stat(run.gpu_ms().count(), "gpu_p99_ms", run.gpu_ms().percentile_ms(0.99), false) +
            "\n";
    text += std::format("  \"draw_calls_avg\": {:.1f},\n", run.draw_calls_average());
    text += std::format("  \"draw_calls_max\": {},\n", run.draw_calls_max());
    text += std::format("  \"triangles_avg\": {:.1f},\n", run.triangles_average());
    text += std::format("  \"triangles_max\": {},\n", run.triangles_max());
    text += "  \"passes\": {\n";
    for (int pass = 0; pass < kGpuPassCount; ++pass) {
        const BenchmarkStats& stats = run.pass_ms()[static_cast<std::size_t>(pass)];
        const std::size_t count = stats.count();
        text += std::format("    \"{}\": {{", kGpuPassNames[static_cast<std::size_t>(pass)]);
        if (count == 0) {
            text += "\"avg_ms\": null, \"p99_ms\": null";
        } else {
            text += std::format("\"avg_ms\": {:.3f}, \"p99_ms\": {:.3f}", stats.average_ms(),
                                stats.percentile_ms(0.99));
        }
        text += pass + 1 == kGpuPassCount ? "}\n" : "},\n";
    }
    text += "  }\n";
    text += "}\n";
    return text;
}

// One-line summary for the log and the exit report.
[[nodiscard]] inline std::string benchmark_summary(const BenchmarkMeta& meta,
                                                   const BenchmarkRun& run) {
    const double fps_average =
        run.frame_ms().average_ms() > 0.0 ? 1000.0 / run.frame_ms().average_ms() : 0.0;
    return std::format(
        "benchmark: {} frames ({} warm-up) {:.1f} fps, 1% low {:.1f}, cpu {:.2f} ms, gpu "
        "{:.2f} ms, draws {:.1f}, tris {:.1f} | {}x{} {} map {}",
        run.samples(), meta.warmup_frames, fps_average, run.frame_ms().one_percent_low_fps(),
        run.cpu_ms().average_ms(), run.gpu_ms().average_ms(), run.draw_calls_average(),
        run.triangles_average(), meta.width, meta.height, meta.gpu.empty() ? "unknown" : meta.gpu,
        meta.map.empty() ? "none" : meta.map);
}

} // namespace ose
