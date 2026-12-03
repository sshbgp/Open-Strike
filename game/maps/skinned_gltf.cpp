#include "game/maps/skinned_gltf.h"

#include <cgltf.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace ose::maps {
namespace {

using Mat4 = std::array<float, 16>;

[[nodiscard]] Mat4 identity() {
    return {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
}

[[nodiscard]] Mat4 multiply(const Mat4& a, const Mat4& b) {
    Mat4 result{};
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            float value = 0.0f;
            for (int k = 0; k < 4; ++k) {
                value += a[k * 4 + row] * b[column * 4 + k];
            }
            result[column * 4 + row] = value;
        }
    }
    return result;
}

[[nodiscard]] Mat4 from_trs(const std::array<float, 3>& translation,
                            const std::array<float, 4>& rotation,
                            const std::array<float, 3>& scale) {
    const float x = rotation[0];
    const float y = rotation[1];
    const float z = rotation[2];
    const float w = rotation[3];
    const float xx = x * x;
    const float yy = y * y;
    const float zz = z * z;
    const float xy = x * y;
    const float xz = x * z;
    const float yz = y * z;
    const float wx = w * x;
    const float wy = w * y;
    const float wz = w * z;

    Mat4 result = identity();
    result[0] = (1.0f - 2.0f * (yy + zz)) * scale[0];
    result[1] = (2.0f * (xy + wz)) * scale[0];
    result[2] = (2.0f * (xz - wy)) * scale[0];
    result[4] = (2.0f * (xy - wz)) * scale[1];
    result[5] = (1.0f - 2.0f * (xx + zz)) * scale[1];
    result[6] = (2.0f * (yz + wx)) * scale[1];
    result[8] = (2.0f * (xz + wy)) * scale[2];
    result[9] = (2.0f * (yz - wx)) * scale[2];
    result[10] = (1.0f - 2.0f * (xx + yy)) * scale[2];
    result[12] = translation[0];
    result[13] = translation[1];
    result[14] = translation[2];
    return result;
}

[[nodiscard]] Vec3 transform_point(const Mat4& matrix, const Vec3& point) {
    return {matrix[0] * point.x + matrix[4] * point.y + matrix[8] * point.z + matrix[12],
            matrix[1] * point.x + matrix[5] * point.y + matrix[9] * point.z + matrix[13],
            matrix[2] * point.x + matrix[6] * point.y + matrix[10] * point.z + matrix[14]};
}

[[nodiscard]] Vec3 transform_normal(const Mat4& matrix, const Vec3& normal) {
    return normalized({matrix[0] * normal.x + matrix[4] * normal.y + matrix[8] * normal.z,
                       matrix[1] * normal.x + matrix[5] * normal.y + matrix[9] * normal.z,
                       matrix[2] * normal.x + matrix[6] * normal.y + matrix[10] * normal.z});
}

[[nodiscard]] std::array<float, 4> slerp(std::array<float, 4> a, std::array<float, 4> b, float t) {
    float dot_value = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    if (dot_value < 0.0f) {
        for (float& value : b) {
            value = -value;
        }
        dot_value = -dot_value;
    }
    if (dot_value > 0.9995f) {
        std::array<float, 4> result{};
        for (int i = 0; i < 4; ++i) {
            result[i] = a[i] + (b[i] - a[i]) * t;
        }
        const float length = std::sqrt(result[0] * result[0] + result[1] * result[1] +
                                       result[2] * result[2] + result[3] * result[3]);
        for (float& value : result) {
            value /= length;
        }
        return result;
    }
    const float theta = std::acos(std::clamp(dot_value, -1.0f, 1.0f));
    const float sin_theta = std::sin(theta);
    const float wa = std::sin((1.0f - t) * theta) / sin_theta;
    const float wb = std::sin(t * theta) / sin_theta;
    return {a[0] * wa + b[0] * wb, a[1] * wa + b[1] * wb, a[2] * wa + b[2] * wb,
            a[3] * wa + b[3] * wb};
}

template <typename T, std::size_t N>
[[nodiscard]] std::array<T, N> lerp_array(const std::array<T, N>& a, const std::array<T, N>& b,
                                          float t) {
    std::array<T, N> result{};
    for (std::size_t i = 0; i < N; ++i) {
        result[i] = a[i] + (b[i] - a[i]) * t;
    }
    return result;
}

[[nodiscard]] std::array<float, 4> read_vec4(const cgltf_accessor* accessor, cgltf_size index) {
    std::array<float, 4> value{0.0f, 0.0f, 0.0f, 0.0f};
    cgltf_accessor_read_float(accessor, index, value.data(), 4);
    return value;
}

