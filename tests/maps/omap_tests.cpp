#include "engine/collision/collision.h"
#include "game/maps/map_bake.h"
#include "game/maps/map_geometry.h"
#include "game/maps/omap.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

namespace {

using ose::maps::CompiledMap;

// Same hash as the codec, so tests can re-sign a damaged file and reach the parser.
std::uint64_t fnv1a(std::string_view bytes) {
    std::uint64_t hash = 1469598103934665603ull;
    for (const unsigned char value : bytes) {
        hash ^= value;
        hash *= 1099511628211ull;
    }
    return hash;
}

void resign(std::string& bytes) {
    const std::uint64_t checksum = fnv1a(std::string_view{bytes}.substr(32));
    for (int i = 0; i < 8; ++i) {
        bytes[24 + i] = static_cast<char>((checksum >> (8 * i)) & 0xFFu);
    }
}

ose::maps::RuntimeMap load_source(const std::string& name) {
    ose::maps::RuntimeMap map;
    std::string error;
    EXPECT_TRUE(ose::maps::load_runtime_map(
        std::string{OS_SOURCE_DIR} + "/assets/maps/" + name + ".wmap", map, error))
        << error;
    return map;
}

// What Wrench writes: chunks, every bake, then the file.
std::string encode_compiled(const ose::maps::RuntimeMap& map) {
    auto chunks = ose::maps::build_map_chunks(map);
    ose::maps::BakedData baked;
    std::string error;
    EXPECT_TRUE(ose::maps::bake_map(map, chunks, baked, error)) << error;
    return ose::maps::encode_omap(map, chunks, baked);
}

std::string encoded_source(const std::string& name) {
    return encode_compiled(load_source(name));
}

} // namespace

TEST(Omap, RoundTripPreservesEveryGameplaySection) {
    const ose::maps::RuntimeMap source = load_source("default");
    const auto chunks = ose::maps::build_map_chunks(source);
    const std::string bytes = encode_compiled(source);

    CompiledMap decoded;
    std::string error;
    ASSERT_TRUE(ose::maps::decode_omap(bytes, decoded, error)) << error;

    EXPECT_EQ(decoded.map.name, source.name);
    EXPECT_EQ(decoded.map.author, source.author);
    ASSERT_EQ(decoded.map.brushes.size(), source.brushes.size());
    for (std::size_t i = 0; i < source.brushes.size(); ++i) {
        const auto& a = source.brushes[i];
        const auto& b = decoded.map.brushes[i];
        EXPECT_EQ(b.name, a.name);
        EXPECT_EQ(b.material, a.material);
        EXPECT_FLOAT_EQ(b.box.min.x, a.box.min.x);
        EXPECT_FLOAT_EQ(b.box.max.z, a.box.max.z);
        EXPECT_EQ(b.planes.size(), a.planes.size());
        EXPECT_EQ(b.faces.size(), a.faces.size());
    }
    EXPECT_EQ(decoded.map.terrorist_spawns.size(), source.terrorist_spawns.size());
    EXPECT_EQ(decoded.map.counter_terrorist_spawns.size(), source.counter_terrorist_spawns.size());
    EXPECT_EQ(decoded.map.bombsites.size(), source.bombsites.size());
    EXPECT_EQ(decoded.map.buyzones.size(), source.buyzones.size());
    EXPECT_EQ(decoded.map.lights.size(), source.lights.size());

    ASSERT_EQ(decoded.chunks.size(), chunks.size());
    for (std::size_t c = 0; c < chunks.size(); ++c) {
        EXPECT_EQ(decoded.chunks[c].mesh.vertices.size(), chunks[c].mesh.vertices.size());
        EXPECT_EQ(decoded.chunks[c].mesh.indices, chunks[c].mesh.indices);
    }
}

TEST(Omap, EncodingIsDeterministic) {
    EXPECT_EQ(encoded_source("de_small"), encoded_source("de_small"));
}

TEST(Omap, RejectsBadMagicVersionAndChecksum) {
    const std::string good = encoded_source("aim_trainer");
    CompiledMap out;
    std::string error;

    std::string magic = good;
    magic[0] = 'X';
    EXPECT_FALSE(ose::maps::decode_omap(magic, out, error));
    EXPECT_NE(error.find("magic"), std::string::npos);

    std::string version = good;
    version[8] = 4; // the current version is 3
    resign(version);
    EXPECT_FALSE(ose::maps::decode_omap(version, out, error));
    EXPECT_NE(error.find("version"), std::string::npos);

    std::string flipped = good;
    flipped.back() ^= 0x5A;
    EXPECT_FALSE(ose::maps::decode_omap(flipped, out, error));
    EXPECT_NE(error.find("checksum"), std::string::npos);
}

