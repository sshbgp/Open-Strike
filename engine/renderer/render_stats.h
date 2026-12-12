#pragma once

// Renderer instrumentation shared by the D3D11 renderer, the client overlay and the tests.
// Everything here is pure (no D3D11 types), so the headless test binary links it directly.

#include "engine/renderer/bc_texture.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <string_view>

namespace ose {

// Draw passes the renderer times and counts. The order is the GPU submission order inside
// Renderer::draw(); the names are part of the benchmark report and must stay stable.
enum class GpuPass : int {
    shadow = 0,
    world,
    characters,
    ssao,
    smoke,
    viewmodel,
    post,
    ui,
    count
};
inline constexpr int kGpuPassCount = 8;
inline constexpr std::array<std::string_view, kGpuPassCount> kGpuPassNames{
    "shadow", "world", "characters", "ssao", "smoke", "viewmodel", "post", "ui"};

[[nodiscard]] inline std::string_view gpu_pass_name(GpuPass pass) {
    const int index = static_cast<int>(pass);
    if (index < 0 || index >= kGpuPassCount) {
        return "unknown";
    }
    return kGpuPassNames[static_cast<std::size_t>(index)];
}

// Milliseconds per pass for the last completed GPU frame. Negative means "not available yet"
// (no timestamp pair has completed, a disjoint result was dropped, or timing is off).
struct GpuPassTimes {
    std::array<double, kGpuPassCount> ms{-1.0, -1.0, -1.0, -1.0,
                                          -1.0, -1.0, -1.0, -1.0};

    [[nodiscard]] bool ready() const {
        for (const double value : ms) {
            if (value < 0.0) {
                return false;
            }
        }
        return true;
    }

    // Sum of the passes that are ready; zero when none are.
    [[nodiscard]] double total_ms() const {
        double total = 0.0;
        for (const double value : ms) {
            if (value >= 0.0) {
                total += value;
            }
        }
        return total;
    }
};

// What the renderer submitted last frame. UI (ImGui) draws are intentionally excluded: the
// library owns its own draw list and the number would not describe our passes.
struct RenderFrameStats {
    std::array<std::uint32_t, kGpuPassCount> draw_calls{};
    std::array<std::uint32_t, kGpuPassCount> triangles{};
    std::uint32_t total_draw_calls = 0;
    std::uint32_t total_triangles = 0;

    void reset() {
        *this = RenderFrameStats{};
    }

    // One indexed draw with `index_count` indices (three per triangle), or one fullscreen
    // triangle when `index_count` is 3 and the caller uses a non-indexed draw.
    void add(GpuPass pass, std::uint32_t index_count) {
        const int index = static_cast<int>(pass);
        if (index < 0 || index >= kGpuPassCount) {
            return;
        }
        const auto slot = static_cast<std::size_t>(index);
        ++draw_calls[slot];
        const std::uint32_t triangles_drawn = index_count / 3u;
        triangles[slot] += triangles_drawn;
        ++total_draw_calls;
        total_triangles += triangles_drawn;
    }
};

// Storage class the texture accounting understands. BC7 and BC5 are both 16 bytes per 4x4
// block; rgba8 and depth32 are four bytes per pixel, rgba16f is eight.
enum class TextureFormatClass { bc7 = 0, bc5, rgba8, rgba16f, depth32 };

[[nodiscard]] inline std::string_view texture_format_name(TextureFormatClass format) {
    switch (format) {
    case TextureFormatClass::bc7:
        return "BC7";
    case TextureFormatClass::bc5:
        return "BC5";
    case TextureFormatClass::rgba8:
        return "RGBA8";
    case TextureFormatClass::rgba16f:
        return "RGBA16";
    case TextureFormatClass::depth32:
        return "D32";
    }
    return "?";
}

// Bytes for one texture (all mips, array layers and MSAA samples). Matches the allocation
// `CreateTexture2D` makes; it is not a driver-reported figure.
[[nodiscard]] inline std::uint64_t texture_bytes(TextureFormatClass format, std::uint32_t width,
                                                 std::uint32_t height, std::uint32_t mips,
                                                 std::uint32_t layers, std::uint32_t samples) {
    const std::uint32_t mip_count = std::max(1u, mips);
    std::uint64_t total = 0;
    for (std::uint32_t mip = 0; mip < mip_count; ++mip) {
        const std::uint32_t level_w = std::max(1u, width >> mip);
        const std::uint32_t level_h = std::max(1u, height >> mip);
        if (format == TextureFormatClass::bc7 || format == TextureFormatClass::bc5) {
            total += bc_level_bytes(level_w, level_h);
        } else {
            const std::uint64_t bytes_per_pixel =
                format == TextureFormatClass::rgba16f ? 8u : 4u;
            total += static_cast<std::uint64_t>(level_w) * level_h * bytes_per_pixel;
        }
    }
    return total * std::max(1u, layers) * std::max(1u, samples);
}

struct TextureAllocation {
    std::string name;
    TextureFormatClass format = TextureFormatClass::rgba8;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t mips = 1;
    std::uint32_t layers = 1;
    std::uint32_t samples = 1;

    [[nodiscard]] std::uint64_t bytes() const {
        return texture_bytes(format, width, height, mips, layers, samples);
    }
};

[[nodiscard]] inline std::string format_mib(std::uint64_t bytes) {
    return std::format("{:.1f} MiB", static_cast<double>(bytes) / (1024.0 * 1024.0));
}

// Human-readable texture budget. `hero_budget_bytes` is the configured cap for the 1024 px
// hero arrays (0 when they are disabled); `mesh_bytes` adds the vertex/index buffer total.
[[nodiscard]] inline std::string texture_memory_report(std::span<const TextureAllocation> items,
                                                       std::uint64_t hero_bytes,
                                                       std::uint64_t hero_budget_bytes,
                                                       std::uint64_t mesh_bytes = 0) {
    std::uint64_t total = 0;
    std::string text = "texture memory\n";
    for (const TextureAllocation& item : items) {
        const std::uint64_t bytes = item.bytes();
        total += bytes;
        text += std::format("  {:<22} {:<5} {}x{} x{} x{}  {:>9}\n", item.name,
                            texture_format_name(item.format), item.width, item.height, item.mips,
                            item.layers, format_mib(bytes));
    }
    text += std::format("  {:<22} {:>34}\n", "texture total", format_mib(total));
    text +=
        std::format("  {:<22} {:>34}\n", "hero arrays",
                    format_mib(hero_bytes) + " of " + format_mib(hero_budget_bytes) + " budget");
    if (mesh_bytes > 0) {
        text += std::format("  {:<22} {:>34}\n", "mesh buffers", format_mib(mesh_bytes));
        text += std::format("  {:<22} {:>34}\n", "resident", format_mib(total + mesh_bytes));
    }
    return text;
}

} // namespace ose
