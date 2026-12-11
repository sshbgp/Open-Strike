#pragma once

// 1024 px "hero" material layers. The world keeps sampling the 512 px arrays; a layer listed in
// assets/materials/hero_layers.txt is uploaded a second time at 1024 px when its source is large
// enough to benefit. The renderer maps material layer -> hero array slice through a small
// constant buffer, so no vertex, map or model asset changes and the 512 px path stays byte
// identical.
//
// Pure header (no D3D11 types) so the plan and the manifest parser are unit-tested headlessly.

#include "engine/renderer/bc_texture.h"
#include "engine/renderer/material_layers.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ose {

inline constexpr std::uint32_t kHeroTextureSize = 1024;
inline constexpr std::uint32_t kHeroMipLevels = 11; // 1024 -> 1
// One BC7 or BC5 array chain at 1024 px with all mips.
inline constexpr std::uint64_t kHeroArrayBytes = bc_chain_bytes(kHeroTextureSize, kHeroMipLevels);
// Both axes must reach this size. A 1024x512 source is still half resolution vertically, so it
// stays on the 512 px path instead of spending memory for a one-axis gain.
inline constexpr std::uint32_t kHeroMinimumSourceSize = 1024;

// Source resolution of one material layer, measured from the files the loader reads.
// 0 means "no source file"; the renderer falls back to flat or procedural data at 512 px.
// `layer` is the material layer index (0 .. material_layer_names().size()-1); negative is
// rejected so a caller cannot build a plan that indexes outside the material arrays.
struct HeroSourceInfo {
    int layer = -1;
    std::string name;
    std::uint32_t colour_size = 0; // min(width, height) of <name>.{png,jpg,jpeg,tga}
    std::uint32_t normal_size = 0; // min(width, height) of <name>_normal.*
};

// colour_layers/normal_layers hold the material layer indices in hero-array slice order, so
// slice s of the hero colour array belongs to layer colour_layers[s].
struct HeroLayerPlan {
    std::vector<int> colour_layers;
    std::vector<int> normal_layers;
    std::uint64_t bytes = 0;
    std::vector<std::string> warnings;

    [[nodiscard]] bool empty() const {
        return colour_layers.empty() && normal_layers.empty();
    }

    // Distinct layers with at least one hero map.
    [[nodiscard]] std::size_t layer_count() const {
        std::vector<int> all = colour_layers;
        all.insert(all.end(), normal_layers.begin(), normal_layers.end());
        std::sort(all.begin(), all.end());
        all.erase(std::unique(all.begin(), all.end()), all.end());
        return all.size();
    }
};

// One manifest line: trimmed, lower case, "os_" prefix removed, cut at the first '.'. Returns
// an empty string for comments, blank lines and whitespace.
[[nodiscard]] inline std::string normalize_hero_name(std::string_view line) {
    const std::size_t first = line.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        return {};
    }
    const std::size_t last = line.find_last_not_of(" \t\r\n");
    std::string_view text = line.substr(first, last - first + 1);
    if (text.starts_with("#") || text.starts_with("//")) {
        return {};
    }
    // `material_key` lower-cases, stops at '.', and strips the "os_" prefix.
    return material_key(text);
}

// Reads a hero manifest: one layer name per line, `#` comments, duplicates dropped in first-seen
// order (the order is the selection priority when the budget is too small).
[[nodiscard]] inline std::vector<std::string> parse_hero_manifest(std::string_view text) {
    std::vector<std::string> names;
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        const std::string_view line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        std::string name = normalize_hero_name(line);
        if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end()) {
            names.push_back(std::move(name));
        }
    }
    return names;
}

// Selects hero layers in manifest order until the byte budget is exhausted. A layer is skipped
// (with a warning) when it is unknown, has no >=1024 px source, or does not fit the budget.
[[nodiscard]] inline HeroLayerPlan plan_hero_layers(std::span<const HeroSourceInfo> sources,
                                                    std::span<const std::string> requested,
                                                    std::uint64_t budget_bytes) {
    HeroLayerPlan plan;
    for (const std::string& raw : requested) {
        const std::string name = material_key(raw);
        if (name.empty()) {
            continue;
        }
        const auto found = std::find_if(sources.begin(), sources.end(),
                                        [&](const auto& source) { return source.name == name; });
        if (found == sources.end() || found->layer < 0) {
            plan.warnings.push_back("hero layer '" + name + "' is not a material layer");
            continue;
        }
        const bool hero_colour = found->colour_size >= kHeroMinimumSourceSize;
        const bool hero_normal = found->normal_size >= kHeroMinimumSourceSize;
        if (!hero_colour && !hero_normal) {
            plan.warnings.push_back("hero layer '" + name +
                                    "' has no 1024 px source; stays at 512 px");
            continue;
        }
        const std::uint64_t cost =
            (hero_colour ? kHeroArrayBytes : 0u) + (hero_normal ? kHeroArrayBytes : 0u);
        if (plan.bytes + cost > budget_bytes) {
            plan.warnings.push_back("hero layer '" + name + "' skipped: budget " +
                                    std::to_string(budget_bytes) + " bytes");
            continue;
        }
        if (hero_colour) {
            plan.colour_layers.push_back(found->layer);
        }
        if (hero_normal) {
            plan.normal_layers.push_back(found->layer);
        }
        plan.bytes += cost;
    }
    return plan;
}

} // namespace ose