TEST(Omap, RejectsTruncatedAndEmptyFiles) {
    const std::string good = encoded_source("aim_trainer");
    CompiledMap out;
    std::string error;
    EXPECT_FALSE(ose::maps::decode_omap("", out, error));
    EXPECT_FALSE(ose::maps::decode_omap(good.substr(0, good.size() / 2), out, error));
}

TEST(Omap, CorruptedBodiesNeverCrashAndRespectReservedSections) {
    const std::string good = encoded_source("aim_trainer");
    const std::size_t body_start = 32 + 9 * 24;
    // Re-signed corruption reaches the section parsers: each must return a verdict, not crash.
    for (std::size_t at = body_start; at < good.size(); at += 37) {
        std::string damaged = good;
        damaged[at] ^= 0xFF;
        resign(damaged);
        CompiledMap out;
        std::string error;
        (void)ose::maps::decode_omap(damaged, out, error);
    }

    // A PVS body whose size no longer matches its grid is rejected.
    std::string reserved = good;
    const std::size_t pvs_size_field = 32 + 6 * 24 + 16;
    reserved[pvs_size_field] = 1;
    resign(reserved);
    CompiledMap out;
    std::string error;
    EXPECT_FALSE(ose::maps::decode_omap(reserved, out, error));
}

TEST(Omap, ShippedMapsMatchTheirSourceAndLoad) {
#ifdef OS_SOURCE_DIR
    for (const char* name : {"default", "de_small", "masilia", "aim_trainer", "render_bench"}) {
        const std::string path = std::string{OS_SOURCE_DIR} + "/assets/maps/" + name + ".omap";
        CompiledMap compiled;
        std::string error;
        ASSERT_TRUE(ose::maps::load_compiled_map(path, compiled, error)) << name << ": " << error;
        // A stale .omap would not match a fresh encode of its .wmap source; compare section by
        // section.
        std::ifstream in{path, std::ios::binary};
        const std::string on_disk{std::istreambuf_iterator<char>{in},
                                  std::istreambuf_iterator<char>{}};
        const std::string fresh = encoded_source(name);
        ASSERT_EQ(on_disk.size(), fresh.size()) << name << " is stale; recompile it with Wrench";
        for (std::uint32_t section = 0; section < 9; ++section) {
            const std::size_t entry = 32 + section * 24 + 8; // u64 offset field of the table entry
            std::uint64_t offset = 0;
            std::uint64_t size = 0;
            for (int i = 0; i < 8; ++i) {
                offset |= static_cast<std::uint64_t>(static_cast<unsigned char>(on_disk[entry + i]))
                          << (8 * i);
                size |=
                    static_cast<std::uint64_t>(static_cast<unsigned char>(on_disk[entry + 8 + i]))
                    << (8 * i);
            }
            EXPECT_EQ(on_disk.substr(offset, size), fresh.substr(offset, size))
                << name << " section " << section + 1 << " differs; recompile it with Wrench";
        }
    }
#endif
}

