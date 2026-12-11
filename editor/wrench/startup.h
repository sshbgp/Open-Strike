#pragma once

#include <optional>
#include <string>

namespace ose::editor {

struct StartupOptions {
    bool start_template = false;
    bool export_template = false;
    bool start_3d = true;
    std::string compile_input;
    std::string compile_output;
    std::string validate_input;
    std::string startup_map;
    std::string startup_weapon;
    std::string startup_model;
};

void ensure_repository_root();
[[nodiscard]] StartupOptions parse_startup_options(int argc, char** argv);
[[nodiscard]] std::optional<int> run_startup_command(const StartupOptions& options);

} // namespace ose::editor