[[nodiscard]] Vec3 transform_point(const cgltf_float* matrix, const Vec3& point) {
    return {matrix[0] * point.x + matrix[4] * point.y + matrix[8] * point.z + matrix[12],
            matrix[1] * point.x + matrix[5] * point.y + matrix[9] * point.z + matrix[13],
            matrix[2] * point.x + matrix[6] * point.y + matrix[10] * point.z + matrix[14]};
}

[[nodiscard]] Vec3 transform_direction(const cgltf_float* matrix, const Vec3& vector) {
    return normalized({matrix[0] * vector.x + matrix[4] * vector.y + matrix[8] * vector.z,
                       matrix[1] * vector.x + matrix[5] * vector.y + matrix[9] * vector.z,
                       matrix[2] * vector.x + matrix[6] * vector.y + matrix[10] * vector.z});
}

void append_skinned_primitive(const cgltf_primitive& primitive, const cgltf_float* mesh_world,
                              SkinnedModel& model) {
    if (primitive.type != cgltf_primitive_type_triangles) {
        return;
    }
    const cgltf_accessor* positions = nullptr;
    const cgltf_accessor* normals = nullptr;
    const cgltf_accessor* uvs = nullptr;
    const cgltf_accessor* joints = nullptr;
    const cgltf_accessor* weights = nullptr;
    for (cgltf_size i = 0; i < primitive.attributes_count; ++i) {
        const cgltf_attribute& attribute = primitive.attributes[i];
        switch (attribute.type) {
        case cgltf_attribute_type_position:
            positions = attribute.data;
            break;
        case cgltf_attribute_type_normal:
            normals = attribute.data;
            break;
        case cgltf_attribute_type_texcoord:
            if (attribute.index == 0) {
                uvs = attribute.data;
            }
            break;
        case cgltf_attribute_type_joints:
            if (attribute.index == 0) {
                joints = attribute.data;
            }
            break;
        case cgltf_attribute_type_weights:
            if (attribute.index == 0) {
                weights = attribute.data;
            }
            break;
        default:
            break;
        }
    }
    if (positions == nullptr || joints == nullptr || weights == nullptr) {
        return;
    }

    const uint32_t base = static_cast<uint32_t>(model.vertices.size());
    Vec3 color{0.72f, 0.72f, 0.74f};
    if (primitive.material != nullptr && primitive.material->has_pbr_metallic_roughness) {
        const cgltf_float* factor = primitive.material->pbr_metallic_roughness.base_color_factor;
        color = {factor[0], factor[1], factor[2]};
    }

    for (cgltf_size i = 0; i < positions->count; ++i) {
        std::array<cgltf_float, 3> position{};
        std::array<cgltf_float, 3> normal{0.0f, 1.0f, 0.0f};
        std::array<cgltf_float, 2> uv{0.0f, 0.0f};
        std::array<cgltf_uint, 4> joint_values{};
        std::array<cgltf_float, 4> weight_values{};
        cgltf_accessor_read_float(positions, i, position.data(), 3);
        if (normals != nullptr) {
            cgltf_accessor_read_float(normals, i, normal.data(), 3);
        }
        if (uvs != nullptr) {
            cgltf_accessor_read_float(uvs, i, uv.data(), 2);
        }
        cgltf_accessor_read_uint(joints, i, joint_values.data(), 4);
        cgltf_accessor_read_float(weights, i, weight_values.data(), 4);

        SkinVertex vertex;
        const Vec3 world_position =
            transform_point(mesh_world, {position[0], position[1], position[2]});
        const Vec3 world_normal =
            transform_direction(mesh_world, {normal[0], normal[1], normal[2]});
        vertex.vertex.position = {world_position.x, -world_position.z, world_position.y};
        vertex.vertex.normal = {world_normal.x, -world_normal.z, world_normal.y};
        vertex.vertex.color = color;
        vertex.vertex.u = uv[0];
        vertex.vertex.v = uv[1];
        for (int j = 0; j < 4; ++j) {
            vertex.joints[static_cast<std::size_t>(j)] = joint_values[j];
            vertex.weights[static_cast<std::size_t>(j)] = weight_values[j];
        }
        model.vertices.push_back(vertex);
    }

    const cgltf_size index_count =
        primitive.indices != nullptr ? primitive.indices->count : positions->count;
    for (cgltf_size i = 0; i + 2 < index_count; i += 3) {
        for (cgltf_size j = 0; j < 3; ++j) {
            const cgltf_size index = primitive.indices != nullptr
                                         ? cgltf_accessor_read_index(primitive.indices, i + j)
                                         : i + j;
            if (index < positions->count) {
                model.indices.push_back(base + static_cast<uint32_t>(index));
            }
        }
    }
}

