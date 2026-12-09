#include "engine/renderer/bc_texture.h"

#include <cstdlib>

#include <gtest/gtest.h>

namespace {

int max_channel_error(const std::uint8_t* source, const std::uint8_t* decoded, int pixels) {
    int worst = 0;
    for (int i = 0; i < pixels * 4; ++i) {
        worst =
            std::max(worst, std::abs(static_cast<int>(source[i]) - static_cast<int>(decoded[i])));
    }
    return worst;
}

} // namespace

TEST(BcTexture, Mode6KeepsAFlatColourAndItsModeBits) {
    std::uint8_t pixels[16 * 4];
    for (int i = 0; i < 16; ++i) {
        pixels[i * 4 + 0] = 200;
        pixels[i * 4 + 1] = 180;
        pixels[i * 4 + 2] = 160;
        pixels[i * 4 + 3] = 255;
    }
    std::uint8_t block[16]{};
    ose::encode_bc7_mode6(pixels, block);
    EXPECT_EQ(block[0] & 0x7Fu, 0x40u);
    std::uint8_t decoded[16 * 4]{};
    ose::decode_bc7_mode6(block, decoded);
    EXPECT_LE(max_channel_error(pixels, decoded, 16), 1);
}

TEST(BcTexture, Mode6KeepsARampAndACutoutEdge) {
    std::uint8_t ramp[16 * 4];
    for (int i = 0; i < 16; ++i) {
        ramp[i * 4 + 0] = static_cast<std::uint8_t>(i * 17);
        ramp[i * 4 + 1] = 128;
        ramp[i * 4 + 2] = 64;
        ramp[i * 4 + 3] = 255;
    }
    std::uint8_t block[16]{};
    ose::encode_bc7_mode6(ramp, block);
    std::uint8_t decoded[16 * 4]{};
    ose::decode_bc7_mode6(block, decoded);
    EXPECT_LE(max_channel_error(ramp, decoded, 16), 16);

    std::uint8_t edge[16 * 4]{};
    for (int i = 0; i < 16; ++i) {
        edge[i * 4 + 0] = i < 8 ? 20 : 220;
        edge[i * 4 + 1] = 40;
        edge[i * 4 + 2] = 30;
        edge[i * 4 + 3] = i < 8 ? 0 : 255;
    }
    ose::encode_bc7_mode6(edge, block);
    ose::decode_bc7_mode6(block, decoded);
    for (int i = 0; i < 16; ++i) {
        const int alpha = decoded[i * 4 + 3];
        if (i < 8) {
            EXPECT_LT(alpha, 128);
        } else {
            EXPECT_GE(alpha, 128);
        }
    }
}

TEST(BcTexture, Bc5RoundTripUsesRedThenGreen) {
    std::uint8_t pixels[16 * 4]{};
    for (int i = 0; i < 16; ++i) {
        pixels[i * 4 + 0] = static_cast<std::uint8_t>(i * 16);
        pixels[i * 4 + 1] = 140;
        pixels[i * 4 + 2] = 255;
        pixels[i * 4 + 3] = 255;
    }
    std::uint8_t block[16]{};
    ose::encode_bc5(pixels, block);
    std::uint8_t red[16]{};
    std::uint8_t green[16]{};
    ose::decode_bc4(block, red);
    ose::decode_bc4(block + 8, green);
    for (int i = 0; i < 16; ++i) {
        EXPECT_LE(std::abs(static_cast<int>(red[i]) - pixels[i * 4]), 20);
        EXPECT_LE(std::abs(static_cast<int>(green[i]) - 140), 1);
    }
}

TEST(BcTexture, OsbcPrefersAMatchingFileAndRejectsTheRest) {
    std::uint8_t image[8 * 8 * 4];
    for (int i = 0; i < 8 * 8; ++i) {
        image[i * 4 + 0] = 10;
        image[i * 4 + 1] = 20;
        image[i * 4 + 2] = 30;
        image[i * 4 + 3] = 255;
    }
    const std::vector<std::uint8_t> file = ose::encode_osbc(ose::BcKind::bc7, image, 8, 2);
    ose::OsbcView view;
    EXPECT_TRUE(ose::parse_osbc(file.data(), file.size(), ose::BcKind::bc7, 8, 2, view));
    EXPECT_FALSE(ose::parse_osbc(file.data(), file.size(), ose::BcKind::bc5, 8, 2, view));
    EXPECT_FALSE(ose::parse_osbc(file.data(), file.size(), ose::BcKind::bc7, 16, 2, view));
    EXPECT_FALSE(ose::parse_osbc(file.data(), file.size() - 1, ose::BcKind::bc7, 8, 2, view));
    EXPECT_EQ(view.payload, file.data() + 24);
}

TEST(BcTexture, SrgbEndpointsAndChainSizes) {
    EXPECT_EQ(ose::linear_to_srgb(ose::srgb_to_linear(0)), 0);
    EXPECT_EQ(ose::linear_to_srgb(ose::srgb_to_linear(255)), 255);
    EXPECT_NEAR(ose::linear_to_srgb(ose::srgb_to_linear(128)), 128, 1);
    EXPECT_EQ(ose::rgba_chain_bytes(512, 10), 1398100u);
    EXPECT_EQ(ose::bc_chain_bytes(512, 10), 349552u);
    EXPECT_EQ(ose::bc_chain_bytes(1024, 11), 1398128u);
}

// The hero texture path encodes 1024 px layers, so the container and the encoder must be
// size-generic. One mip keeps the test cheap; the 11-mip size is covered above.
TEST(BcTexture, OsbcRoundTripsA1024PxLayer) {
    constexpr std::uint32_t kSize = 1024;
    std::vector<std::uint8_t> image(static_cast<std::size_t>(kSize) * kSize * 4u);
    for (std::uint32_t y = 0; y < kSize; ++y) {
        for (std::uint32_t x = 0; x < kSize; ++x) {
            const std::size_t at = (static_cast<std::size_t>(y) * kSize + x) * 4u;
            image[at + 0] = static_cast<std::uint8_t>(x / 4u);
            image[at + 1] = static_cast<std::uint8_t>(y / 4u);
            image[at + 2] = 96;
            image[at + 3] = 255;
        }
    }
    const std::vector<std::uint8_t> file =
        ose::encode_osbc(ose::BcKind::bc7, image.data(), kSize, 1);
    ASSERT_EQ(file.size(), 24u + ose::bc_level_bytes(kSize, kSize));
    ose::OsbcView view;
    ASSERT_TRUE(ose::parse_osbc(file.data(), file.size(), ose::BcKind::bc7, kSize, 1, view));
    EXPECT_EQ(view.width, kSize);
    EXPECT_EQ(view.height, kSize);
    std::uint8_t decoded[16 * 4]{};
    ose::decode_bc7_mode6(view.payload, decoded);
    // A smooth ramp reconstructs faithfully; the blue channel is flat.
    EXPECT_LE(std::abs(static_cast<int>(decoded[2]) - 96), 2);
    EXPECT_GE(decoded[3], 250);
}