namespace {

// Section table entry for section `type` (1-based): offset and size.
std::pair<std::uint64_t, std::uint64_t> section_span(const std::string& bytes, std::uint32_t type) {
    const std::size_t entry = 32 + (type - 1) * 24;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
    for (int i = 0; i < 8; ++i) {
        offset |= static_cast<std::uint64_t>(static_cast<unsigned char>(bytes[entry + 8 + i]))
                  << (8 * i);
        size |= static_cast<std::uint64_t>(static_cast<unsigned char>(bytes[entry + 16 + i]))
                << (8 * i);
    }
    return {offset, size};
}

// Brute-force reference: the same brushes, queried with every primitive scanned.
void add_brushes_brute(ose::CollisionWorld& world, const ose::maps::RuntimeMap& map) {
    world.set_bvh_enabled(false);
    for (const ose::maps::MapBrush& brush : map.brushes) {
        ose::maps::add_brush_to_collision(world, brush);
    }
}

void expect_map_collision_matches_brute_force(const std::string& name) {
    const std::string path = std::string{OS_SOURCE_DIR} + "/assets/maps/" + name + ".omap";
    CompiledMap compiled;
    std::string error;
    ASSERT_TRUE(ose::maps::load_compiled_map(path, compiled, error)) << error;
    const ose::maps::RuntimeMap reference_map = compiled.map;
    ose::CollisionWorld fast;
    ASSERT_TRUE(ose::maps::build_compiled_collision(compiled, fast, error)) << error;
    ASSERT_TRUE(fast.bvh_enabled());

    ose::CollisionWorld brute;
    add_brushes_brute(brute, reference_map);
    ASSERT_EQ(fast.boxes().size(), brute.boxes().size());
    ASSERT_EQ(fast.slopes().size(), brute.slopes().size());

    // Probe the map's own volume: floors, hulls and sweeps in the playable area.
    float lo = 1e9f;
    float hi = -1e9f;
    for (const auto& brush : reference_map.brushes) {
        lo = std::min(lo, std::min(brush.box.min.x, brush.box.min.y));
        hi = std::max(hi, std::max(brush.box.max.x, brush.box.max.y));
    }
    if (lo > hi) {
        return;
    }
    std::uint32_t state = 99u;
    const auto next = [&](float a, float b) {
        state = state * 1664525u + 1013904223u;
        return a + (b - a) * static_cast<float>(state >> 8) / static_cast<float>(1u << 24);
    };
    for (int probe = 0; probe < 300; ++probe) {
        const float x = next(lo, hi);
        const float y = next(lo, hi);
        const float z = next(-16.0f, 200.0f);
        EXPECT_FLOAT_EQ(fast.floor_height(x, y, z), brute.floor_height(x, y, z)) << name;
        const ose::Vec3 feet{x, y, z};
        const ose::Vec3 half{16.0f, 16.0f, 36.0f};
        EXPECT_EQ(fast.hull_overlaps_solid(feet, half), brute.hull_overlaps_solid(feet, half))
            << name;
        ose::Vec3 fast_pos = feet;
        ose::Vec3 brute_pos = feet;
        ose::Vec3 fast_vel{next(-900.0f, 900.0f), next(-900.0f, 900.0f), next(-300.0f, 0.0f)};
        ose::Vec3 brute_vel = fast_vel;
        const auto fast_move = fast.move_hull(fast_pos, fast_vel, half, 1.0f / 128.0f);
        const auto brute_move = brute.move_hull(brute_pos, brute_vel, half, 1.0f / 128.0f);
        EXPECT_NEAR(fast_pos.x, brute_pos.x, 1e-3f) << name;
        EXPECT_NEAR(fast_pos.y, brute_pos.y, 1e-3f) << name;
        EXPECT_NEAR(fast_pos.z, brute_pos.z, 1e-3f) << name;
        EXPECT_EQ(fast_move.grounded, brute_move.grounded) << name;
    }
}

} // namespace

TEST(Omap, EveryShippedMapStoresANonEmptyBvhSection) {
#ifdef OS_SOURCE_DIR
    for (const char* name : {"default", "de_small", "masilia", "aim_trainer", "render_bench"}) {
        std::ifstream in{std::string{OS_SOURCE_DIR} + "/assets/maps/" + name + ".omap",
                         std::ios::binary};
        const std::string on_disk{std::istreambuf_iterator<char>{in},
                                  std::istreambuf_iterator<char>{}};
        const auto [offset, size] = section_span(on_disk, 6);
        EXPECT_GT(size, 0u) << name;
        EXPECT_LE(offset + size, on_disk.size()) << name;
    }
#endif
}

TEST(Omap, ShippedMapsCollideLikeBruteForce) {
#ifdef OS_SOURCE_DIR
    for (const char* name : {"default", "de_small", "masilia", "aim_trainer", "render_bench"}) {
        SCOPED_TRACE(name);
        expect_map_collision_matches_brute_force(name);
    }
#endif
}

TEST(Omap, EmptyMapRoundTripsWithEmptyTrees) {
    ose::maps::RuntimeMap empty;
    empty.name = "empty";
    const std::string bytes = ose::maps::encode_omap(empty, {}, {});
    CompiledMap decoded;
    std::string error;
    ASSERT_TRUE(ose::maps::decode_omap(bytes, decoded, error)) << error;
    EXPECT_TRUE(decoded.bvh.boxes.empty());
    ose::CollisionWorld world;
    ASSERT_TRUE(ose::maps::build_compiled_collision(decoded, world, error)) << error;
    EXPECT_FLOAT_EQ(world.floor_height(0.0f, 0.0f, 100.0f), world.ground_height());
}

TEST(Omap, BvhThatDoesNotMatchItsBrushesIsRejected) {
    const std::string path = std::string{OS_SOURCE_DIR} + "/assets/maps/aim_trainer.omap";
    CompiledMap compiled;
    std::string error;
    ASSERT_TRUE(ose::maps::load_compiled_map(path, compiled, error)) << error;
    compiled.map.brushes.pop_back(); // trees still describe the removed brush
    ose::CollisionWorld world;
    EXPECT_FALSE(ose::maps::build_compiled_collision(compiled, world, error));
    EXPECT_NE(error.find("BVH"), std::string::npos);
}

TEST(Omap, CorruptedBvhBytesNeverCrashTheLoader) {
    const std::string good = encoded_source("de_small");
    const auto [offset, size] = section_span(good, 6);
    ASSERT_GT(size, 0u);
    for (std::uint64_t at = offset; at < offset + size; at += 13) {
        std::string damaged = good;
        damaged[at] ^= 0xA5;
        resign(damaged);
        CompiledMap out;
        std::string error;
        if (ose::maps::decode_omap(damaged, out, error)) {
            // A value that still decodes must still build a valid world.
            ose::CollisionWorld world;
            std::string build_error;
            (void)ose::maps::build_compiled_collision(out, world, build_error);
        }
    }
}

