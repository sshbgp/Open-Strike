// Writes assets/materials/<name><suffix>.osbc from the PNG/JPG the game already loads.
// Base colour becomes BC7. <name>_normal becomes BC5. ORM is left as PNG.
//
// Usage: compress_materials [root] [size] [suffix] [layer...]
//   root    material folder (default assets/materials)
//   size    edge size in pixels (default 512); 1024 writes the "hero" caches
//   suffix  appended to the source stem (default ""; hero caches use "_hero")
//   layer   optional material keys; only those layers and their _normal maps are encoded
//
// Examples:
//   compress_materials                                  world caches, 512 px
//   compress_materials assets/materials 1024 _hero      hero caches for the 1024 sources
//   compress_materials assets/materials 1024 _hero wood metal_plates
//
// The renderer encodes missing caches at load time; the cache only removes that startup cost.

#include "engine/renderer/bc_texture.h"
#include "engine/renderer/material_layers.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

namespace {

bool is_image(const std::filesystem::path& path) {
    std::string ext = path.extension().string();
    for (char& c : ext) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga";
}

std::uint32_t mip_count(std::uint32_t size) {
    std::uint32_t mips = 0;
    for (std::uint32_t side = size; side > 0; side >>= 1) {
        ++mips;
    }
    return std::max(1u, mips);
}

} // namespace

int main(int argc, char** argv) {
    const std::filesystem::path root = argc > 1 ? argv[1] : "assets/materials";
    const auto size = static_cast<std::uint32_t>(argc > 2 ? std::stoul(argv[2]) : 512u);
    const std::string suffix = argc > 3 ? argv[3] : "";
    std::vector<std::string> only;
    for (int i = 4; i < argc; ++i) {
        only.push_back(ose::material_key(argv[i]));
    }
    if (size == 0 || size > 4096) {
        std::cerr << "size must be between 1 and 4096\n";
        return 1;
    }
    const std::uint32_t mips = mip_count(size);
    int written = 0;
    int skipped = 0;
    for (const auto& entry : std::filesystem::directory_iterator{root}) {
        if (!entry.is_regular_file() || !is_image(entry.path())) {
            continue;
        }
        const std::string stem = entry.path().stem().string();
        std::string key = ose::material_key(stem);
        const bool normal_map = key.ends_with("_normal");
        if (key.ends_with("_orm")) {
            continue;
        }
        std::string layer = key;
        if (normal_map) {
            layer.resize(layer.size() - std::string{"_normal"}.size());
        }
        if (!only.empty() && std::find(only.begin(), only.end(), layer) == only.end()) {
            continue;
        }
        const ose::BcKind kind = normal_map ? ose::BcKind::bc5 : ose::BcKind::bc7;
        int width = 0;
        int height = 0;
        int channels = 0;
        unsigned char* image =
            stbi_load(entry.path().string().c_str(), &width, &height, &channels, 4);
        if (image == nullptr || width <= 0 || height <= 0) {
            std::cerr << "skip " << entry.path() << "\n";
            continue;
        }
        // Upscaling a small source would only spend memory, so refuse it.
        if (static_cast<std::uint32_t>(std::min(width, height)) < size) {
            std::cerr << "skip " << entry.path() << " (" << width << "x" << height << " < " << size
                      << ")\n";
            ++skipped;
            stbi_image_free(image);
            continue;
        }
        std::vector<std::uint8_t> resized(static_cast<std::size_t>(size) * size * 4u);
        ose::resample_rgba(image, width, height, size, resized.data());
        stbi_image_free(image);
        const std::vector<std::uint8_t> file = ose::encode_osbc(kind, resized.data(), size, mips);
        const std::filesystem::path out = root / (stem + suffix + ".osbc");
        std::ofstream stream(out, std::ios::binary);
        stream.write(reinterpret_cast<const char*>(file.data()),
                     static_cast<std::streamsize>(file.size()));
        if (!stream) {
            std::cerr << "write failed " << out << "\n";
            return 1;
        }
        ++written;
    }
    std::cout << "wrote " << written << " OSBC files at " << size << " px (" << mips << " mips) in "
              << root;
    if (skipped > 0) {
        std::cout << ", skipped " << skipped << " small sources";
    }
    std::cout << "\n";
    return 0;
}
