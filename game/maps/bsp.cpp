#include "game/maps/bsp.h"

#include "game/maps/wmap_loader.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

namespace ose::maps {
namespace {

constexpr std::array<char, 8> kMagic{'O', 'S', 'B', 'S', 'P', '1', '\0', '\0'};
constexpr uint32_t kVersion = 1;
constexpr uint32_t kMaxNodes = 1u << 20u;
constexpr uint32_t kMaxBrushes = 1u << 20u;

struct BuildNode {
    int32_t front = -1;
    int32_t back = -1;
    uint32_t first_brush = 0;
    uint32_t brush_count = 0;
    uint8_t axis = 0;
    float distance = 0.0f;
};

struct Tree {
    std::vector<BuildNode> nodes;
    std::vector<uint32_t> brush_order;
};

[[nodiscard]] uint64_t fnv1a(const uint8_t* data, std::size_t size) {
    uint64_t hash = 1469598103934665603ull;
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= data[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

void append_u32(std::vector<uint8_t>& output, uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        output.push_back(static_cast<uint8_t>((value >> (i * 8)) & 0xFFu));
    }
}

void append_u64(std::vector<uint8_t>& output, uint64_t value) {
    for (int i = 0; i < 8; ++i) {
        output.push_back(static_cast<uint8_t>((value >> (i * 8)) & 0xFFu));
    }
}

void append_f32(std::vector<uint8_t>& output, float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    append_u32(output, bits);
}

[[nodiscard]] bool read_u32(const std::vector<uint8_t>& input, std::size_t& offset,
                            uint32_t& value) {
    if (offset + 4 > input.size()) {
        return false;
    }
    value = 0;
    for (int i = 0; i < 4; ++i) {
        value |= static_cast<uint32_t>(input[offset + static_cast<std::size_t>(i)]) << (i * 8);
    }
    offset += 4;
    return true;
}

[[nodiscard]] bool read_u64(const std::vector<uint8_t>& input, std::size_t& offset,
                            uint64_t& value) {
    if (offset + 8 > input.size()) {
        return false;
    }
    value = 0;
    for (int i = 0; i < 8; ++i) {
        value |= static_cast<uint64_t>(input[offset + static_cast<std::size_t>(i)]) << (i * 8);
    }
    offset += 8;
    return true;
}

[[nodiscard]] Vec3 brush_center(const MapBrush& brush) {
    return (brush.box.min + brush.box.max) * 0.5f;
}

[[nodiscard]] int build_node(const RuntimeMap& map, std::vector<uint32_t>& indices, int depth,
                             Tree& tree) {
    const int node_index = static_cast<int>(tree.nodes.size());
    tree.nodes.push_back({});
    BuildNode& node = tree.nodes.back();
    if (indices.size() <= 4 || depth >= 24) {
        node.first_brush = static_cast<uint32_t>(tree.brush_order.size());
        node.brush_count = static_cast<uint32_t>(indices.size());
        tree.brush_order.insert(tree.brush_order.end(), indices.begin(), indices.end());
        return node_index;
    }

    Vec3 min_center = brush_center(map.brushes[indices.front()]);
    Vec3 max_center = min_center;
    for (const uint32_t index : indices) {
        const Vec3 center = brush_center(map.brushes[index]);
        min_center = {std::min(min_center.x, center.x), std::min(min_center.y, center.y),
                      std::min(min_center.z, center.z)};
        max_center = {std::max(max_center.x, center.x), std::max(max_center.y, center.y),
                      std::max(max_center.z, center.z)};
    }
    const Vec3 spread = max_center - min_center;
    uint8_t axis = 0;
    if (spread.y > spread.x) {
        axis = 1;
    }
    if (spread.z > (axis == 0 ? spread.x : spread.y)) {
        axis = 2;
    }
    if (spread[axis] < 1.0f) {
        node.first_brush = static_cast<uint32_t>(tree.brush_order.size());
        node.brush_count = static_cast<uint32_t>(indices.size());
        tree.brush_order.insert(tree.brush_order.end(), indices.begin(), indices.end());
        return node_index;
    }

    std::sort(indices.begin(), indices.end(), [&](uint32_t a, uint32_t b) {
        return brush_center(map.brushes[a])[axis] < brush_center(map.brushes[b])[axis];
    });
    const std::size_t split_index = indices.size() / 2;
    const float left = brush_center(map.brushes[indices[split_index - 1]])[axis];
    const float right = brush_center(map.brushes[indices[split_index]])[axis];
    if (right - left < 0.01f) {
        node.first_brush = static_cast<uint32_t>(tree.brush_order.size());
        node.brush_count = static_cast<uint32_t>(indices.size());
        tree.brush_order.insert(tree.brush_order.end(), indices.begin(), indices.end());
        return node_index;
    }
    node.axis = axis;
    node.distance = (left + right) * 0.5f;
    std::vector<uint32_t> front(indices.begin(),
                                indices.begin() + static_cast<std::ptrdiff_t>(split_index));
    std::vector<uint32_t> back(indices.begin() + static_cast<std::ptrdiff_t>(split_index),
                               indices.end());
    node.front = build_node(map, front, depth + 1, tree);
    node.back = build_node(map, back, depth + 1, tree);
    return node_index;
}

void append_node(std::vector<uint8_t>& output, const BuildNode& node) {
    append_u32(output, static_cast<uint32_t>(node.front));
    append_u32(output, static_cast<uint32_t>(node.back));
    append_u32(output, node.first_brush);
    append_u32(output, node.brush_count);
    output.push_back(node.axis);
    output.push_back(0);
    output.push_back(0);
    output.push_back(0);
    append_f32(output, node.distance);
}

[[nodiscard]] bool write_file(const std::string& path, const std::vector<uint8_t>& data,
                              std::string& error) {
    std::ofstream out{path, std::ios::binary | std::ios::trunc};
    if (!out) {
        error = "cannot write bsp: " + path;
        return false;
    }
    out.write(reinterpret_cast<const char*>(data.data()),
              static_cast<std::streamsize>(data.size()));
    if (!out) {
        error = "failed while writing bsp: " + path;
        return false;
    }
    return true;
}

} // namespace

const char* bsp_format_name() {
    return "OSBSP1";
}

bool compile_bsp_file(const std::string& wmap_path, const std::string& bsp_path,
                      std::string& error) {
    std::ifstream input{wmap_path, std::ios::binary};
    if (!input) {
        error = "cannot open source map: " + wmap_path;
        return false;
    }
    const std::string payload{std::istreambuf_iterator<char>{input},
                              std::istreambuf_iterator<char>{}};
    if (payload.empty()) {
        error = "source map is empty: " + wmap_path;
        return false;
    }

    RuntimeMap map;
    if (!load_runtime_map(wmap_path, map, error)) {
        return false;
    }
    const std::vector<std::string> issues = validate_runtime_map(map);
    if (!issues.empty()) {
        error = "map validation failed: " + issues.front();
        return false;
    }
    if (map.brushes.size() > kMaxBrushes) {
        error = "map has too many brushes for OSBSP1";
        return false;
    }

    Tree tree;
    std::vector<uint32_t> indices(map.brushes.size());
    for (std::size_t i = 0; i < indices.size(); ++i) {
        indices[i] = static_cast<uint32_t>(i);
    }
    if (!indices.empty()) {
        (void)build_node(map, indices, 0, tree);
    }
    if (tree.nodes.size() > kMaxNodes) {
        error = "bsp tree is too large";
        return false;
    }

    std::vector<uint8_t> tree_bytes;
    for (const BuildNode& node : tree.nodes) {
        append_node(tree_bytes, node);
    }
    for (const uint32_t index : tree.brush_order) {
        append_u32(tree_bytes, index);
    }
    const uint64_t payload_checksum =
        fnv1a(reinterpret_cast<const uint8_t*>(payload.data()), payload.size());
    const uint64_t tree_checksum = fnv1a(tree_bytes.data(), tree_bytes.size());

    std::vector<uint8_t> output;
    output.insert(output.end(), kMagic.begin(), kMagic.end());
    append_u32(output, kVersion);
    append_u32(output, static_cast<uint32_t>(payload.size()));
    append_u32(output, static_cast<uint32_t>(tree.nodes.size()));
    append_u32(output, static_cast<uint32_t>(tree.brush_order.size()));
    append_u64(output, payload_checksum);
    append_u64(output, tree_checksum);
    output.insert(output.end(), payload.begin(), payload.end());
    output.insert(output.end(), tree_bytes.begin(), tree_bytes.end());
    return write_file(bsp_path, output, error);
}

bool load_bsp_payload(const std::string& path, std::string& payload, BspInfo& info,
                      std::string& error) {
    std::ifstream input{path, std::ios::binary};
    if (!input) {
        error = "cannot open bsp: " + path;
        return false;
    }
    const std::vector<uint8_t> data{std::istreambuf_iterator<char>{input},
                                    std::istreambuf_iterator<char>{}};
    if (data.size() < 8 + 4 * 4 + 8 * 2) {
        error = "bsp is too small: " + path;
        return false;
    }
    if (!std::equal(kMagic.begin(), kMagic.end(), data.begin())) {
        error = "not an Open-Strike OSBSP1 package";
        return false;
    }
    std::size_t offset = kMagic.size();
    uint32_t version = 0;
    uint32_t payload_size = 0;
    uint32_t node_count = 0;
    uint32_t index_count = 0;
    if (!read_u32(data, offset, version) || !read_u32(data, offset, payload_size) ||
        !read_u32(data, offset, node_count) || !read_u32(data, offset, index_count) ||
        !read_u64(data, offset, info.payload_checksum) ||
        !read_u64(data, offset, info.tree_checksum)) {
        error = "truncated bsp header";
        return false;
    }
    if (version != kVersion) {
        error = "unsupported bsp version";
        return false;
    }
    if (node_count > kMaxNodes || index_count > kMaxBrushes ||
        payload_size > data.size() - offset) {
        error = "invalid bsp section sizes";
        return false;
    }
    const std::size_t tree_size =
        static_cast<std::size_t>(node_count) * 24u + static_cast<std::size_t>(index_count) * 4u;
    if (offset + payload_size + tree_size > data.size()) {
        error = "truncated bsp payload";
        return false;
    }
    payload.assign(reinterpret_cast<const char*>(data.data() + offset), payload_size);
    const std::size_t tree_offset = offset + payload_size;
    if (fnv1a(reinterpret_cast<const uint8_t*>(payload.data()), payload.size()) !=
        info.payload_checksum) {
        error = "bsp payload checksum mismatch";
        return false;
    }
    if (fnv1a(data.data() + tree_offset, tree_size) != info.tree_checksum) {
        error = "bsp tree checksum mismatch";
        return false;
    }
    info.version = version;
    info.node_count = node_count;
    info.brush_index_count = index_count;
    return true;
}

} // namespace ose::maps
