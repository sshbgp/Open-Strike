#include "game/maps/map_geometry.h"

#include "engine/renderer/material_layers.h"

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

void append_polygon(GeometryMesh& mesh, const RuntimeMap& map, const std::vector<Vec3>& points,
                    const Vec3& normal, const MaterialInfo& material) {
    if (points.size() < 3) {
        return;
    }
    Vec3 center{};
    for (const Vec3& point : points) {
        center += point;
    }
    center = center / static_cast<float>(points.size());
    const Vec3 color = shade(map, center, normal, material.color);
    const Vec3 u_axis = normalized(points[1] - points[0]);
    const Vec3 v_axis = normalized(cross(normal, u_axis));

    const uint32_t first = static_cast<uint32_t>(mesh.vertices.size());
    for (const Vec3& point : points) {
        GeometryVertex vertex;
        vertex.position = point;
        vertex.normal = normal;
        vertex.color = color;
        vertex.u = dot(point - points[0], u_axis) / 64.0f;
        vertex.v = dot(point - points[0], v_axis) / 64.0f;
        vertex.material = static_cast<float>(material.layer);
        mesh.vertices.push_back(vertex);
    }
    for (std::size_t i = 1; i + 1 < points.size(); ++i) {
        mesh.indices.push_back(first);
        mesh.indices.push_back(first + static_cast<uint32_t>(i));
        mesh.indices.push_back(first + static_cast<uint32_t>(i) + 1);
    }
}

[[nodiscard]] std::vector<Vec3> face_polygon(const std::vector<Plane>& planes,
                                             std::size_t face_index) {
    const Plane& face = planes[face_index];
    std::vector<Vec3> points;
    for (std::size_t j = 0; j < planes.size(); ++j) {
        if (j == face_index) {
            continue;
        }
        for (std::size_t k = j + 1; k < planes.size(); ++k) {
            if (k == face_index) {
                continue;
            }
            const Plane& b = planes[j];
            const Plane& c = planes[k];
            const float determinant = dot(face.normal, cross(b.normal, c.normal));
            if (std::abs(determinant) < 1.0e-5f) {
                continue;
            }
            const Vec3 point = (cross(b.normal, c.normal) * face.distance +
                                cross(c.normal, face.normal) * b.distance +
                                cross(face.normal, b.normal) * c.distance) /
                               determinant;

            bool inside = true;
            for (const Plane& plane : planes) {
                if (dot(plane.normal, point) - plane.distance > 0.05f) {
                    inside = false;
                    break;
                }
            }
            if (!inside) {
                continue;
            }
            bool duplicate = false;
            for (const Vec3& existing : points) {
                if (length_squared(existing - point) < 0.01f) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) {
                points.push_back(point);
            }
        }
    }
    if (points.size() < 3) {
        return {};
    }

    Vec3 center{};
    for (const Vec3& point : points) {
        center += point;
    }
    center = center / static_cast<float>(points.size());
    const Vec3 u_axis = normalized(points.front() - center);
    const Vec3 v_axis = cross(face.normal, u_axis);
    std::sort(points.begin(), points.end(), [&](const Vec3& lhs, const Vec3& rhs) {
        const Vec3 a = lhs - center;
        const Vec3 b = rhs - center;
        return std::atan2(dot(a, v_axis), dot(a, u_axis)) <
               std::atan2(dot(b, v_axis), dot(b, u_axis));
    });

    const Vec3 winding = cross(points[1] - points[0], points[2] - points[0]);
    if (dot(winding, face.normal) < 0.0f) {
        std::reverse(points.begin(), points.end());
    }
    return points;
}