void append_meshes(const cgltf_node& node, const cgltf_skin* skin, SkinnedModel& model, int depth) {
    if (depth > 64) {
        return;
    }
    if (node.mesh != nullptr && node.skin == skin) {
        cgltf_float world[16]{};
        cgltf_node_transform_world(&node, world);
        for (cgltf_size i = 0; i < node.mesh->primitives_count; ++i) {
            append_skinned_primitive(node.mesh->primitives[i], world, model);
        }
    }
    for (cgltf_size i = 0; i < node.children_count; ++i) {
        append_meshes(*node.children[i], skin, model, depth + 1);
    }
}

[[nodiscard]] int joint_index_for_node(const cgltf_skin* skin, const cgltf_node* node) {
    for (cgltf_size i = 0; i < skin->joints_count; ++i) {
        if (skin->joints[i] == node) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

[[nodiscard]] int parent_joint_index(const cgltf_skin* skin, const cgltf_node* node) {
    const cgltf_node* parent = node->parent;
    while (parent != nullptr) {
        const int index = joint_index_for_node(skin, parent);
        if (index >= 0) {
            return index;
        }
        parent = parent->parent;
    }
    return -1;
}

[[nodiscard]] std::vector<Mat4> compute_world_matrices(const SkinnedModel& model, int clip_index,
                                                       float time) {
    std::vector<std::array<float, 3>> translations(model.joints.size());
    std::vector<std::array<float, 4>> rotations(model.joints.size());
    std::vector<std::array<float, 3>> scales(model.joints.size());
    for (std::size_t i = 0; i < model.joints.size(); ++i) {
        translations[i] = model.joints[i].bind_translation;
        rotations[i] = model.joints[i].bind_rotation;
        scales[i] = model.joints[i].bind_scale;
    }

    if (clip_index >= 0 && clip_index < static_cast<int>(model.clips.size())) {
        const AnimationClip& clip = model.clips[static_cast<std::size_t>(clip_index)];
        const float t = std::fmod(std::max(time, 0.0f), std::max(clip.duration, 0.001f));
        for (const AnimationChannel& channel : clip.channels) {
            if (channel.joint < 0 || channel.joint >= static_cast<int>(model.joints.size()) ||
                channel.values.empty()) {
                continue;
            }
            std::size_t index = 0;
            float blend = 0.0f;
            if (channel.times.size() > 1) {
                const auto it = std::upper_bound(channel.times.begin(), channel.times.end(), t);
                index = static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(
                    it - channel.times.begin() - 1, 0,
                    static_cast<std::ptrdiff_t>(channel.times.size() - 2)));
                const float t0 = channel.times[index];
                const float t1 = channel.times[index + 1];
                blend = std::clamp((t - t0) / std::max(t1 - t0, 1.0e-6f), 0.0f, 1.0f);
            }
            const auto& a = channel.values[index];
            const auto& b = channel.values[std::min(index + 1, channel.values.size() - 1)];
            if (channel.path == AnimationPath::rotation) {
                rotations[static_cast<std::size_t>(channel.joint)] = slerp(a, b, blend);
            } else if (channel.path == AnimationPath::translation) {
                translations[static_cast<std::size_t>(channel.joint)] =
                    lerp_array(std::array<float, 3>{a[0], a[1], a[2]},
                               std::array<float, 3>{b[0], b[1], b[2]}, blend);
            } else {
                scales[static_cast<std::size_t>(channel.joint)] =
                    lerp_array(std::array<float, 3>{a[0], a[1], a[2]},
                               std::array<float, 3>{b[0], b[1], b[2]}, blend);
            }
        }
    }

    std::vector<Mat4> world(model.joints.size(), identity());
    std::vector<bool> solved(model.joints.size(), false);
    const auto solve = [&](auto&& self, int index) -> Mat4 {
        if (index < 0 || index >= static_cast<int>(model.joints.size())) {
            return identity();
        }
        if (solved[static_cast<std::size_t>(index)]) {
            return world[static_cast<std::size_t>(index)];
        }
        const SkinJoint& joint = model.joints[static_cast<std::size_t>(index)];
        const Mat4 local = from_trs(translations[static_cast<std::size_t>(index)],
                                    rotations[static_cast<std::size_t>(index)],
                                    scales[static_cast<std::size_t>(index)]);
        world[static_cast<std::size_t>(index)] = multiply(self(self, joint.parent), local);
        solved[static_cast<std::size_t>(index)] = true;
        return world[static_cast<std::size_t>(index)];
    };
    for (int i = 0; i < static_cast<int>(model.joints.size()); ++i) {
        (void)solve(solve, i);
    }

    return world;
}

[[nodiscard]] std::vector<Mat4> compute_skin_matrices(const SkinnedModel& model, int clip_index,
                                                      float time) {
    const std::vector<Mat4> world = compute_world_matrices(model, clip_index, time);
    std::vector<Mat4> skin_matrices(model.joints.size(), identity());
    for (std::size_t i = 0; i < model.joints.size(); ++i) {
        Mat4 inverse_bind{};
        std::copy(model.joints[i].inverse_bind.begin(), model.joints[i].inverse_bind.end(),
                  inverse_bind.begin());
        skin_matrices[i] = multiply(world[i], inverse_bind);
    }
    return skin_matrices;
}

} // namespace

