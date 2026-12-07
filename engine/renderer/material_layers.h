#pragma once

// Material texture-array layers shared by the renderers, the map mesher and the glTF loader.
//
// Layer order: the built-in names below first (their indices are stable, so existing maps and
// models never change), then every other image in assets/materials/ sorted by file name.
// Layers from kPhotoMaterialFirst on are photographic textures whose colour is used directly;
// earlier layers are legacy detail textures (luminance only, tinted by the map).

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace ose {

inline constexpr std::array<std::string_view, 29> kBuiltinMaterialNames{
    "default",     "concrete",      "brick",    "metal",      "wood",          "floor",
    "trim",        "glass",         "dev_grey", "dev_orange", "gravel",        "dirt",
    "grass",       "corrugated",    "plywood",  "rubber",     "painted_metal", "range_concrete",
    "sandbag",     "diamond_plate", "rust",     "ground",     "rock",          "asphalt",
    "stone_block", "cast_concrete", "foliage",  "conifer",    "grass_blades"};
inline constexpr unsigned kPhotoMaterialFirst = 10;
// Upper bound on layers. At 512 px with mips one map is 1,398,100 bytes
// uncompressed and 349,552 bytes as BC7 or BC5.
inline constexpr std::size_t kMaxMaterialLayers = 256;

// Lower-case base name: "os_Gravel.001" -> "gravel".
[[nodiscard]] inline std::string material_key(std::string_view name) {
    std::string key;
    for (const char c : name) {
        if (c == '.') {
            break;
        }
        key.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (key.starts_with("os_")) {
        key = key.substr(3);
    }
    return key;
}

// "<layer>_normal" and "<layer>_orm" files are extra maps of a layer, not layers themselves.
[[nodiscard]] inline bool is_material_map_key(std::string_view key) {
    return key.ends_with("_normal") || key.ends_with("_orm");
}

// All layer names, scanned once from assets/materials/ (relative to the working directory).
[[nodiscard]] inline const std::vector<std::string>& material_layer_names() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> out(kBuiltinMaterialNames.begin(), kBuiltinMaterialNames.end());
        std::vector<std::string> extra;
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator{"assets/materials", ec}) {
            std::string ext = entry.path().extension().string();
            for (char& c : ext) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            if (ext != ".jpg" && ext != ".jpeg" && ext != ".png" && ext != ".tga") {
                continue;
            }
            std::string key = material_key(entry.path().stem().string());
            if (is_material_map_key(key)) {
                continue; // normal / ORM map for another layer
            }
            if (std::find(out.begin(), out.end(), key) == out.end() &&
                std::find(extra.begin(), extra.end(), key) == extra.end()) {
                extra.push_back(std::move(key));
            }
        }
        std::sort(extra.begin(), extra.end());
        for (std::string& key : extra) {
            if (out.size() >= kMaxMaterialLayers) {
                break;
            }
            out.push_back(std::move(key));
        }
        return out;
    }();
    return names;
}

// Layer for a material name ("os_gravel", "gravel", "Gravel.001" ...); -1 if unknown.
[[nodiscard]] inline int material_layer_index(std::string_view name) {
    const std::string key = material_key(name);
    const std::vector<std::string>& names = material_layer_names();
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (names[i] == key) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

} // namespace ose
