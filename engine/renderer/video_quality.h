#pragma once

// Quality choices the renderer actually consumes. The numbers match the advanced video menu.

#include <algorithm>
#include <cmath>

namespace ose {

enum class VideoPreset : int { low = 0, medium, high, very_high, custom };

struct VideoQuality {
    int anti_aliasing = 1;     // 0 none, 1 2x MSAA, 2 4x MSAA, 3 8x MSAA
    int shadow_quality = 2;    // 0 low .. 3 very high
    int dynamic_shadows = 1;   // 0 off, 1 all
    int model_detail = 2;      // 0 low, 1 medium, 2 high (mip bias)
    int texture_filtering = 4; // 0 bilinear .. 5 anisotropic 16x
    int shader_detail = 1;     // 0 low (no image-based specular), 1 high
    int particle_detail = 2;   // 0 low, 1 medium, 2 high
    int ambient_occlusion = 2; // 0 off, 1 medium, 2 high
    int parallax = 0;          // 0 off, 1 parallax from the normal map
    int hdr = 1;               // 0 performance (Reinhard), 1 quality (ACES)
    int fsr = 0;               // 0 native, 1 ultra quality .. 4 performance
};

// Only the blurred lobby background is downscaled. ImGui still uses the backbuffer.
[[nodiscard]] inline VideoQuality lobby_quality(VideoQuality quality) {
    quality.anti_aliasing = 0;
    quality.fsr = std::max(quality.fsr, 2);
    quality.ambient_occlusion = 0;
    quality.parallax = 0;
    return quality;
}

[[nodiscard]] inline float menu_frame_limit(float gameplay, float menu) {
    const float cap = menu > 0.0f ? std::min(menu, 240.0f) : 60.0f;
    return gameplay > 0.0f ? std::min(gameplay, cap) : cap;
}

inline constexpr VideoQuality kVideoPresets[] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4},
    {1, 1, 1, 1, 2, 1, 1, 1, 0, 0, 0},
    {2, 2, 1, 2, 4, 1, 2, 2, 1, 1, 0},
    {3, 3, 1, 2, 5, 1, 2, 2, 1, 1, 0},
};

[[nodiscard]] inline bool operator==(const VideoQuality& a, const VideoQuality& b) {
    return a.anti_aliasing == b.anti_aliasing && a.shadow_quality == b.shadow_quality &&
           a.dynamic_shadows == b.dynamic_shadows && a.model_detail == b.model_detail &&
           a.texture_filtering == b.texture_filtering && a.shader_detail == b.shader_detail &&
           a.particle_detail == b.particle_detail && a.ambient_occlusion == b.ambient_occlusion &&
           a.parallax == b.parallax && a.hdr == b.hdr && a.fsr == b.fsr;
}

[[nodiscard]] inline VideoPreset matching_video_preset(const VideoQuality& quality) {
    for (int i = 0; i < 4; ++i) {
        if (quality == kVideoPresets[i]) {
            return static_cast<VideoPreset>(i);
        }
    }
    return VideoPreset::custom;
}

[[nodiscard]] inline int msaa_sample_count(int mode) {
    switch (std::clamp(mode, 0, 3)) {
    case 1:
        return 2;
    case 2:
        return 4;
    case 3:
        return 8;
    default:
        return 1;
    }
}

// FSR 1 area scales: ultra quality 1.3, quality 1.5, balanced 1.7, performance 2.
[[nodiscard]] inline float fsr_render_scale(int mode) {
    switch (std::clamp(mode, 0, 4)) {
    case 1:
        return 1.0f / 1.3f;
    case 2:
        return 1.0f / 1.5f;
    case 3:
        return 1.0f / 1.7f;
    case 4:
        return 1.0f / 2.0f;
    default:
        return 1.0f;
    }
}

// Positive bias picks a blurrier mip (less detail). High detail sharpens one quarter mip.
[[nodiscard]] inline float model_lod_bias(int detail) {
    switch (std::clamp(detail, 0, 2)) {
    case 0:
        return 1.0f;
    case 1:
        return 0.0f;
    default:
        return -0.25f;
    }
}

[[nodiscard]] inline float ambient_occlusion_strength(int mode) {
    switch (std::clamp(mode, 0, 2)) {
    case 1:
        return 0.65f;
    case 2:
        return 1.0f;
    default:
        return 0.0f;
    }
}

// Disabled queues three frames. Enabled and Enabled + Boost queue one.
[[nodiscard]] inline int frame_latency(int mode) {
    return mode <= 0 ? 3 : 1;
}

// Enabled + Boost asks the GPU scheduler for the highest thread priority.
[[nodiscard]] inline int gpu_thread_priority(int mode) {
    return mode >= 2 ? 7 : 0;
}

} // namespace ose