TEST(Omap, LightsRoundTripWithSpotDynamicAndAim) {
    ose::maps::RuntimeMap map;
    map.name = "lights";
    ose::maps::MapLight point;
    point.position = {1.0f, 2.0f, 3.0f};
    point.color = {0.5f, 0.25f, 1.0f};
    point.intensity = 2.0f;
    point.radius = 300.0f;
    point.dynamic = true;
    ose::maps::MapLight spot;
    spot.position = {-4.0f, 5.0f, 6.0f};
    spot.spot = true;
    spot.direction = ose::maps::aim_direction(30.0f, -45.0f);
    spot.cone_degrees = 35.0f;
    map.lights = {point, spot};

    CompiledMap decoded;
    std::string error;
    ASSERT_TRUE(ose::maps::decode_omap(ose::maps::encode_omap(map, {}, {}), decoded, error))
        << error;
    ASSERT_EQ(decoded.map.lights.size(), 2u);
    const ose::maps::MapLight& a = decoded.map.lights[0];
    EXPECT_FLOAT_EQ(a.position.z, 3.0f);
    EXPECT_FLOAT_EQ(a.color.y, 0.25f);
    EXPECT_FLOAT_EQ(a.intensity, 2.0f);
    EXPECT_FLOAT_EQ(a.radius, 300.0f);
    EXPECT_TRUE(a.dynamic);
    EXPECT_FALSE(a.spot);
    const ose::maps::MapLight& b = decoded.map.lights[1];
    EXPECT_TRUE(b.spot);
    EXPECT_FALSE(b.dynamic);
    EXPECT_FLOAT_EQ(b.cone_degrees, 35.0f);
    EXPECT_NEAR(b.direction.x, spot.direction.x, 1e-6f);
    EXPECT_NEAR(b.direction.y, spot.direction.y, 1e-6f);
    EXPECT_NEAR(b.direction.z, spot.direction.z, 1e-6f);
}

TEST(Omap, BakedLightmapRoundTripsAndLitMapsHaveTexels) {
    const ose::maps::RuntimeMap source = load_source("default");
    auto chunks = ose::maps::build_map_chunks(source);
    ose::maps::LightmapImage lightmap;
    std::string error;
    ASSERT_TRUE(ose::maps::bake_lightmaps(source, chunks, lightmap, error)) << error;
    ASSERT_FALSE(lightmap.empty());
    EXPECT_EQ(lightmap.rgb.size(), std::size_t{lightmap.width} * lightmap.height * 3);
    EXPECT_TRUE(std::any_of(lightmap.rgb.begin(), lightmap.rgb.end(),
                            [](std::uint8_t value) { return value > 0; }));

    CompiledMap decoded;
    ose::maps::BakedData baked;
    baked.lightmap = lightmap;
    ASSERT_TRUE(
        ose::maps::decode_omap(ose::maps::encode_omap(source, chunks, baked), decoded, error))
        << error;
    EXPECT_EQ(decoded.baked.lightmap.width, lightmap.width);
    EXPECT_EQ(decoded.baked.lightmap.height, lightmap.height);
    EXPECT_EQ(decoded.baked.lightmap.rgb, lightmap.rgb);

    // Every lightmapped vertex must point inside the atlas.
    for (const auto& chunk : decoded.chunks) {
        for (const auto& vertex : chunk.mesh.vertices) {
            if (vertex.lightmap_u < 0.0f) {
                continue;
            }
            EXPECT_GE(vertex.lightmap_u, 0.0f);
            EXPECT_LE(vertex.lightmap_u, 1.0f);
            EXPECT_GE(vertex.lightmap_v, 0.0f);
            EXPECT_LE(vertex.lightmap_v, 1.0f);
        }
    }
}

TEST(Omap, ShippedMapsWithBakedLightStoreALightmap) {
#ifdef OS_SOURCE_DIR
    for (const char* name : {"default", "de_small", "masilia", "aim_trainer", "render_bench"}) {
        SCOPED_TRACE(name);
        CompiledMap compiled;
        std::string error;
        ASSERT_TRUE(ose::maps::load_compiled_map(
            std::string{OS_SOURCE_DIR} + "/assets/maps/" + name + ".omap", compiled, error))
            << error;
        const bool has_baked =
            std::any_of(compiled.map.lights.begin(), compiled.map.lights.end(),
                        [](const ose::maps::MapLight& light) { return !light.dynamic; });
        if (has_baked && !compiled.chunks.empty()) {
            EXPECT_FALSE(compiled.baked.lightmap.empty());
        }
    }
#endif
}
