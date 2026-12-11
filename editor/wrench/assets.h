#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ose::editor {

enum class AssetKind {
    model,
    texture,
    material,
    map,
    weapon,
    prefab,
    audio,
    other,
};

struct AssetEntry {
    std::filesystem::path path;
    std::string relative_path;
    AssetKind kind = AssetKind::other;
    std::uintmax_t size = 0;
};

class AssetDatabase {
  public:
    void refresh(const std::vector<std::string>& roots = default_roots());
    [[nodiscard]] const std::vector<AssetEntry>& entries() const {
        return entries_;
    }
    [[nodiscard]] static std::vector<std::string> default_roots();
    [[nodiscard]] static AssetKind classify(const std::filesystem::path& path);
    [[nodiscard]] static const char* kind_name(AssetKind kind);

  private:
    std::vector<AssetEntry> entries_;
};

} // namespace ose::editor
