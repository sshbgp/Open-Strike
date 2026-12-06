#pragma once

#include "engine/core/math.h"
#include "engine/weapons/combat.h"
#include "game/maps/wmap_loader.h"

#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

namespace ose::maps {

struct GeometryVertex {
    Vec3 position{};
    Vec3 normal{0.0f, 0.0f, 1.0f};
    Vec3 color{0.5f, 0.5f, 0.5f};
    float u = 0.0f;
    float v = 0.0f;
    float material = 0.0f;
};

struct GeometryMesh {
    std::vector<GeometryVertex> vertices;
    std::vector<uint32_t> indices;

    [[nodiscard]] bool empty() const {
        return vertices.empty();
    }
};

struct GeometryChunk {
    GeometryMesh mesh;
    Aabb bounds{};
};

struct MaterialInfo {
    Vec3 color{0.5f, 0.5f, 0.5f};
    float detail = 1.0f;
    int layer = 0;
};

[[nodiscard]] MaterialInfo material_info(std::string_view name);
// Texture coordinates of a convex-brush face point (see FaceTexture).
[[nodiscard]] std::pair<float, float> face_uv(const Vec3& point, const Vec3& normal,
                                              const FaceTexture& texture);
// Bullet resistance used by the authoritative combat wall set. Higher values
// absorb more penetration energy per unit of thickness.
[[nodiscard]] float combat_resistance(std::string_view name);
// Bullet-blocking solid for a brush: its real convex or slope shape, not the bounding box.
[[nodiscard]] StaticMaterialBox combat_wall(const MapBrush& brush);
[[nodiscard]] GeometryMesh build_map_geometry(const RuntimeMap& map);
[[nodiscard]] std::vector<GeometryChunk> build_map_chunks(const RuntimeMap& map);

} // namespace ose::maps
