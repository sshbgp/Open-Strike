#pragma once

#include <string>

namespace ose::editor {

enum class ExternalTool {
    default_application,
    blender,
};

[[nodiscard]] bool open_external(const std::string& path, ExternalTool tool, std::string& error);
// Editable Blender source of an exported asset: <sources>/**/<stem>.blend (a "_dropped" variant
// maps to its weapon's source). Empty when the asset has no .blend (e.g. built by a script).
[[nodiscard]] std::string blender_source_for(const std::string& asset_path,
                                             const std::string& sources = "assets_src");
[[nodiscard]] bool reveal_in_file_manager(const std::string& path, std::string& error);
[[nodiscard]] bool import_asset(const std::string& source, const std::string& folder,
                                std::string& imported_path, std::string& error);

} // namespace ose::editor
