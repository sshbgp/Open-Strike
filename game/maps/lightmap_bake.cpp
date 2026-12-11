#include "game/maps/lightmap_bake.h"

#include "engine/collision/collision.h"

#include <algorithm>
#include <cmath>

namespace ose::maps {
namespace {

constexpr float kTexelWorldSize = 16.0f; // world units per lightmap texel
constexpr int kMinTexels = 2;
constexpr int kMaxPatchTexels = 128; // per axis; bigger faces get coarser texels
constexpr std::uint32_t kPad = 1;    // texels of padding around each patch (bilinear bleed)
constexpr std::uint32_t kAtlasWidth = 1024;
constexpr float kSurfaceOffset = 1.0f; // bake point lifted off the face, along its normal
constexpr float kDegrees = 3.14159265358979323846f / 180.0f;

struct Placement {
    std::size_t chunk = 0;
    std::size_t patch = 0;
    std::uint32_t x = 0; // top-left of the padded rectangle
    std::uint32_t y = 0;
    int w = 0; // interior texels
    int h = 0;
};

[[nodiscard]] int texels_for(float size) {
    return std::clamp(static_cast<int>(std::ceil(size / kTexelWorldSize)), kMinTexels,
                      kMaxPatchTexels);
}

// Irradiance at one bake point from every non-dynamic light, before the lightmap scale.
[[nodiscard]] Vec3 irradiance_at(const RuntimeMap& map, const CollisionWorld& occluders,
                                 const Vec3& point, const Vec3& normal) {
    Vec3 sum{};
    for (const MapLight& light : map.lights) {
        if (light.dynamic) {
            continue;
        }
        const Vec3 delta = light.position - point;
        const float distance = length(delta);
        if (distance >= light.radius || distance < 1.0e-3f) {
            continue;
        }
        const Vec3 direction = delta / distance;
        const float ndl = dot(normal, direction);
        if (ndl <= 0.0f) {
            continue;
        }
        float cone = 1.0f;
        if (light.spot) {
            // Full strength inside 80% of the cone, smooth falloff to the edge (matches the
            // shader).
            const float cos_outer = std::cos(light.cone_degrees * kDegrees);
            const float cos_inner = std::cos(light.cone_degrees * 0.8f * kDegrees);
            const float cos_angle = dot(-direction, light.direction);
            if (cos_angle <= cos_outer) {
                continue;
            }
            const float t =
                std::clamp((cos_angle - cos_outer) / (cos_inner - cos_outer), 0.0f, 1.0f);
            cone = t * t * (3.0f - 2.0f * t);
        }
        if (occluders.segment_blocked(point, light.position)) {
            continue;
        }
        const float falloff = 1.0f - distance / light.radius;
        sum += light.color * (light.intensity * falloff * falloff * cone * ndl);
    }
    return sum;
}

} // namespace

bool bake_lightmaps(const RuntimeMap& map, std::vector<GeometryChunk>& chunks, LightmapImage& out,
                    std::string& error) {
    out = {};

    // Pack every patch into rows of a fixed-width atlas (shelf packing).
    std::vector<Placement> placements;
    std::uint32_t cursor_x = 0;
    std::uint32_t shelf_y = 0;
    std::uint32_t shelf_h = 0;
    for (std::size_t c = 0; c < chunks.size(); ++c) {
        const std::vector<LightPatch>& patches = chunks[c].mesh.patches;
        for (std::size_t p = 0; p < patches.size(); ++p) {
            Placement placement;
            placement.chunk = c;
            placement.patch = p;
            placement.w = texels_for(patches[p].size_u);
            placement.h = texels_for(patches[p].size_v);
            const auto occupied_w = static_cast<std::uint32_t>(placement.w) + 2 * kPad;
            const auto occupied_h = static_cast<std::uint32_t>(placement.h) + 2 * kPad;
            if (cursor_x + occupied_w > kAtlasWidth) {
                shelf_y += shelf_h;
                shelf_h = 0;
                cursor_x = 0;
            }
            placement.x = cursor_x;
            placement.y = shelf_y;
            cursor_x += occupied_w;
            shelf_h = std::max(shelf_h, occupied_h);
            placements.push_back(placement);
        }
    }
    if (placements.empty()) {
        return true; // nothing to light: no lightmap section content
    }
    const std::uint32_t atlas_h = shelf_y + shelf_h;
    if (atlas_h > kMaxLightmapSize) {
        error = "lightmap atlas exceeds the maximum size; make the map's faces smaller or fewer";
        return false;
    }

    // Each vertex gets the atlas UV of its texel-interior position on the patch.
    for (const Placement& placement : placements) {
        GeometryMesh& mesh = chunks[placement.chunk].mesh;
        const LightPatch& patch = mesh.patches[placement.patch];
        for (uint32_t v = patch.first_vertex; v < patch.first_vertex + patch.vertex_count; ++v) {
            GeometryVertex& vertex = mesh.vertices[v];
            const Vec3 offset = vertex.position - patch.origin;
            const float s = std::clamp(dot(offset, patch.axis_u) / patch.size_u, 0.0f, 1.0f);
            const float t = std::clamp(dot(offset, patch.axis_v) / patch.size_v, 0.0f, 1.0f);
            const float x =
                static_cast<float>(placement.x + kPad) + s * static_cast<float>(placement.w);
            const float y =
                static_cast<float>(placement.y + kPad) + t * static_cast<float>(placement.h);
            vertex.lightmap_u = x / static_cast<float>(kAtlasWidth);
            vertex.lightmap_v = y / static_cast<float>(atlas_h);
        }
    }

    // Occluders: the same solids collision uses, minus collision-only and nodraw brushes.
    CollisionWorld occluders;
    add_visual_occluders(occluders, map);

    out.width = kAtlasWidth;
    out.height = atlas_h;
    out.rgb.assign(static_cast<std::size_t>(out.width) * out.height * 3, 0);
    for (const Placement& placement : placements) {
        const LightPatch& patch = chunks[placement.chunk].mesh.patches[placement.patch];
        const int pad = static_cast<int>(kPad);
        for (int j = -pad; j < placement.h + pad; ++j) {
            for (int i = -pad; i < placement.w + pad; ++i) {
                // Texel centre in patch space; padding texels extrapolate past the face edge.
                const float fu = (static_cast<float>(i) + 0.5f) / static_cast<float>(placement.w);
                const float fv = (static_cast<float>(j) + 0.5f) / static_cast<float>(placement.h);
                const Vec3 point = patch.origin + patch.axis_u * (fu * patch.size_u) +
                                   patch.axis_v * (fv * patch.size_v) +
                                   patch.normal * kSurfaceOffset;
                const Vec3 irradiance = irradiance_at(map, occluders, point, patch.normal);
                const std::size_t px = placement.x + static_cast<std::size_t>(i + pad);
                const std::size_t py = placement.y + static_cast<std::size_t>(j + pad);
                const std::size_t index = (py * out.width + px) * 3;
                const float channels[3]{irradiance.x, irradiance.y, irradiance.z};
                for (std::size_t k = 0; k < 3; ++k) {
                    const float scaled = std::clamp(channels[k] / kLightmapRange, 0.0f, 1.0f);
                    out.rgb[index + k] = static_cast<std::uint8_t>(std::lround(scaled * 255.0f));
                }
            }
        }
    }
    return true;
}

} // namespace ose::maps