bool load_skinned_gltf(const std::string& path, SkinnedModel& model, std::string& error) {
    cgltf_options options{};
    cgltf_data* data = nullptr;
    const cgltf_result result = cgltf_parse_file(&options, path.c_str(), &data);
    if (result != cgltf_result_success) {
        error = "cannot parse skinned glTF: " + path;
        return false;
    }
    const cgltf_result loaded = cgltf_load_buffers(&options, data, path.c_str());
    if (loaded != cgltf_result_success) {
        cgltf_free(data);
        error = "cannot load skinned glTF buffers: " + path;
        return false;
    }
    if (data->skins_count == 0) {
        cgltf_free(data);
        error = "glTF has no skin: " + path;
        return false;
    }

    const cgltf_skin* skin = &data->skins[0];
    SkinnedModel parsed;
    for (cgltf_size i = 0; i < skin->joints_count; ++i) {
        const cgltf_node* node = skin->joints[i];
        SkinJoint joint;
        joint.name = node->name != nullptr ? node->name : "joint_" + std::to_string(i);
        joint.parent = parent_joint_index(skin, node);
        if (node->has_translation) {
            joint.bind_translation = {node->translation[0], node->translation[1],
                                      node->translation[2]};
        }
        if (node->has_rotation) {
            joint.bind_rotation = {node->rotation[0], node->rotation[1], node->rotation[2],
                                   node->rotation[3]};
        }
        if (node->has_scale) {
            joint.bind_scale = {node->scale[0], node->scale[1], node->scale[2]};
        }
        if (skin->inverse_bind_matrices != nullptr) {
            std::array<cgltf_float, 16> matrix{};
            cgltf_accessor_read_float(skin->inverse_bind_matrices, i, matrix.data(), 16);
            std::copy(matrix.begin(), matrix.end(), joint.inverse_bind.begin());
        } else {
            const Mat4 identity_matrix = identity();
            std::copy(identity_matrix.begin(), identity_matrix.end(), joint.inverse_bind.begin());
        }
        parsed.joints.push_back(joint);
    }

    if (data->scene != nullptr) {
        for (cgltf_size i = 0; i < data->scene->nodes_count; ++i) {
            append_meshes(*data->scene->nodes[i], skin, parsed, 0);
        }
    } else {
        for (cgltf_size i = 0; i < data->nodes_count; ++i) {
            append_meshes(data->nodes[i], skin, parsed, 0);
        }
    }

    for (cgltf_size a = 0; a < data->animations_count; ++a) {
        const cgltf_animation& animation = data->animations[a];
        AnimationClip clip;
        clip.name = animation.name != nullptr ? animation.name : "clip_" + std::to_string(a);
        for (cgltf_size c = 0; c < animation.channels_count; ++c) {
            const cgltf_animation_channel& source = animation.channels[c];
            if (source.target_node == nullptr || source.sampler == nullptr) {
                continue;
            }
            const int joint = joint_index_for_node(skin, source.target_node);
            if (joint < 0) {
                continue;
            }
            AnimationPath animation_path = AnimationPath::translation;
            if (source.target_path == cgltf_animation_path_type_rotation) {
                animation_path = AnimationPath::rotation;
            } else if (source.target_path == cgltf_animation_path_type_scale) {
                animation_path = AnimationPath::scale;
            } else if (source.target_path != cgltf_animation_path_type_translation) {
                continue;
            }
            AnimationChannel channel;
            channel.joint = joint;
            channel.path = animation_path;
            const cgltf_accessor* input = source.sampler->input;
            const cgltf_accessor* output = source.sampler->output;
            if (input == nullptr || output == nullptr) {
                continue;
            }
            for (cgltf_size i = 0; i < input->count; ++i) {
                float time = 0.0f;
                cgltf_accessor_read_float(input, i, &time, 1);
                channel.times.push_back(time);
                channel.values.push_back(read_vec4(output, i));
                clip.duration = std::max(clip.duration, time);
            }
            if (!channel.times.empty()) {
                clip.channels.push_back(std::move(channel));
            }
        }
        if (!clip.channels.empty()) {
            parsed.clips.push_back(std::move(clip));
        }
    }

    cgltf_free(data);
    if (parsed.empty()) {
        error = "skinned glTF has no skinned mesh geometry: " + path;
        return false;
    }
    model = std::move(parsed);
    return true;
}

