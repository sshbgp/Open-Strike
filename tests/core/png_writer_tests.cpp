#include "engine/renderer/png_writer.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <vector>

using namespace ose;

namespace {

// Minimal PNG decoder for the files this encoder produces: signature, IHDR,
// stored (uncompressed) DEFLATE IDAT blocks, filter type 0 rows, IEND. No
// zlib dependency needed because png_writer emits stored blocks only.
struct PngImage {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgba;
};

bool read_u32_be(const std::vector<std::uint8_t>& data, std::size_t offset, std::uint32_t& value) {
    if (offset + 4 > data.size()) {
        return false;
    }
    value = (static_cast<std::uint32_t>(data[offset]) << 24) |
            (static_cast<std::uint32_t>(data[offset + 1]) << 16) |
            (static_cast<std::uint32_t>(data[offset + 2]) << 8) |
            static_cast<std::uint32_t>(data[offset + 3]);
    return true;
}

[[nodiscard]] PngImage decode_png(const std::string& path) {
    PngImage image;
    std::vector<std::uint8_t> file;
    {
        std::ifstream stream(path, std::ios::binary);
        file.assign((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    }
    const std::uint8_t kSignature[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    if (file.size() <= 12u) {
        ADD_FAILURE() << "PNG file is missing or too small: " << path;
        return image;
    }
    EXPECT_TRUE(std::memcmp(file.data(), kSignature, 8) == 0);

    std::vector<std::uint8_t> idat;
    std::size_t offset = 8;
    while (offset + 8 <= file.size()) {
        std::uint32_t length = 0;
        read_u32_be(file, offset, length);
        const char type[4] = {
            static_cast<char>(file[offset + 4]), static_cast<char>(file[offset + 5]),
            static_cast<char>(file[offset + 6]), static_cast<char>(file[offset + 7])};
        const std::size_t payload = offset + 8;
        if (std::memcmp(type, "IHDR", 4) == 0) {
            read_u32_be(file, payload, image.width);
            read_u32_be(file, payload + 4, image.height);
            EXPECT_EQ(file[payload + 8], 8u); // bit depth
            EXPECT_EQ(file[payload + 9], 6u); // RGBA
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            idat.insert(idat.end(), file.begin() + payload, file.begin() + payload + length);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        offset += 12 + length;
    }
    EXPECT_GT(idat.size(), 6u);
    if (idat.size() <= 6u) {
        return image;
    }

    // zlib wrapper: 0x78 0x01, then stored DEFLATE blocks, then Adler-32.
    std::size_t cursor = 2; // skip zlib header
    std::vector<std::uint8_t> filtered;
    while (cursor + 5 <= idat.size()) {
        const std::uint8_t bfinal = idat[cursor] & 0x01;
        const std::uint8_t btype = (idat[cursor] >> 1) & 0x03;
        EXPECT_EQ(btype, 0u); // stored block
        cursor++;
        if (cursor + 4 > idat.size()) {
            break;
        }
        const std::uint32_t len = static_cast<std::uint32_t>(idat[cursor]) |
                                  (static_cast<std::uint32_t>(idat[cursor + 1]) << 8);
        const std::uint16_t nlen = static_cast<std::uint16_t>(idat[cursor + 2]) |
                                   (static_cast<std::uint16_t>(idat[cursor + 3]) << 8);
        EXPECT_EQ(static_cast<std::uint32_t>(~nlen & 0xFFFFu), len);
        cursor += 4;
        filtered.insert(filtered.end(), idat.begin() + cursor, idat.begin() + cursor + len);
        cursor += len;
        if (bfinal) {
            break;
        }
    }

    const std::size_t row_bytes = image.width * 4;
    image.rgba.resize(image.width * image.height * 4);
    std::size_t source = 0;
    for (std::uint32_t row = 0; row < image.height; ++row) {
        EXPECT_LT(source, filtered.size());
        const std::uint8_t filter = filtered[source++];
        EXPECT_EQ(filter, 0u); // none
        for (std::size_t column = 0; column < row_bytes; ++column) {
            if (source < filtered.size()) {
                image.rgba[row * row_bytes + column] = filtered[source++];
            }
        }
    }
    return image;
}

std::vector<std::uint8_t> make_pixels(std::uint32_t width, std::uint32_t height) {
    std::vector<std::uint8_t> pixels(width * height * 4);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::size_t i = (y * width + x) * 4;
            pixels[i] = static_cast<std::uint8_t>(x * 17);          // R
            pixels[i + 1] = static_cast<std::uint8_t>(y * 13);      // G
            pixels[i + 2] = static_cast<std::uint8_t>((x + y) * 7); // B
            pixels[i + 3] = 255;                                    // A
        }
    }
    return pixels;
}

} // namespace

TEST(PngWriter, Crc32MatchesKnownValues) {
    EXPECT_EQ(png_crc32(std::vector<std::uint8_t>{}), 0x00000000u);
    EXPECT_EQ(png_crc32(std::vector<std::uint8_t>{0x61u}), 0xE8B7BE43u);               // "a"
    EXPECT_EQ(png_crc32(std::vector<std::uint8_t>{0x61u, 0x62u, 0x63u}), 0x352441C2u); // "abc"
    EXPECT_EQ(png_crc32(std::vector<std::uint8_t>{0x31u, 0x32u, 0x33u, 0x34u, 0x35u, 0x36u, 0x37u,
                                                  0x38u, 0x39u}),
              0xCBF43926u); // "123456789"
}

TEST(PngWriter, BgraToRgbaSwapsChannelsAndForcesAlpha) {
    const std::uint8_t bgra[] = {11, 22, 33, 44, 55, 66, 77, 88};
    const auto rgba = bgra_to_rgba(bgra, 2, 1);
    ASSERT_EQ(rgba.size(), 8u);
    EXPECT_EQ(rgba[0], 33u);
    EXPECT_EQ(rgba[1], 22u);
    EXPECT_EQ(rgba[2], 11u);
    EXPECT_EQ(rgba[3], 255u);
    EXPECT_EQ(rgba[4], 77u);
    EXPECT_EQ(rgba[5], 66u);
    EXPECT_EQ(rgba[6], 55u);
    EXPECT_EQ(rgba[7], 255u);
}

TEST(PngWriter, ShortInputIsPaddedWithZeros) {
    const std::uint8_t bgra[] = {1, 2, 3}; // fewer than four bytes: no complete pixel
    const auto rgba = bgra_to_rgba(bgra, 1, 1);
    ASSERT_EQ(rgba.size(), 4u);
    EXPECT_EQ(rgba[0], 0u);
    EXPECT_EQ(rgba[1], 0u);
    EXPECT_EQ(rgba[2], 0u);
    EXPECT_EQ(rgba[3], 255u);
}

TEST(PngWriter, UnpackBackbufferHandlesPaddedRowPitchAndBothPixelOrders) {
    // 2x2 image with a 12-byte row pitch (4 bytes of padding per row).
    const std::uint8_t mapped_bgra[] = {
        3, 2, 1, 9, 6,  5,  4,  9, 99, 99, 99, 99, // row 0 + padding
        9, 8, 7, 0, 12, 11, 10, 0, 88, 88, 88, 88  // row 1 + padding
    };
    const auto from_bgra = unpack_backbuffer_rgba(mapped_bgra, 2, 2, 12, true);
    ASSERT_EQ(from_bgra.size(), 16u);
    EXPECT_EQ(from_bgra[0], 1u);
    EXPECT_EQ(from_bgra[1], 2u);
    EXPECT_EQ(from_bgra[2], 3u);
    EXPECT_EQ(from_bgra[3], 255u);
    EXPECT_EQ(from_bgra[4], 4u);
    EXPECT_EQ(from_bgra[7], 255u);
    EXPECT_EQ(from_bgra[8], 7u);
    EXPECT_EQ(from_bgra[9], 8u);
    EXPECT_EQ(from_bgra[10], 9u);
    EXPECT_EQ(from_bgra[11], 255u);
    EXPECT_EQ(from_bgra[12], 10u);
    EXPECT_EQ(from_bgra[15], 255u);

    const auto from_rgba = unpack_backbuffer_rgba(mapped_bgra, 2, 2, 12, false);
    ASSERT_EQ(from_rgba.size(), 16u);
    EXPECT_EQ(from_rgba[0], 3u);
    EXPECT_EQ(from_rgba[1], 2u);
    EXPECT_EQ(from_rgba[2], 1u);
    EXPECT_EQ(from_rgba[3], 255u);
    EXPECT_EQ(from_rgba[12], 12u);
    EXPECT_EQ(from_rgba[13], 11u);
    EXPECT_EQ(from_rgba[14], 10u);
    EXPECT_EQ(from_rgba[15], 255u);
}

TEST(PngWriter, ZeroDimensionsAreRejected) {
    std::string error;
    EXPECT_FALSE(write_png_rgba("", 0, 1, {}, error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(write_png_rgba("", 1, 0, {}, error));
    EXPECT_FALSE(error.empty());
}

TEST(PngWriter, WritePngRoundTripPreservesPixels) {
    const std::uint32_t width = 9;
    const std::uint32_t height = 7;
    const std::vector<std::uint8_t> pixels = make_pixels(width, height);
    const std::string path =
        (std::filesystem::temp_directory_path() / "png_writer_round_trip.png").string();
    std::string error;
    ASSERT_TRUE(write_png_rgba(path, width, height, pixels, error)) << error;
    const PngImage image = decode_png(path);
    EXPECT_EQ(image.width, width);
    EXPECT_EQ(image.height, height);
    ASSERT_EQ(image.rgba.size(), pixels.size());
    EXPECT_EQ(image.rgba, pixels);
    std::remove(path.c_str());
}

TEST(PngWriter, WrittenFileHasValidContainer) {
    const std::vector<std::uint8_t> pixels = make_pixels(4, 4);
    const std::string path =
        (std::filesystem::temp_directory_path() / "png_writer_container.png").string();
    std::string error;
    ASSERT_TRUE(write_png_rgba(path, 4, 4, pixels, error)) << error;
    std::vector<std::uint8_t> file;
    {
        std::ifstream stream(path, std::ios::binary);
        file.assign((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    }
    const std::uint8_t kSignature[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    ASSERT_GT(file.size(), 12u);
    EXPECT_TRUE(std::memcmp(file.data(), kSignature, 8) == 0);
    EXPECT_TRUE(std::memcmp(file.data() + file.size() - 8, "IEND", 4) == 0);
    std::remove(path.c_str());
}
