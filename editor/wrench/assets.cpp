#include "editor/wrench/assets.h"

#include <algorithm>
#include <cctype>
#include <system_error>

namespace ose::editor {
namespace {

[[nodiscard]] std::string lower_extension(const std::filesystem::path& path) {
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
    return extension;
}

} // namespace

std::vector<std::string> AssetDatabase::default_roots() {
    return {"assets/models",  "assets/props",   "assets/materials", "assets/maps",
            "assets/weapons", "assets/prefabs", "assets/imported"};
}

AssetKind AssetDatabase::classify(const std::filesystem::path& path) {
    const std::string extension = lower_extension(path);
    if (extension == ".gltf" || extension == ".glb" || extension == ".fbx" || extension == ".obj") {
        return AssetKind::model;
    }
    if (extension == ".png" || extension == ".jpg" || extension == ".jpeg" ||
        extension == ".ktx2" || extension == ".exr") {
        return AssetKind::texture;
    }
    if (extension == ".wmat" || extension == ".mtlx" || extension == ".mat") {
        return AssetKind::material;
    }
    if (extension == ".wmap" || extension == ".map") {
        return AssetKind::map;
    }
    if (extension == ".osweapon") {
        return AssetKind::weapon;
    }
    if (extension == ".wprefab") {
        return AssetKind::prefab;
    }
    if (extension == ".wav" || extension == ".ogg" || extension == ".mp3" || extension == ".flac") {
        return AssetKind::audio;
    }
    return AssetKind::other;
}

const char* AssetDatabase::kind_name(AssetKind kind) {
    switch (kind) {
    case AssetKind::model:
        return "Model";
    case AssetKind::texture:
        return "Texture";
    case AssetKind::material:
        return "Material";
    case AssetKind::map:
        return "Map";
    case AssetKind::weapon:
        return "Weapon";
    case AssetKind::prefab:
        return "Prefab";
    case AssetKind::audio:
        return "Audio";
    case AssetKind::other:
        return "Other";
    }
    return "Other";
}

void AssetDatabase::refresh(const std::vector<std::string>& roots) {
    entries_.clear();
    for (const std::string& root : roots) {
        std::error_code ec;
        if (!std::filesystem::exists(root, ec) || !std::filesystem::is_directory(root, ec)) {
            continue;
        }
        std::filesystem::recursive_directory_iterator it{root, ec};
        const std::filesystem::recursive_directory_iterator end;
        while (!ec && it != end) {
            const std::filesystem::directory_entry& entry = *it;
            if (entry.is_regular_file(ec)) {
                const std::filesystem::path& path = entry.path();
                const std::string filename = path.filename().string();
                const std::string extension = lower_extension(path);
                if (filename.ends_with(".tmp") || filename.ends_with(".bak") ||
                    filename.starts_with("README") || extension == ".txt" || extension == ".md" ||
                    extension == ".fgd" || extension == ".json" || extension == ".ini") {
                    it.increment(ec);
                    continue;
                }
                AssetEntry asset;
                asset.path = path;
                asset.relative_path = std::filesystem::relative(path, ".", ec).generic_string();
                if (ec) {
                    asset.relative_path = path.generic_string();
                    ec.clear();
                }
                asset.kind = classify(path);
                asset.size = entry.file_size(ec);
                if (ec) {
                    asset.size = 0;
                    ec.clear();
                }
                entries_.push_back(std::move(asset));
            }
            it.increment(ec);
        }
    }
    std::sort(entries_.begin(), entries_.end(), [](const AssetEntry& lhs, const AssetEntry& rhs) {
        return lhs.relative_path < rhs.relative_path;
    });
}

} // namespace ose::editor
