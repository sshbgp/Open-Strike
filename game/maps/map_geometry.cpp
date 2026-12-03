#include "game/maps/map_geometry.h"

#include "game/maps/gltf_loader.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <unordered_map>

namespace ose::maps {
namespace {

[[nodiscard]] std::string lower_copy(std::string_view text) {
    std::string result{text};
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}

[[nodiscard]] Vec3 shade(const RuntimeMap& map, const Vec3& position, const Vec3& normal,
                         const Vec3& base) {
    Vec3 color = base * 0.44f;
    for (const MapLight& light : map.lights) {
        const Vec3 delta = light.position - position;
        const float distance = length(delta);
        if (distance >= light.radius) {
            continue;
        }
        const float falloff = 1.0f - distance / light.radius;
        const float ndl = std::max(dot(normal, normalized(delta)), 0.0f);
        const float weight = light.intensity * falloff * (0.12f + 0.38f * ndl);
        color += {light.color.x * base.x * weight, light.color.y * base.y * weight,
                  light.color.z * base.z * weight};
    }
    color.x = std::min(color.x, 0.95f);
    color.y = std::min(color.y, 0.95f);
    color.z = std::min(color.z, 0.95f);
    return color;
}

void append_face(GeometryMesh& mesh, const RuntimeMap& map, const Vec3& a, const Vec3& b,
                 const Vec3& c, const Vec3& d, const Vec3& normal, const MaterialInfo& material) {
    const Vec3 center = (a + b + c + d) * 0.25f;
    const Vec3 color = shade(map, center, normal, material.color);
    const Vec3 u_axis = normalized(b - a);
    const Vec3 v_axis = normalized(cross(normal, u_axis));

    const uint32_t first = static_cast<uint32_t>(mesh.vertices.size());
    const Vec3 points[4]{a, b, c, d};
    for (const Vec3& point : points) {
        GeometryVertex vertex;
        vertex.position = point;
        vertex.normal = normal;
        vertex.color = color;
        vertex.u = dot(point - a, u_axis) / 64.0f;
        vertex.v = dot(point - a, v_axis) / 64.0f;
        vertex.material = static_cast<float>(material.layer);
        mesh.vertices.push_back(vertex);
    }
    mesh.indices.insert(mesh.indices.end(),
                        {first, first + 1, first + 2, first, first + 2, first + 3});
}

void append_brush(GeometryMesh& mesh, const RuntimeMap& map, const MapBrush& brush) {
    const MaterialInfo material = material_info(brush.material);
    const Vec3 min = brush.box.min;
    const Vec3 max = brush.box.max;

    if (brush.slope_height != 0.0f) {
        const Vec3 top0{min.x, min.y, max.z};
        const Vec3 top1{max.x, min.y, max.z + brush.slope_height};
        const Vec3 top2{max.x, max.y, max.z + brush.slope_height};
        const Vec3 top3{min.x, max.y, max.z};
        const Vec3 top_normal = normalized(cross(top1 - top0, top3 - top0));
        append_face(mesh, map, top0, top1, top2, top3, top_normal, material);
        append_face(mesh, map, {min.x, min.y, min.z}, {min.x, max.y, min.z}, {max.x, max.y, min.z},
                    {max.x, min.y, min.z}, {0.0f, 0.0f, -1.0f}, material);
        append_face(mesh, map, {max.x, min.y, min.z}, {max.x, max.y, min.z}, top2, top1,
                    {1.0f, 0.0f, 0.0f}, material);
        append_face(mesh, map, {min.x, min.y, min.z}, top0, top3, {min.x, max.y, min.z},
                    {-1.0f, 0.0f, 0.0f}, material);
        append_face(mesh, map, {min.x, max.y, min.z}, top3, top2, {max.x, max.y, min.z},
                    {0.0f, 1.0f, 0.0f}, material);
        append_face(mesh, map, {min.x, min.y, min.z}, {max.x, min.y, min.z}, top1, top0,
                    {0.0f, -1.0f, 0.0f}, material);
        return;
    }

    append_face(mesh, map, {min.x, min.y, max.z}, {max.x, min.y, max.z}, {max.x, max.y, max.z},
                {min.x, max.y, max.z}, {0.0f, 0.0f, 1.0f}, material);
    append_face(mesh, map, {min.x, min.y, min.z}, {min.x, max.y, min.z}, {max.x, max.y, min.z},
                {max.x, min.y, min.z}, {0.0f, 0.0f, -1.0f}, material);
    append_face(mesh, map, {max.x, min.y, min.z}, {max.x, max.y, min.z}, {max.x, max.y, max.z},
                {max.x, min.y, max.z}, {1.0f, 0.0f, 0.0f}, material);
    append_face(mesh, map, {min.x, min.y, min.z}, {min.x, min.y, max.z}, {min.x, max.y, max.z},
                {min.x, max.y, min.z}, {-1.0f, 0.0f, 0.0f}, material);
    append_face(mesh, map, {min.x, max.y, min.z}, {min.x, max.y, max.z}, {max.x, max.y, max.z},
                {max.x, max.y, min.z}, {0.0f, 1.0f, 0.0f}, material);
    append_face(mesh, map, {min.x, min.y, min.z}, {max.x, min.y, min.z}, {max.x, min.y, max.z},
                {min.x, min.y, max.z}, {0.0f, -1.0f, 0.0f}, material);
}

} // namespace

MaterialInfo material_info(std::string_view name) {
    const std::string key = lower_copy(name);
    if (key == "concrete" || key == "wall") {
        return {{0.56f, 0.57f, 0.58f}, 1.0f, 1};
    }
    if (key == "brick") {
        return {{0.48f, 0.28f, 0.20f}, 1.3f, 2};
    }
    if (key == "metal") {
        return {{0.42f, 0.46f, 0.52f}, 0.8f, 3};
    }
    if (key == "wood" || key == "crate") {
        return {{0.50f, 0.34f, 0.20f}, 1.2f, 4};
    }
    if (key == "floor") {
        return {{0.36f, 0.38f, 0.40f}, 1.0f, 5};
    }
    if (key == "trim") {
        return {{0.30f, 0.32f, 0.35f}, 0.7f, 6};
    }
    if (key == "glass") {
        return {{0.32f, 0.50f, 0.62f}, 0.5f, 7};
    }
    if (key == "dev_grey" || key == "dev") {
        return {{0.62f, 0.62f, 0.62f}, 1.0f, 8};
    }
    if (key == "dev_orange") {
        return {{0.86f, 0.47f, 0.16f}, 1.0f, 9};
    }
    return {{0.52f, 0.53f, 0.55f}, 1.0f};
}

void append_prop(GeometryMesh& mesh, const RuntimeMap& map, const MapProp& prop,
                 const GeometryMesh& source) {
    const float yaw = prop.angle * kPi / 180.0f;
    const float c = std::cos(yaw);
    const float s = std::sin(yaw);
    const float scale = prop.scale > 0.0f ? prop.scale : 1.0f;
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    for (const GeometryVertex& source_vertex : source.vertices) {
        GeometryVertex vertex;
        const Vec3 scaled = source_vertex.position * scale;
        vertex.position = {prop.position.x + c * scaled.x - s * scaled.y,
                           prop.position.y + s * scaled.x + c * scaled.y,
                           prop.position.z + scaled.z};
        vertex.normal = {c * source_vertex.normal.x - s * source_vertex.normal.y,
                         s * source_vertex.normal.x + c * source_vertex.normal.y,
                         source_vertex.normal.z};
        vertex.color = shade(map, vertex.position, vertex.normal, source_vertex.color);
        vertex.u = source_vertex.u;
        vertex.v = source_vertex.v;
        vertex.material = source_vertex.material;
        mesh.vertices.push_back(vertex);
    }
    for (const uint32_t index : source.indices) {
        mesh.indices.push_back(base + index);
    }
}

[[nodiscard]] Aabb mesh_bounds(const GeometryMesh& mesh) {
    if (mesh.vertices.empty()) {
        return {};
    }
    Aabb bounds{mesh.vertices.front().position, mesh.vertices.front().position};
    for (const GeometryVertex& vertex : mesh.vertices) {
        bounds.min = {std::min(bounds.min.x, vertex.position.x),
                      std::min(bounds.min.y, vertex.position.y),
                      std::min(bounds.min.z, vertex.position.z)};
        bounds.max = {std::max(bounds.max.x, vertex.position.x),
                      std::max(bounds.max.y, vertex.position.y),
                      std::max(bounds.max.z, vertex.position.z)};
    }
    return bounds;
}

std::vector<GeometryChunk> build_map_chunks(const RuntimeMap& map) {
    std::vector<GeometryChunk> chunks;
    chunks.reserve(map.brushes.size() + map.props.size());
    for (const MapBrush& brush : map.brushes) {
        GeometryChunk chunk;
        chunk.bounds = brush.box;
        append_brush(chunk.mesh, map, brush);
        if (!chunk.mesh.empty()) {
            chunks.push_back(std::move(chunk));
        }
    }

    std::unordered_map<std::string, GeometryMesh> cache;
    for (const MapProp& prop : map.props) {
        auto found = cache.find(prop.model);
        if (found == cache.end()) {
            GeometryMesh loaded;
            std::string error;
            if (!load_gltf_mesh(prop.model, loaded, error)) {
                continue;
            }
            found = cache.emplace(prop.model, std::move(loaded)).first;
        }
        GeometryChunk chunk;
        append_prop(chunk.mesh, map, prop, found->second);
        if (chunk.mesh.empty()) {
            continue;
        }
        chunk.bounds = mesh_bounds(chunk.mesh);
        chunks.push_back(std::move(chunk));
    }
    return chunks;
}

GeometryMesh build_map_geometry(const RuntimeMap& map) {
    GeometryMesh mesh;
    for (const GeometryChunk& chunk : build_map_chunks(map)) {
        const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
        mesh.vertices.insert(mesh.vertices.end(), chunk.mesh.vertices.begin(),
                             chunk.mesh.vertices.end());
        for (const uint32_t index : chunk.mesh.indices) {
            mesh.indices.push_back(base + index);
        }
    }
    return mesh;
}

} // namespace ose::maps
