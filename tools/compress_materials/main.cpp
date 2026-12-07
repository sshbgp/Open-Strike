// Writes assets/materials/<name>.osbc from the PNG/JPG the game already loads.
// Base colour becomes BC7. <name>_normal becomes BC5. ORM is left as PNG.

#include "engine/renderer/bc_texture.h"

#include <cctype>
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

} // namespace

int main(int argc, char** argv) {
    const std::filesystem::path root = argc > 1 ? argv[1] : "assets/materials";
    int written = 0;
    for (const auto& entry : std::filesystem::directory_iterator{root}) {
        if (!entry.is_regular_file() || !is_image(entry.path())) {
            continue;
        }
        std::string stem = entry.path().stem().string();
        for (char& c : stem) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (stem.ends_with("_orm")) {
            continue;
        }
        const ose::BcKind kind = stem.ends_with("_normal") ? ose::BcKind::bc5 : ose::BcKind::bc7;
        int width = 0;
        int height = 0;
        int channels = 0;
        unsigned char* image =
            stbi_load(entry.path().string().c_str(), &width, &height, &channels, 4);
        if (image == nullptr || width <= 0 || height <= 0) {
            std::cerr << "skip " << entry.path() << "\n";
            continue;
        }
        std::vector<std::uint8_t> resized(512u * 512u * 4u);
        ose::resample_rgba(image, width, height, 512, resized.data());
        stbi_image_free(image);
        const std::vector<std::uint8_t> file = ose::encode_osbc(kind, resized.data(), 512, 10);
        const std::filesystem::path out = root / (entry.path().stem().string() + ".osbc");
        std::ofstream stream(out, std::ios::binary);
        stream.write(reinterpret_cast<const char*>(file.data()),
                     static_cast<std::streamsize>(file.size()));
        if (!stream) {
            std::cerr << "write failed " << out << "\n";
            return 1;
        }
        ++written;
    }
    std::cout << "wrote " << written << " OSBC files in " << root << "\n";
    return 0;
}
