#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace ose::maps {

enum class AssetSeverity {
    warning = 0,
    error,
};

struct AssetIssue {
    AssetSeverity severity = AssetSeverity::error;
    std::string asset;
    std::string message;
};

struct AssetValidationReport {
    std::vector<AssetIssue> issues;
    std::size_t scanned = 0;

    [[nodiscard]] bool ok() const;
    [[nodiscard]] std::size_t error_count() const;
    [[nodiscard]] std::size_t warning_count() const;
    void add(AssetSeverity severity, std::string asset, std::string message);
};

// Validates one model, map/prefab, audio clip or weapon definition.
void validate_asset_file(const std::filesystem::path& path, AssetValidationReport& report);

// Recursively validates the assets tree.
void validate_asset_tree(const std::filesystem::path& root, AssetValidationReport& report);

} // namespace ose::maps