void sample_skinned_model(const SkinnedModel& model, int clip_index, float time,
                          GeometryMesh& out) {
    out.vertices.clear();
    out.indices = model.indices;
    out.vertices.reserve(model.vertices.size());

    const std::vector<Mat4> skin_matrices = compute_skin_matrices(model, clip_index, time);
    for (const SkinVertex& source : model.vertices) {
        Vec3 position{};
        Vec3 normal{};
        float total_weight = 0.0f;
        for (int i = 0; i < 4; ++i) {
            const float weight = source.weights[static_cast<std::size_t>(i)];
            const std::uint32_t joint = source.joints[static_cast<std::size_t>(i)];
            if (weight <= 0.0f || joint >= skin_matrices.size()) {
                continue;
            }
            position += transform_point(skin_matrices[joint], source.vertex.position) * weight;
            normal += transform_normal(skin_matrices[joint], source.vertex.normal) * weight;
            total_weight += weight;
        }
        GeometryVertex vertex = source.vertex;
        if (total_weight > 0.0001f) {
            vertex.position = position / total_weight;
            vertex.normal = normalized(normal);
        }
        out.vertices.push_back(vertex);
    }
}

std::vector<std::array<float, 16>> sample_skin_palette(const SkinnedModel& model, int clip,
                                                       float time) {
    return compute_skin_matrices(model, clip, time);
}

std::vector<std::array<float, 16>> sample_bone_world_matrices(const SkinnedModel& model, int clip,
                                                              float time) {
    return compute_world_matrices(model, clip, time);
}

int find_joint(const SkinnedModel& model, std::string_view name) {
    for (std::size_t i = 0; i < model.joints.size(); ++i) {
        if (model.joints[i].name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

std::vector<std::array<float, 16>> blend_skin_palettes(const std::vector<std::array<float, 16>>& a,
                                                       const std::vector<std::array<float, 16>>& b,
                                                       float blend) {
    if (a.size() != b.size()) {
        return blend < 0.5f ? a : b;
    }
    const float t = std::clamp(blend, 0.0f, 1.0f);
    std::vector<std::array<float, 16>> result = a;
    for (std::size_t joint = 0; joint < result.size(); ++joint) {
        for (std::size_t i = 0; i < 16; ++i) {
            result[joint][i] = a[joint][i] + (b[joint][i] - a[joint][i]) * t;
        }
    }
    return result;
}

void sample_skinned_model_blend(const SkinnedModel& model, int clip_a, float time_a, int clip_b,
                                float time_b, float blend, GeometryMesh& out) {
    if (blend <= 0.0f) {
        sample_skinned_model(model, clip_a, time_a, out);
        return;
    }
    if (blend >= 1.0f) {
        sample_skinned_model(model, clip_b, time_b, out);
        return;
    }

    GeometryMesh a;
    GeometryMesh b;
    sample_skinned_model(model, clip_a, time_a, a);
    sample_skinned_model(model, clip_b, time_b, b);
    if (a.vertices.size() != b.vertices.size()) {
        out = std::move(b);
        return;
    }

    out.indices = a.indices;
    out.vertices.resize(a.vertices.size());
    for (std::size_t i = 0; i < a.vertices.size(); ++i) {
        out.vertices[i] = a.vertices[i];
        out.vertices[i].position =
            a.vertices[i].position + (b.vertices[i].position - a.vertices[i].position) * blend;
        out.vertices[i].normal = normalized(a.vertices[i].normal +
                                            (b.vertices[i].normal - a.vertices[i].normal) * blend);
    }
}

} // namespace ose::maps