std::size_t append_convex_brush(GeometryMesh& mesh, const RuntimeMap& map, const MapBrush& brush,
                                const MaterialInfo& material) {
    std::size_t faces = 0;
    for (std::size_t i = 0; i < brush.planes.size(); ++i) {
        const std::vector<Vec3> points = face_polygon(brush.planes, i);
        if (points.size() < 3) {
            continue;
        }
        const FaceTexture texture = i < brush.faces.size() ? brush.faces[i] : FaceTexture{};
        const std::size_t face_first = mesh.vertices.size();
        append_polygon(mesh, map, points, brush.planes[i].normal,
                       texture.material.empty() ? material : material_info(texture.material));
        for (std::size_t v = face_first; v < mesh.vertices.size(); ++v) {
            const auto [u, w] = face_uv(mesh.vertices[v].position, brush.planes[i].normal, texture);
            mesh.vertices[v].u = u;
            mesh.vertices[v].v = w;
        }
        ++faces;
    }
    return faces;
}

void append_brush(GeometryMesh& mesh, const RuntimeMap& map, const MapBrush& brush) {
    const MaterialInfo material = material_info(brush.material);
    const Vec3 min = brush.box.min;
    const Vec3 max = brush.box.max;

    if (brush.planes.size() >= 4 && append_convex_brush(mesh, map, brush, material) > 0) {
        return;
    }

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
    std::string key = lower_copy(name);
    const std::size_t slash = key.find_last_of("/\\");
    if (slash != std::string::npos) {
        key = key.substr(slash + 1);
    }
    const std::size_t dot = key.find_last_of('.');
    if (dot != std::string::npos) {
        key = key.substr(0, dot);
    }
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
    if (const int layer = material_layer_index(key);
        layer >= static_cast<int>(kPhotoMaterialFirst)) {
        return {{0.78f, 0.78f, 0.78f}, 1.0f, layer}; // photographic texture supplies the colour
    }
    return {{0.52f, 0.53f, 0.55f}, 1.0f};
}

StaticMaterialBox combat_wall(const MapBrush& brush) {
    StaticMaterialBox wall;
    wall.box = brush.box;
    wall.resistance = combat_resistance(brush.material);
    if (brush.planes.size() >= 4) {
        wall.planes = brush.planes;
    } else if (brush.slope_height != 0.0f) {
        wall.planes = slope_planes(brush.box, brush.slope_height);
        wall.box.max.z += std::max(brush.slope_height, 0.0f); // bounds cover the wedge
    }
    return wall;
}

float combat_resistance(std::string_view name) {
    const std::string key = lower_copy(name);
    if (key == "metal" || key == "trim") {
        return 2.5f;
    }
    if (key == "brick") {
        return 1.4f;
    }
    if (key == "concrete" || key == "wall" || key == "floor" || key == "dev_grey" ||
        key == "dev_orange") {
        return 1.2f;
    }
    if (key == "wood" || key == "crate") {
        return 0.65f;
    }
    if (key == "glass") {
        return 0.15f;
    }
    return 1.0f;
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
        // Collision-only brushes (art comes from props built in Blender).
        if (brush.material == "clip" || brush.material == "nodraw" ||
            brush.material == "playerclip") {
            continue;
        }
        GeometryChunk chunk;
        append_brush(chunk.mesh, map, brush);
        if (!chunk.mesh.empty()) {
            // Vertex bounds, not the brush box: a slope rises above that box.
            chunk.bounds = mesh_bounds(chunk.mesh);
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

std::pair<float, float> face_uv(const Vec3& point, const Vec3& normal, const FaceTexture& texture) {
    // World-aligned planar projection on the dominant axis, so neighbouring brushes line up.
    const Vec3 n{std::abs(normal.x), std::abs(normal.y), std::abs(normal.z)};
    float u = 0.0f;
    float v = 0.0f;
    if (n.z >= n.x && n.z >= n.y) {
        u = point.x;
        v = -point.y;
    } else if (n.x >= n.y) {
        u = point.y;
        v = -point.z;
    } else {
        u = point.x;
        v = -point.z;
    }
    const float radians = texture.rotation * kPi / 180.0f;
    const float c = std::cos(radians);
    const float s = std::sin(radians);
    const float ru = u * c - v * s;
    const float rv = u * s + v * c;
    return {ru / (64.0f * texture.scale_u) + texture.offset_u,
            rv / (64.0f * texture.scale_v) + texture.offset_v};
}

} // namespace ose::maps
