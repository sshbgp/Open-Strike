#pragma once

// BC7 mode 6 (colour + alpha) and BC5 (two BC4 channels) block encoders, plus the
// OSBC file the material loader prefers over PNG. No allocation in the block encoders.
// Bit order matches the D3D11 BC7 mode-6 layout: mode bits, then R0 R1 G0 G1 B0 B1
// A0 A1, one P-bit per endpoint, then a 3-bit anchor index and fifteen 4-bit indices.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ose {

inline constexpr std::uint32_t kOsbcMagic = 0x4342534Fu; // 'OSBC' little-endian
inline constexpr std::uint32_t kOsbcVersion = 1;

enum class BcKind : std::uint32_t { bc7 = 1, bc5 = 2 };

[[nodiscard]] inline float srgb_to_linear(std::uint8_t encoded) {
    const float c = static_cast<float>(encoded) / 255.0f;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

[[nodiscard]] inline std::uint8_t linear_to_srgb(float linear) {
    const float c = std::clamp(linear, 0.0f, 1.0f);
    const float encoded = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
    return static_cast<std::uint8_t>(std::clamp(encoded, 0.0f, 1.0f) * 255.0f + 0.5f);
}

[[nodiscard]] inline constexpr std::uint32_t bc_level_bytes(std::uint32_t width,
                                                            std::uint32_t height) {
    const std::uint32_t blocks_x = std::max(1u, (width + 3u) / 4u);
    const std::uint32_t blocks_y = std::max(1u, (height + 3u) / 4u);
    return blocks_x * blocks_y * 16u;
}

[[nodiscard]] inline std::uint32_t rgba_chain_bytes(std::uint32_t size, std::uint32_t mips) {
    std::uint32_t total = 0;
    for (std::uint32_t mip = 0; mip < mips; ++mip) {
        const std::uint32_t side = std::max(1u, size >> mip);
        total += side * side * 4u;
    }
    return total;
}

[[nodiscard]] inline constexpr std::uint32_t bc_chain_bytes(std::uint32_t size,
                                                            std::uint32_t mips) {
    std::uint32_t total = 0;
    for (std::uint32_t mip = 0; mip < mips; ++mip) {
        const std::uint32_t side = std::max(1u, size >> mip);
        total += bc_level_bytes(side, side);
    }
    return total;
}

struct OsbcView {
    BcKind kind = BcKind::bc7;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t mips = 0;
    const std::uint8_t* payload = nullptr;
};

// True when the buffer is an OSBC of the expected kind, square size and mip count.
[[nodiscard]] inline bool parse_osbc(const std::uint8_t* data, std::size_t size, BcKind expect,
                                     std::uint32_t expect_size, std::uint32_t expect_mips,
                                     OsbcView& out) {
    if (data == nullptr || size < 24) {
        return false;
    }
    const auto read = [&](std::size_t offset) {
        return static_cast<std::uint32_t>(data[offset]) |
               (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
               (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
               (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    };
    if (read(0) != kOsbcMagic || read(4) != kOsbcVersion ||
        read(8) != static_cast<std::uint32_t>(expect)) {
        return false;
    }
    const std::uint32_t width = read(12);
    const std::uint32_t height = read(16);
    const std::uint32_t mips = read(20);
    if (width != expect_size || height != expect_size || mips != expect_mips) {
        return false;
    }
    std::uint32_t payload = 0;
    for (std::uint32_t mip = 0; mip < mips; ++mip) {
        payload += bc_level_bytes(std::max(1u, width >> mip), std::max(1u, height >> mip));
    }
    if (size != 24u + payload) {
        return false;
    }
    out.kind = expect;
    out.width = width;
    out.height = height;
    out.mips = mips;
    out.payload = data + 24;
    return true;
}

inline void append_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value >> 16));
    out.push_back(static_cast<std::uint8_t>(value >> 24));
}

struct BitWriter {
    std::uint8_t bytes[16]{};
    int bit = 0;

    void write(std::uint32_t value, int count) {
        for (int i = 0; i < count; ++i) {
            if ((value & (1u << i)) != 0) {
                bytes[bit >> 3] = static_cast<std::uint8_t>(bytes[bit >> 3] | (1u << (bit & 7)));
            }
            ++bit;
        }
    }
};

struct BitReader {
    const std::uint8_t* bytes = nullptr;
    int bit = 0;

    [[nodiscard]] std::uint32_t read(int count) {
        std::uint32_t value = 0;
        for (int i = 0; i < count; ++i) {
            if ((bytes[bit >> 3] & (1u << (bit & 7))) != 0) {
                value |= 1u << i;
            }
            ++bit;
        }
        return value;
    }
};

inline void snap_endpoint(const int source[4], std::uint8_t out[4]) {
    int best_error = 1 << 30;
    std::uint8_t best[4]{};
    for (int parity = 0; parity < 2; ++parity) {
        int error = 0;
        std::uint8_t snapped[4]{};
        for (int channel = 0; channel < 4; ++channel) {
            const int value = std::clamp(source[channel], 0, 255);
            const int candidate = (value & ~1) | parity;
            const int clamped = std::clamp(candidate, parity, 254 + parity);
            snapped[channel] = static_cast<std::uint8_t>(clamped);
            const int delta = clamped - value;
            error += delta * delta;
        }
        if (error < best_error) {
            best_error = error;
            for (int channel = 0; channel < 4; ++channel) {
                best[channel] = snapped[channel];
            }
        }
    }
    for (int channel = 0; channel < 4; ++channel) {
        out[channel] = best[channel];
    }
}

inline void encode_bc7_mode6(const std::uint8_t* rgba, std::uint8_t out[16]) {
    int low[4]{255, 255, 255, 255};
    int high[4]{0, 0, 0, 0};
    for (int pixel = 0; pixel < 16; ++pixel) {
        for (int channel = 0; channel < 4; ++channel) {
            const int value = rgba[pixel * 4 + channel];
            low[channel] = std::min(low[channel], value);
            high[channel] = std::max(high[channel], value);
        }
    }
    std::uint8_t e0[4]{};
    std::uint8_t e1[4]{};
    int index[16]{};
    bool cutout = true;
    bool any_clear = false;
    bool any_solid = false;
    for (int pixel = 0; pixel < 16; ++pixel) {
        const int alpha = rgba[pixel * 4 + 3];
        if (alpha != 0 && alpha != 255) {
            cutout = false;
        }
        any_clear = any_clear || alpha == 0;
        any_solid = any_solid || alpha == 255;
    }
    if (cutout && any_clear && any_solid) {
        int sum_clear[3]{};
        int sum_solid[3]{};
        int count_clear = 0;
        int count_solid = 0;
        for (int pixel = 0; pixel < 16; ++pixel) {
            int* sum = rgba[pixel * 4 + 3] == 0 ? sum_clear : sum_solid;
            int& count = rgba[pixel * 4 + 3] == 0 ? count_clear : count_solid;
            for (int channel = 0; channel < 3; ++channel) {
                sum[channel] += rgba[pixel * 4 + channel];
            }
            ++count;
            index[pixel] = rgba[pixel * 4 + 3] == 0 ? 0 : 15;
        }
        int clear_ep[4]{0, 0, 0, 0};
        int solid_ep[4]{0, 0, 0, 255};
        for (int channel = 0; channel < 3; ++channel) {
            clear_ep[channel] = count_clear > 0 ? sum_clear[channel] / count_clear : 0;
            solid_ep[channel] = count_solid > 0 ? sum_solid[channel] / count_solid : 0;
        }
        snap_endpoint(clear_ep, e0);
        snap_endpoint(solid_ep, e1);
    } else {
        snap_endpoint(low, e0);
        snap_endpoint(high, e1);
        int length = 0;
        for (int channel = 0; channel < 4; ++channel) {
            const int delta = static_cast<int>(e1[channel]) - static_cast<int>(e0[channel]);
            length += delta * delta;
        }
        for (int pixel = 0; pixel < 16; ++pixel) {
            if (length == 0) {
                index[pixel] = 0;
                continue;
            }
            int dot = 0;
            for (int channel = 0; channel < 4; ++channel) {
                const int delta = static_cast<int>(e1[channel]) - static_cast<int>(e0[channel]);
                dot +=
                    (static_cast<int>(rgba[pixel * 4 + channel]) - static_cast<int>(e0[channel])) *
                    delta;
            }
            const int choice =
                static_cast<int>((static_cast<long long>(dot) * 15 + length / 2) / length);
            index[pixel] = std::clamp(choice, 0, 15);
        }
    }
    if (index[0] >= 8) {
        for (int channel = 0; channel < 4; ++channel) {
            std::swap(e0[channel], e1[channel]);
        }
        for (int& value : index) {
            value = 15 - value;
        }
    }
    BitWriter writer;
    writer.write(0x40u, 7); // mode 6: six zero bits then a one
    for (int channel = 0; channel < 4; ++channel) {
        writer.write(e0[channel] >> 1, 7);
        writer.write(e1[channel] >> 1, 7);
    }
    writer.write(e0[0] & 1u, 1);
    writer.write(e1[0] & 1u, 1);
    writer.write(static_cast<std::uint32_t>(index[0]), 3);
    for (int pixel = 1; pixel < 16; ++pixel) {
        writer.write(static_cast<std::uint32_t>(index[pixel]), 4);
    }
    for (int i = 0; i < 16; ++i) {
        out[i] = writer.bytes[i];
    }
}

inline void decode_bc7_mode6(const std::uint8_t block[16], std::uint8_t* rgba) {
    static constexpr int kWeight[16] = {0,  4,  9,  13, 17, 21, 26, 30,
                                        34, 38, 43, 47, 51, 55, 60, 64};
    BitReader reader{block, 0};
    (void)reader.read(7);
    int endpoint[2][4]{};
    for (int channel = 0; channel < 4; ++channel) {
        endpoint[0][channel] = static_cast<int>(reader.read(7));
        endpoint[1][channel] = static_cast<int>(reader.read(7));
    }
    const int p0 = static_cast<int>(reader.read(1));
    const int p1 = static_cast<int>(reader.read(1));
    for (int channel = 0; channel < 4; ++channel) {
        endpoint[0][channel] = (endpoint[0][channel] << 1) | p0;
        endpoint[1][channel] = (endpoint[1][channel] << 1) | p1;
    }
    int index[16]{};
    index[0] = static_cast<int>(reader.read(3));
    for (int pixel = 1; pixel < 16; ++pixel) {
        index[pixel] = static_cast<int>(reader.read(4));
    }
    for (int pixel = 0; pixel < 16; ++pixel) {
        const int weight = kWeight[index[pixel]];
        for (int channel = 0; channel < 4; ++channel) {
            const int value =
                ((64 - weight) * endpoint[0][channel] + weight * endpoint[1][channel] + 32) >> 6;
            rgba[pixel * 4 + channel] = static_cast<std::uint8_t>(value);
        }
    }
}

inline void encode_bc4(const std::uint8_t values[16], std::uint8_t out[8]) {
    static constexpr int kWeight[8] = {0, 9, 18, 27, 37, 46, 55, 64};
    std::uint8_t low = 255;
    std::uint8_t high = 0;
    for (int pixel = 0; pixel < 16; ++pixel) {
        low = std::min(low, values[pixel]);
        high = std::max(high, values[pixel]);
    }
    out[0] = high;
    out[1] = low;
    BitWriter writer;
    writer.bit = 16;
    for (int i = 0; i < 2; ++i) {
        writer.bytes[i] = out[i];
    }
    for (int pixel = 0; pixel < 16; ++pixel) {
        int best = 0;
        int best_error = 1 << 30;
        if (high > low) {
            for (int index = 0; index < 8; ++index) {
                const int decoded = ((64 - kWeight[index]) * high + kWeight[index] * low + 32) >> 6;
                const int error = std::abs(decoded - static_cast<int>(values[pixel]));
                if (error < best_error) {
                    best_error = error;
                    best = index;
                }
            }
        }
        writer.write(static_cast<std::uint32_t>(best), 3);
    }
    for (int i = 0; i < 8; ++i) {
        out[i] = writer.bytes[i];
    }
}

inline void decode_bc4(const std::uint8_t block[8], std::uint8_t values[16]) {
    static constexpr int kWeight[8] = {0, 9, 18, 27, 37, 46, 55, 64};
    const int e0 = block[0];
    const int e1 = block[1];
    BitReader reader{block, 16};
    for (int pixel = 0; pixel < 16; ++pixel) {
        const int index = static_cast<int>(reader.read(3));
        int decoded = e0;
        if (e0 > e1) {
            const int weight = kWeight[index];
            decoded = ((64 - weight) * e0 + weight * e1 + 32) >> 6;
        } else if (index == 1) {
            decoded = e1;
        } else if (index >= 2 && index <= 5) {
            decoded = ((5 - (index - 1)) * e0 + (index - 1) * e1) / 5;
        } else if (index == 6) {
            decoded = 0;
        } else if (index == 7) {
            decoded = 255;
        }
        values[pixel] = static_cast<std::uint8_t>(decoded);
    }
}

inline void encode_bc5(const std::uint8_t* rgba, std::uint8_t out[16]) {
    std::uint8_t red[16]{};
    std::uint8_t green[16]{};
    for (int pixel = 0; pixel < 16; ++pixel) {
        red[pixel] = rgba[pixel * 4];
        green[pixel] = rgba[pixel * 4 + 1];
    }
    encode_bc4(red, out);
    encode_bc4(green, out + 8);
}

inline void encode_blocks(const std::uint8_t* rgba, std::uint32_t size, bool bc5,
                          std::uint8_t* dst) {
    const std::uint32_t blocks = std::max(1u, (size + 3u) / 4u);
    for (std::uint32_t by = 0; by < blocks; ++by) {
        for (std::uint32_t bx = 0; bx < blocks; ++bx) {
            std::uint8_t tile[16 * 4]{};
            for (int py = 0; py < 4; ++py) {
                for (int px = 0; px < 4; ++px) {
                    const std::uint32_t x =
                        std::min(bx * 4u + static_cast<std::uint32_t>(px), size - 1u);
                    const std::uint32_t y =
                        std::min(by * 4u + static_cast<std::uint32_t>(py), size - 1u);
                    const std::size_t source = (static_cast<std::size_t>(y) * size + x) * 4u;
                    const int dest = (py * 4 + px) * 4;
                    for (int channel = 0; channel < 4; ++channel) {
                        tile[dest + channel] = rgba[source + static_cast<std::size_t>(channel)];
                    }
                }
            }
            std::uint8_t* block = dst + (static_cast<std::size_t>(by) * blocks + bx) * 16u;
            if (bc5) {
                encode_bc5(tile, block);
            } else {
                encode_bc7_mode6(tile, block);
            }
        }
    }
}

inline void downsample_rgba(const std::uint8_t* src, std::uint32_t src_size, std::uint8_t* dst,
                            bool srgb) {
    const std::uint32_t dst_size = std::max(1u, src_size / 2u);
    for (std::uint32_t y = 0; y < dst_size; ++y) {
        for (std::uint32_t x = 0; x < dst_size; ++x) {
            float sum[4]{};
            for (int oy = 0; oy < 2; ++oy) {
                for (int ox = 0; ox < 2; ++ox) {
                    const std::size_t index =
                        (static_cast<std::size_t>(y * 2u + static_cast<std::uint32_t>(oy)) *
                             src_size +
                         x * 2u + static_cast<std::uint32_t>(ox)) *
                        4u;
                    for (int channel = 0; channel < 3; ++channel) {
                        const std::uint8_t sample = src[index + static_cast<std::size_t>(channel)];
                        sum[channel] += srgb ? srgb_to_linear(sample) : static_cast<float>(sample);
                    }
                    sum[3] += src[index + 3];
                }
            }
            std::uint8_t* pixel = dst + (static_cast<std::size_t>(y) * dst_size + x) * 4u;
            for (int channel = 0; channel < 3; ++channel) {
                if (srgb) {
                    pixel[channel] = linear_to_srgb(sum[channel] / 4.0f);
                } else {
                    pixel[channel] = static_cast<std::uint8_t>(sum[channel] / 4.0f + 0.5f);
                }
            }
            pixel[3] = static_cast<std::uint8_t>(sum[3] / 4.0f + 0.5f);
        }
    }
    if (!srgb && dst_size > 0) {
        for (std::uint32_t y = 0; y < dst_size; ++y) {
            for (std::uint32_t x = 0; x < dst_size; ++x) {
                std::uint8_t* pixel = dst + (static_cast<std::size_t>(y) * dst_size + x) * 4u;
                const float nx = static_cast<float>(pixel[0]) / 255.0f * 2.0f - 1.0f;
                const float ny = static_cast<float>(pixel[1]) / 255.0f * 2.0f - 1.0f;
                const float nz = static_cast<float>(pixel[2]) / 255.0f * 2.0f - 1.0f;
                const float length = std::sqrt(nx * nx + ny * ny + nz * nz);
                if (length > 1.0e-6f) {
                    pixel[0] = static_cast<std::uint8_t>(
                        std::clamp(nx / length * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f + 0.5f);
                    pixel[1] = static_cast<std::uint8_t>(
                        std::clamp(ny / length * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f + 0.5f);
                    pixel[2] = static_cast<std::uint8_t>(
                        std::clamp(nz / length * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f + 0.5f);
                }
            }
        }
    }
}

// Box-filter a source image into a square RGBA buffer. Matches the material loader.
inline void resample_rgba(const std::uint8_t* image, int width, int height, std::uint32_t size,
                          std::uint8_t* output) {
    const std::uint32_t step_x = std::max(1u, static_cast<std::uint32_t>(width) / size);
    const std::uint32_t step_y = std::max(1u, static_cast<std::uint32_t>(height) / size);
    for (std::uint32_t y = 0; y < size; ++y) {
        for (std::uint32_t x = 0; x < size; ++x) {
            const std::uint32_t sx = width > 0 ? x * static_cast<std::uint32_t>(width) / size : 0;
            const std::uint32_t sy = height > 0 ? y * static_cast<std::uint32_t>(height) / size : 0;
            std::uint32_t sum[4]{};
            for (std::uint32_t oy = 0; oy < step_y; ++oy) {
                for (std::uint32_t ox = 0; ox < step_x; ++ox) {
                    const std::uint32_t px =
                        std::min<std::uint32_t>(sx + ox, static_cast<std::uint32_t>(width) - 1u);
                    const std::uint32_t py =
                        std::min<std::uint32_t>(sy + oy, static_cast<std::uint32_t>(height) - 1u);
                    const std::size_t source =
                        (static_cast<std::size_t>(py) * static_cast<std::uint32_t>(width) + px) *
                        4u;
                    for (int channel = 0; channel < 4; ++channel) {
                        sum[channel] += image[source + static_cast<std::size_t>(channel)];
                    }
                }
            }
            std::uint8_t* pixel = output + (static_cast<std::size_t>(y) * size + x) * 4u;
            for (int channel = 0; channel < 4; ++channel) {
                pixel[channel] = static_cast<std::uint8_t>(sum[channel] / (step_x * step_y));
            }
        }
    }
}

inline std::vector<std::uint8_t> encode_osbc(BcKind kind, const std::uint8_t* rgba,
                                             std::uint32_t size, std::uint32_t mips) {
    std::vector<std::uint8_t> file;
    append_u32(file, kOsbcMagic);
    append_u32(file, kOsbcVersion);
    append_u32(file, static_cast<std::uint32_t>(kind));
    append_u32(file, size);
    append_u32(file, size);
    append_u32(file, mips);
    std::vector<std::uint8_t> level(rgba, rgba + static_cast<std::size_t>(size) * size * 4u);
    std::vector<std::uint8_t> next;
    const bool bc5 = kind == BcKind::bc5;
    const bool srgb = kind == BcKind::bc7;
    for (std::uint32_t mip = 0; mip < mips; ++mip) {
        const std::uint32_t side = std::max(1u, size >> mip);
        const std::uint32_t bytes = bc_level_bytes(side, side);
        const std::size_t at = file.size();
        file.resize(at + bytes);
        encode_blocks(level.data(), side, bc5, file.data() + at);
        if (mip + 1u < mips) {
            const std::uint32_t child = std::max(1u, side / 2u);
            next.assign(static_cast<std::size_t>(child) * child * 4u, 0);
            downsample_rgba(level.data(), side, next.data(), srgb);
            level.swap(next);
        }
    }
    return file;
}

} // namespace ose
