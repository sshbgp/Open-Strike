#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>
#include <vector>

namespace ose {

// Minimal PNG encoder for RGBA8 pixels: zlib streams use stored (uncompressed) DEFLATE blocks,
// so captures need no compression dependency. This is for benchmark/diagnostic output, not a
// general-purpose image library.
[[nodiscard]] inline std::uint32_t png_crc32(std::span<const std::uint8_t> bytes) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const std::uint8_t byte : bytes) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

inline void append_be32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value >> 24));
    out.push_back(static_cast<std::uint8_t>(value >> 16));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value));
}

inline void append_png_chunk(std::vector<std::uint8_t>& out, const char type[4],
                             std::span<const std::uint8_t> data) {
    append_be32(out, static_cast<std::uint32_t>(data.size()));
    const std::size_t crc_start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    append_be32(out, png_crc32(std::span<const std::uint8_t>{out}.subspan(crc_start)));
}

// Converts tightly packed BGRA8 pixels into tightly packed RGBA8. Alpha is forced to 255 because
// the swap chain's alpha is not part of the scene image.
[[nodiscard]] inline std::vector<std::uint8_t>
bgra_to_rgba(std::span<const std::uint8_t> bgra, std::uint32_t width, std::uint32_t height) {
    const std::size_t pixels = static_cast<std::size_t>(width) * height;
    std::vector<std::uint8_t> rgba(pixels * 4);
    for (std::size_t i = 0; i < pixels; ++i) {
        rgba[i * 4 + 3] = 255;
    }
    const std::size_t complete_pixels = std::min(pixels, bgra.size() / 4);
    for (std::size_t i = 0; i < complete_pixels; ++i) {
        const std::size_t input = i * 4;
        const std::size_t output = i * 4;
        rgba[output] = bgra[input + 2];
        rgba[output + 1] = bgra[input + 1];
        rgba[output + 2] = bgra[input];
        rgba[output + 3] = 255;
    }
    return rgba;
}

// Unpacks a mapped D3D11 back buffer (with arbitrary RowPitch padding and RGBA or BGRA channel
// order) into tightly packed RGBA8 with opaque alpha.
[[nodiscard]] inline std::vector<std::uint8_t>
unpack_backbuffer_rgba(std::span<const std::uint8_t> mapped, std::uint32_t width,
                       std::uint32_t height, std::uint32_t row_pitch, bool is_bgra) {
    const std::size_t row_bytes = static_cast<std::size_t>(width) * 4;
    std::vector<std::uint8_t> rgba(row_bytes * height, 0);
    for (std::size_t i = 0; i < static_cast<std::size_t>(width) * height; ++i) {
        rgba[i * 4 + 3] = 255;
    }
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::size_t src_row = static_cast<std::size_t>(y) * row_pitch;
        if (src_row >= mapped.size()) {
            break;
        }
        const std::size_t available_bytes = mapped.size() - src_row;
        const std::size_t row_pixels = std::min<std::size_t>(width, available_bytes / 4);
        const std::size_t dst_row = static_cast<std::size_t>(y) * row_bytes;
        for (std::size_t x = 0; x < row_pixels; ++x) {
            const std::size_t src = src_row + x * 4;
            const std::size_t dst = dst_row + x * 4;
            if (is_bgra) {
                rgba[dst] = mapped[src + 2];
                rgba[dst + 1] = mapped[src + 1];
                rgba[dst + 2] = mapped[src];
            } else {
                rgba[dst] = mapped[src];
                rgba[dst + 1] = mapped[src + 1];
                rgba[dst + 2] = mapped[src + 2];
            }
            rgba[dst + 3] = 255;
        }
    }
    return rgba;
}

// Writes an RGBA8 PNG (colour type 6, 8 bits per channel). `rgba` must contain width*height*4
// bytes; incomplete input is encoded as far as possible and missing pixels become zero.
[[nodiscard]] inline bool write_png_rgba(const std::string& path, std::uint32_t width,
                                         std::uint32_t height, std::span<const std::uint8_t> rgba,
                                         std::string& error) {
    if (width == 0 || height == 0) {
        error = "PNG dimensions are zero";
        return false;
    }
    const std::size_t row_bytes = static_cast<std::size_t>(width) * 4;
    const std::size_t pixels_bytes = row_bytes * height;
    std::vector<std::uint8_t> filtered;
    filtered.reserve(pixels_bytes + height);
    for (std::size_t row = 0; row < height; ++row) {
        filtered.push_back(0); // filter type: none
        for (std::size_t column = 0; column < row_bytes; ++column) {
            const std::size_t index = row * row_bytes + column;
            filtered.push_back(index < rgba.size() ? rgba[index] : 0);
        }
    }

    // zlib wrapper: 0x78 0x01 (fastest/no compression), then stored DEFLATE blocks, then Adler-32.
    std::vector<std::uint8_t> compressed{0x78, 0x01};
    constexpr std::size_t kMaxStoredBlock = 65535;
    std::size_t offset = 0;
    while (offset < filtered.size()) {
        const std::size_t remaining = filtered.size() - offset;
        const std::size_t block = std::min(remaining, kMaxStoredBlock);
        const bool final = offset + block >= filtered.size();
        compressed.push_back(final ? 0x01 : 0x00);
        compressed.push_back(static_cast<std::uint8_t>(block));
        compressed.push_back(static_cast<std::uint8_t>(block >> 8));
        const std::uint16_t inverse = static_cast<std::uint16_t>(~block);
        compressed.push_back(static_cast<std::uint8_t>(inverse));
        compressed.push_back(static_cast<std::uint8_t>(inverse >> 8));
        compressed.insert(compressed.end(), filtered.begin() + static_cast<std::ptrdiff_t>(offset),
                          filtered.begin() + static_cast<std::ptrdiff_t>(offset + block));
        offset += block;
    }

    std::uint32_t adler_a = 1;
    std::uint32_t adler_b = 0;
    for (const std::uint8_t byte : filtered) {
        adler_a = (adler_a + byte) % 65521u;
        adler_b = (adler_b + adler_a) % 65521u;
    }
    append_be32(compressed, (adler_b << 16) | adler_a);

    std::array<std::uint8_t, 13> ihdr{};
    ihdr[0] = static_cast<std::uint8_t>(width >> 24);
    ihdr[1] = static_cast<std::uint8_t>(width >> 16);
    ihdr[2] = static_cast<std::uint8_t>(width >> 8);
    ihdr[3] = static_cast<std::uint8_t>(width);
    ihdr[4] = static_cast<std::uint8_t>(height >> 24);
    ihdr[5] = static_cast<std::uint8_t>(height >> 16);
    ihdr[6] = static_cast<std::uint8_t>(height >> 8);
    ihdr[7] = static_cast<std::uint8_t>(height);
    ihdr[8] = 8; // bit depth
    ihdr[9] = 6; // RGBA
    std::vector<std::uint8_t> png{0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    append_png_chunk(png, "IHDR", ihdr);
    append_png_chunk(png, "IDAT", compressed);
    append_png_chunk(png, "IEND", {});
    FILE* file = std::fopen(path.c_str(), "wb");
    if (file == nullptr) {
        error = "could not open " + path;
        return false;
    }
    const bool written = std::fwrite(png.data(), 1, png.size(), file) == png.size();
    const bool closed = std::fclose(file) == 0;
    if (!written || !closed) {
        error = "could not write " + path;
        return false;
    }
    return true;
}

} // namespace ose
