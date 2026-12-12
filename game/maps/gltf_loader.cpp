#include "game/maps/gltf_loader.h"

#include "engine/renderer/material_layers.h"

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace ose::maps {
namespace {

[[nodiscard]] Vec3 transform_point(const cgltf_float* matrix, const Vec3& point) {
    return {matrix[0] * point.x + matrix[4] * point.y + matrix[8] * point.z + matrix[12],
            matrix[1] * point.x + matrix[5] * point.y + matrix[9] * point.z + matrix[13],
            matrix[2] * point.x + matrix[6] * point.y + matrix[10] * point.z + matrix[14]};
}

[[nodiscard]] Vec3 transform_direction(const cgltf_float* matrix, const Vec3& vector) {
    return {matrix[0] * vector.x + matrix[4] * vector.y + matrix[8] * vector.z,
            matrix[1] * vector.x + matrix[5] * vector.y + matrix[9] * vector.z,
            matrix[2] * vector.x + matrix[6] * vector.y + matrix[10] * vector.z};
}

[[nodiscard]] Vec3 to_engine(const Vec3& gltf) {
    return {gltf.x, -gltf.z, gltf.y};
}

[[nodiscard]] Vec3 material_color(const cgltf_material* material) {
    if (material != nullptr && material->has_pbr_metallic_roughness) {
        const cgltf_float* color = material->pbr_metallic_roughness.base_color_factor;
        return {color[0], color[1], color[2]};
    }
    return {0.72f, 0.72f, 0.74f};
}

void append_primitive(const cgltf_primitive& primitive, const cgltf_float* world,
                      GeometryMesh& mesh) {
    if (primitive.type != cgltf_primitive_type_triangles) {
        return;
    }
    const cgltf_accessor* positions = nullptr;
    const cgltf_accessor* normals = nullptr;
    const cgltf_accessor* uvs = nullptr;
    const cgltf_accessor* colors =
        nullptr; // COLOR_0: lighting baked in Blender (AO), multiplies the tint
    for (cgltf_size i = 0; i < primitive.attributes_count; ++i) {
        const cgltf_attribute& attribute = primitive.attributes[i];
        if (attribute.type == cgltf_attribute_type_position) {
            positions = attribute.data;
        } else if (attribute.type == cgltf_attribute_type_normal) {
            normals = attribute.data;
        } else if (attribute.type == cgltf_attribute_type_texcoord && attribute.index == 0) {
            uvs = attribute.data;
        } else if (attribute.type == cgltf_attribute_type_color && attribute.index == 0) {
            colors = attribute.data;
        }
    }
    if (positions == nullptr || positions->count == 0) {
        return;
    }

    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    const Vec3 color = material_color(primitive.material);
    // Materials named "os_<layer>" (e.g. os_gravel) bind to the shared texture-array layer.
    float layer = 0.0f;
    if (primitive.material != nullptr && primitive.material->name != nullptr &&
        std::string_view{primitive.material->name}.starts_with("os_")) {
        layer = static_cast<float>(std::max(0, material_layer_index(primitive.material->name)));
    }
    for (cgltf_size i = 0; i < positions->count; ++i) {
        std::array<cgltf_float, 3> position{};
        std::array<cgltf_float, 3> normal{0.0f, 1.0f, 0.0f};
        std::array<cgltf_float, 2> uv{0.0f, 0.0f};
        cgltf_accessor_read_float(positions, i, position.data(), 3);
        if (normals != nullptr) {
            cgltf_accessor_read_float(normals, i, normal.data(), 3);
        }
        if (uvs != nullptr) {
            cgltf_accessor_read_float(uvs, i, uv.data(), 2);
        }
        const Vec3 world_position = transform_point(world, {position[0], position[1], position[2]});
        const Vec3 world_normal =
            normalized(transform_direction(world, {normal[0], normal[1], normal[2]}));
        GeometryVertex vertex;
        vertex.position = to_engine(world_position);
        vertex.normal = to_engine(world_normal);
        vertex.color = color;
        if (colors != nullptr) {
            std::array<cgltf_float, 4> baked{1.0f, 1.0f, 1.0f, 1.0f};
            cgltf_accessor_read_float(colors, i, baked.data(), 4);
            vertex.color = {color.x * baked[0], color.y * baked[1], color.z * baked[2]};
        }
        vertex.u = uv[0];
        vertex.v = uv[1];
        vertex.material = layer;
        mesh.vertices.push_back(vertex);
    }

    const cgltf_size index_count =
        primitive.indices != nullptr ? primitive.indices->count : positions->count;
    for (cgltf_size i = 0; i + 2 < index_count; i += 3) {
        std::array<cgltf_size, 3> indices{};
        if (primitive.indices != nullptr) {
            for (cgltf_size j = 0; j < 3; ++j) {
                indices[j] = cgltf_accessor_read_index(primitive.indices, i + j);
            }
        } else {
            indices = {i, i + 1, i + 2};
        }
        for (cgltf_size j = 0; j < 3; ++j) {
            if (indices[j] >= positions->count) {
                return;
            }
            mesh.indices.push_back(base + static_cast<uint32_t>(indices[j]));
        }
    }
}

void append_node(const cgltf_node& node, std::vector<GeometryMesh>& meshes, bool split, int depth) {
    if (depth > 64) {
        return;
    }
    if (node.mesh != nullptr) {
        if (split && !meshes.back().empty()) {
            meshes.emplace_back();
        }
        cgltf_float world[16]{};
        cgltf_node_transform_world(&node, world);
        for (cgltf_size i = 0; i < node.mesh->primitives_count; ++i) {
            append_primitive(node.mesh->primitives[i], world, meshes.back());
        }
    }
    for (cgltf_size i = 0; i < node.children_count; ++i) {
        append_node(*node.children[i], meshes, split, depth + 1);
    }
}

bool load_meshes(const std::string& path, std::vector<GeometryMesh>& meshes, bool split,
                 std::string& error) {
    cgltf_options options{};
    cgltf_data* data = nullptr;
    const cgltf_result result = cgltf_parse_file(&options, path.c_str(), &data);
    if (result != cgltf_result_success) {
        error = "cannot parse glTF: " + path;
        return false;
    }
    const cgltf_result loaded = cgltf_load_buffers(&options, data, path.c_str());
    if (loaded != cgltf_result_success) {
        cgltf_free(data);
        error = "cannot load glTF buffers: " + path;
        return false;
    }

    std::vector<GeometryMesh> parsed(1);
    if (data->scene != nullptr) {
        for (cgltf_size i = 0; i < data->scene->nodes_count; ++i) {
            append_node(*data->scene->nodes[i], parsed, split, 0);
        }
    } else {
        for (cgltf_size i = 0; i < data->nodes_count; ++i) {
            append_node(data->nodes[i], parsed, split, 0);
        }
    }
    cgltf_free(data);

    if (parsed.back().empty()) {
        parsed.pop_back();
    }
    if (parsed.empty()) {
        error = "glTF contains no triangle geometry: " + path;
        return false;
    }
    meshes = std::move(parsed);
    return true;
}

} // namespace

bool load_gltf_parts(const std::string& path, std::vector<GeometryMesh>& parts, std::string& error) {
    return load_meshes(path, parts, true, error);
}

bool load_gltf_mesh(const std::string& path, GeometryMesh& mesh, std::string& error) {
    std::vector<GeometryMesh> meshes;
    if (!load_meshes(path, meshes, false, error)) {
        return false;
    }
    mesh = std::move(meshes.front());
    return true;
}

} // namespace ose::maps
