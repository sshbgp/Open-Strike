#pragma once

#include <string>

namespace ose::editor {

enum class ExternalTool {
    default_application,
    blender,
};

[[nodiscard]] bool open_external(const std::string& path, ExternalTool tool, std::string& error);
[[nodiscard]] bool reveal_in_file_manager(const std::string& path, std::string& error);
[[nodiscard]] bool import_asset(const std::string& source, const std::string& folder,
                                std::string& imported_path, std::string& error);

} // namespace ose::editor
