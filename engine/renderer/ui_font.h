#pragma once

#include <imgui.h>

#include <array>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace ose {

// Prefer a clean desktop UI face over ImGui's bitmap default. Missing fonts are
// harmless: the renderer falls back to the built-in atlas.
inline void add_default_ui_font(ImGuiIO& io) {
    if (io.Fonts == nullptr) {
        return;
    }

    // Bundled UI typeface (Barlow Semi Condensed, SIL OFL 1.1, assets/fonts/OFL.txt).
    // Font 0 is the regular UI face; font 1 (bold) is used by the HUD for numbers/titles.
    const ImWchar* bundled_ranges = io.Fonts->GetGlyphRangesDefault();
    std::error_code bundled_error;
    if (std::filesystem::exists("assets/fonts/BarlowSemiCondensed-Medium.ttf", bundled_error) &&
        io.Fonts->AddFontFromFileTTF("assets/fonts/BarlowSemiCondensed-Medium.ttf", 17.0f, nullptr,
                                     bundled_ranges) != nullptr) {
        // Lucide icons (assets/fonts/lucide.ttf, ISC) merged into each face; see icons.h.
        const bool icons = std::filesystem::exists("assets/fonts/lucide.ttf", bundled_error);
        ImFontConfig merge;
        merge.MergeMode = true;
        merge.GlyphOffset = {0.0f, 2.0f};
        if (icons) {
            (void)io.Fonts->AddFontFromFileTTF("assets/fonts/lucide.ttf", 17.0f, &merge);
        }
        if (std::filesystem::exists("assets/fonts/BarlowSemiCondensed-Bold.ttf", bundled_error) &&
            io.Fonts->AddFontFromFileTTF("assets/fonts/BarlowSemiCondensed-Bold.ttf", 17.0f,
                                         nullptr, bundled_ranges) != nullptr &&
            icons) {
            (void)io.Fonts->AddFontFromFileTTF("assets/fonts/lucide.ttf", 17.0f, &merge);
        }
        return;
    }

    std::array<std::filesystem::path, 8> candidates{};
    std::size_t count = 0;
#if defined(_WIN32)
    const char* windir = std::getenv("WINDIR");
    const std::filesystem::path windows_fonts = windir != nullptr
                                                    ? std::filesystem::path{windir} / "Fonts"
                                                    : std::filesystem::path{"C:/Windows/Fonts"};
    candidates[count++] = windows_fonts / "arial.ttf";
    candidates[count++] = windows_fonts / "segoeui.ttf";
    candidates[count++] = windows_fonts / "tahoma.ttf";
    candidates[count++] = windows_fonts / "verdana.ttf";
#elif defined(__APPLE__)
    candidates[count++] = "/System/Library/Fonts/Supplemental/Arial.ttf";
    candidates[count++] = "/Library/Fonts/Arial.ttf";
    candidates[count++] = "/System/Library/Fonts/Supplemental/Verdana.ttf";
#else
    candidates[count++] = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
    candidates[count++] = "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf";
    candidates[count++] = "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf";
    candidates[count++] = "/usr/share/fonts/truetype/msttcorefonts/Arial.ttf";
#endif

    const ImWchar* glyph_ranges = io.Fonts->GetGlyphRangesDefault();
    for (std::size_t i = 0; i < count; ++i) {
        std::error_code error;
        if (!std::filesystem::exists(candidates[i], error)) {
            continue;
        }
        const std::string path = candidates[i].string();
        if (io.Fonts->AddFontFromFileTTF(path.c_str(), 16.0f, nullptr, glyph_ranges) != nullptr) {
            return;
        }
    }

    io.Fonts->AddFontDefault();
}

} // namespace ose
