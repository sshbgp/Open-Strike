#pragma once

#include "editor/wrench/document.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ose::editor {

struct CompileStats {
    std::size_t brushes = 0;
    std::size_t spawns = 0;
    std::size_t zones = 0;
    std::size_t lights = 0;
    std::size_t props = 0;
};

struct CompileResult {
    bool ok = false;
    std::string document;
    std::vector<std::string> issues;
    CompileStats stats;
    std::uint64_t checksum = 0;
};

[[nodiscard]] CompileResult compile_document(const WrenchMap& map);
[[nodiscard]] bool write_compiled_document(const std::string& path, const WrenchMap& map,
                                           std::string& error);

} // namespace ose::editor
