#pragma once

#include <cstdint>
#include <string>

namespace ose::maps {

struct BspInfo {
    uint32_t version = 0;
    uint32_t node_count = 0;
    uint32_t brush_index_count = 0;
    uint64_t payload_checksum = 0;
    uint64_t tree_checksum = 0;
};

// Compiles a validated Wrench .wmap document into the original Open-Strike
// .bsp container (OSBSP1): embedded map JSON plus a brush BSP tree and checksums.
[[nodiscard]] bool compile_bsp_file(const std::string& wmap_path, const std::string& bsp_path,
                                    std::string& error);

// Reads and verifies an OSBSP1 payload without decoding the map.
[[nodiscard]] bool load_bsp_payload(const std::string& path, std::string& payload, BspInfo& info,
                                    std::string& error);

[[nodiscard]] const char* bsp_format_name();

} // namespace ose::maps
