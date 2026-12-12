#include "editor/wrench/startup.h"

#include "editor/wrench/compiler.h"
#include "editor/wrench/document.h"
#include "editor/wrench/map_tools.h"
#include "engine/core/log.h"

#include <cstdio>
#include <filesystem>
#include <string_view>

namespace ose::editor {

void ensure_repository_root() {
    std::error_code ec;
    if (std::filesystem::exists("assets", ec)) {
        return;
    }
    std::filesystem::path current = std::filesystem::current_path(ec);
    if (ec) {
        return;
    }
    while (current.has_parent_path()) {
        if (std::filesystem::exists(current / "assets", ec)) {
            std::filesystem::current_path(current, ec);
            return;
        }
        const std::filesystem::path parent = current.parent_path();
        if (parent == current) {
            break;
        }
        current = parent;
    }
}

StartupOptions parse_startup_options(int argc, char** argv) {
    StartupOptions options;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view{argv[i]} == "--export-template") {
            options.export_template = true;
        } else if (std::string_view{argv[i]} == "--template") {
            options.start_template = true;
        } else if (std::string_view{argv[i]} == "--3d") {
            options.start_3d = true;
        } else if (std::string_view{argv[i]} == "--2d") {
            options.start_3d = false;
        } else if (std::string_view{argv[i]} == "--compile" && i + 2 < argc) {
            options.compile_input = argv[++i];
            options.compile_output = argv[++i];
        } else if (std::string_view{argv[i]} == "--validate" && i + 1 < argc) {
            options.validate_input = argv[++i];
        } else if (std::string_view{argv[i]} == "--map" && i + 1 < argc) {
            options.startup_map = argv[++i];
        } else if (std::string_view{argv[i]} == "--inspect" && i + 1 < argc) {
            options.startup_model = argv[++i];
        } else if (std::string_view{argv[i]} == "--weapon" && i + 1 < argc) {
            options.startup_weapon = argv[++i];
        } else if (std::string_view{argv[i]}.ends_with(".wmap")) {
            options.startup_map = argv[i];
        }
    }
    return options;
}

std::optional<int> run_startup_command(const StartupOptions& options) {
    if (!options.compile_input.empty() || !options.validate_input.empty()) {
        const std::string input =
            !options.compile_input.empty() ? options.compile_input : options.validate_input;
        WrenchMap map;
        std::string load_error;
        if (!load_map(input, map, load_error)) {
            std::fprintf(stderr, "Could not load %s: %s\n", input.c_str(), load_error.c_str());
            return 1;
        }
        const CompileResult result = compile_document(map);
        for (const std::string& issue : result.issues) {
            std::fprintf(stderr, "error: %s\n", issue.c_str());
        }
        std::printf("brushes=%zu spawns=%zu zones=%zu lights=%zu props=%zu chunks=%zu triangles=%zu checksum=%016llx\n",
                    result.stats.brushes, result.stats.spawns, result.stats.zones,
                    result.stats.lights, result.stats.props, result.stats.chunks, result.stats.triangles,
                    static_cast<unsigned long long>(result.checksum));
        if (!options.compile_input.empty()) {
            if (!result.ok) {
                return 2;
            }
            std::string write_error;
            if (!write_compiled_document(options.compile_output, result, write_error)) {
                std::fprintf(stderr, "Compile failed: %s\n", write_error.c_str());
                return 1;
            }
            std::printf("Wrote %s\n", options.compile_output.c_str());
        }
        return result.ok ? 0 : 2;
    }

    if (options.export_template) {
        const WrenchMap sample = make_blockout_template();
        std::string save_error;
        if (!save_map("assets/maps/default.wmap", sample, save_error)) {
            log::error("Could not export template: {}", save_error);
            return 1;
        }
        log::info("Exported assets/maps/default.wmap");
        return 0;
    }

    return std::nullopt;
}

} // namespace ose::editor
