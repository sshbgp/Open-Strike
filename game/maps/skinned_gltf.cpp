#include "game/maps/skinned_gltf.h"

#include "engine/renderer/material_layers.h"

#include <cgltf.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <numeric>
#include <optional>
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

[[nodiscard]] bool append_skinned_primitive(const cgltf_primitive& primitive, SkinnedModel& model) {
    if (primitive.type != cgltf_primitive_type_triangles) {
        return false;
    }
    const cgltf_accessor* positions = nullptr;
    const cgltf_accessor* normals = nullptr;
    const cgltf_accessor* uvs = nullptr;
    const cgltf_accessor* joints = nullptr;
    const cgltf_accessor* weights = nullptr;
    const cgltf_accessor* colors = nullptr; // COLOR_0: AO baked in Blender, multiplies the colour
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
            if (attribute.index != 0) {
                return false;
            }
            joints = attribute.data;
            break;
        case cgltf_attribute_type_weights:
            if (attribute.index != 0) {
                return false;
            }
            weights = attribute.data;
            break;
        case cgltf_attribute_type_color:
            if (attribute.index == 0) {
                colors = attribute.data;
            }
            break;
        default:
            break;
        }
    }
    if (positions == nullptr || joints == nullptr || weights == nullptr ||
        joints->type != cgltf_type_vec4 || weights->type != cgltf_type_vec4 ||
        (joints->component_type != cgltf_component_type_r_8u &&
         joints->component_type != cgltf_component_type_r_16u)) {
        return false;
    }

    const uint32_t base = static_cast<uint32_t>(model.vertices.size());
    Vec3 color{0.72f, 0.72f, 0.74f};
    if (primitive.material != nullptr && primitive.material->has_pbr_metallic_roughness) {
        const cgltf_float* factor = primitive.material->pbr_metallic_roughness.base_color_factor;
        color = {factor[0], factor[1], factor[2]};
    }
    // Same binding as static models: "os_<layer>" materials use that texture-array layer.
    float layer = 0.0f;
    if (primitive.material != nullptr && primitive.material->name != nullptr &&
        std::string_view{primitive.material->name}.starts_with("os_")) {
        layer = static_cast<float>(std::max(0, material_layer_index(primitive.material->name)));
    }
    SkinVertex::TeamVariant team_variant = SkinVertex::TeamVariant::shared;
    if (primitive.material != nullptr && primitive.material->name != nullptr) {
        const std::string_view material_name{primitive.material->name};
        if (material_name.ends_with("viewmodel_sleeve_ct")) {
            team_variant = SkinVertex::TeamVariant::ct;
        } else if (material_name.ends_with("viewmodel_sleeve_t")) {
            team_variant = SkinVertex::TeamVariant::t;
        }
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
        if (!cgltf_accessor_read_uint(joints, i, joint_values.data(), 4) ||
            !cgltf_accessor_read_float(weights, i, weight_values.data(), 4)) {
            return false;
        }
        for (std::size_t j = 0; j < weight_values.size(); ++j) {
            if (joint_values[j] >= model.joints.size() || !std::isfinite(weight_values[j]) ||
                weight_values[j] < 0.0f || weight_values[j] > 1.0f) {
                return false;
            }
        }
        const float total_weight =
            std::accumulate(weight_values.begin(), weight_values.end(), 0.0f);
        if (total_weight <= 0.0f) {
            return false;
        }

        // The inverse binds already map mesh coordinates into joint space.
        SkinVertex vertex;
        vertex.vertex.position = {position[0], -position[2], position[1]};
        vertex.vertex.normal = {normal[0], -normal[2], normal[1]};
        vertex.vertex.color = color;
        if (colors != nullptr) {
            std::array<cgltf_float, 4> baked{1.0f, 1.0f, 1.0f, 1.0f};
            cgltf_accessor_read_float(colors, i, baked.data(), 4);
            vertex.vertex.color = {color.x * baked[0], color.y * baked[1], color.z * baked[2]};
        }
        vertex.vertex.material = layer;
        vertex.vertex.u = uv[0];
        vertex.vertex.v = uv[1];
        vertex.team_variant = team_variant;
        for (int j = 0; j < 4; ++j) {
            vertex.joints[static_cast<std::size_t>(j)] = joint_values[j];
            vertex.weights[static_cast<std::size_t>(j)] = weight_values[j] / total_weight;
        }
        model.vertices.push_back(vertex);
    }

    const cgltf_size index_count =
        primitive.indices != nullptr ? primitive.indices->count : positions->count;
    if (index_count % 3 != 0) {
        return false;
    }
    for (cgltf_size i = 0; i < index_count; ++i) {
        const cgltf_size index =
            primitive.indices != nullptr ? cgltf_accessor_read_index(primitive.indices, i) : i;
        if (index >= positions->count) {
            return false;
        }
        model.indices.push_back(base + static_cast<uint32_t>(index));
    }
    return true;
}

[[nodiscard]] int joint_index_for_node(const cgltf_skin* skin, const cgltf_node* node) {
    for (cgltf_size i = 0; i < skin->joints_count; ++i) {
        if (skin->joints[i] == node) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

struct LocalPose {
    std::vector<std::array<float, 3>> translations;
    std::vector<std::array<float, 4>> rotations;
    std::vector<std::array<float, 3>> scales;
};

[[nodiscard]] LocalPose sample_local_pose(const SkinnedModel& model, int clip_index, float time,
                                          ClipPlayback playback = ClipPlayback::loop) {
    LocalPose pose;
    pose.translations.resize(model.joints.size());
    pose.rotations.resize(model.joints.size());
    pose.scales.resize(model.joints.size());
    auto& translations = pose.translations;
    auto& rotations = pose.rotations;
    auto& scales = pose.scales;
    for (std::size_t i = 0; i < model.joints.size(); ++i) {
        translations[i] = model.joints[i].bind_translation;
        rotations[i] = model.joints[i].bind_rotation;
        scales[i] = model.joints[i].bind_scale;
    }

    if (clip_index >= 0 && clip_index < static_cast<int>(model.clips.size())) {
        const AnimationClip& clip = model.clips[static_cast<std::size_t>(clip_index)];
        const float duration = std::max(clip.duration, 0.0f);
        const float elapsed = std::isfinite(time) ? std::max(time, 0.0f) : 0.0f;
        const float t = playback == ClipPlayback::loop && duration > 0.0f
                            ? std::fmod(elapsed, duration)
                            : std::min(elapsed, duration);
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
    return pose;
}

// Rotates joint `root` and everything below it about a glTF-space axis through the joint's
// current position. Axes: +Z = character right (pitch), +Y = up (yaw), +X = forward (roll); the
// character faces engine +X.
void rotate_subtree(const SkinnedModel& model, std::vector<Mat4>& world, int root,
                    std::array<float, 3> axis, float degrees) {
    if (root < 0 || std::abs(degrees) < 1.0e-3f) {
        return;
    }
    const float half = degrees * 0.00872664626f; // degrees -> radians / 2
    const float s = std::sin(half);
    const std::array<float, 4> q{axis[0] * s, axis[1] * s, axis[2] * s, std::cos(half)};
    const Mat4& r = world[static_cast<std::size_t>(root)];
    const std::array<float, 3> pivot{r[12], r[13], r[14]};
    const Mat4 about = multiply(
        from_trs(pivot, q, {1.0f, 1.0f, 1.0f}),
        from_trs({-pivot[0], -pivot[1], -pivot[2]}, {0.0f, 0.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 1.0f}));
    for (std::size_t j = 0; j < model.joints.size(); ++j) {
        int p = static_cast<int>(j);
        while (p >= 0 && p != root) {
            p = model.joints[static_cast<std::size_t>(p)].parent;
        }
        if (p == root) {
            world[j] = multiply(about, world[j]);
        }
    }
}

using V3 = std::array<float, 3>;
V3 joint_position(const std::vector<Mat4>& world, int joint) {
    const Mat4& m = world[static_cast<std::size_t>(joint)];
    return {m[12], m[13], m[14]};
}
V3 sub3(const V3& a, const V3& b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}
float dot3(const V3& a, const V3& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
V3 cross3(const V3& a, const V3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
float length3(const V3& a) {
    return std::sqrt(dot3(a, a));
}

void rotate_subtree(const SkinnedModel& model, std::vector<Mat4>& world, int root,
                    std::array<float, 3> axis, float degrees);

// Turns joint `root`'s subtree so the direction root->`from` points along root->`to`.
void aim_subtree(const SkinnedModel& model, std::vector<Mat4>& world, int root, const V3& from,
                 const V3& to) {
    const V3 pivot = joint_position(world, root);
    const V3 a = sub3(from, pivot);
    const V3 b = sub3(to, pivot);
    const float la = length3(a);
    const float lb = length3(b);
    if (la < 1e-5f || lb < 1e-5f) {
        return;
    }
    V3 axis = cross3(a, b);
    const float s = length3(axis);
    if (s < 1e-6f) {
        return;
    }
    axis = {axis[0] / s, axis[1] / s, axis[2] / s};
    const float angle = std::atan2(s, dot3(a, b)) * 57.2957795f;
    rotate_subtree(model, world, root, axis, angle);
}

// Two-bone leg IK: moves the ankle of thigh/calf/foot by `raise` (model +Y), keeping the knee
// bending the way it already bends.
void raise_foot(const SkinnedModel& model, std::vector<Mat4>& world, int thigh, int calf, int foot,
                float raise) {
    if (thigh < 0 || calf < 0 || foot < 0 || std::abs(raise) < 1e-4f) {
        return;
    }
    const V3 hip = joint_position(world, thigh);
    const V3 knee = joint_position(world, calf);
    const V3 ankle = joint_position(world, foot);
    const V3 target{ankle[0], ankle[1] + raise, ankle[2]};
    const float upper = length3(sub3(knee, hip));
    const float lower = length3(sub3(ankle, knee));
    V3 to_target = sub3(target, hip);
    float reach = length3(to_target);
    if (reach < 1e-4f) {
        return;
    }
    const V3 dir{to_target[0] / reach, to_target[1] / reach, to_target[2] / reach};
    reach = std::clamp(reach, std::abs(upper - lower) + 1e-3f, upper + lower - 1e-3f);
    // Bend plane: the current knee offset from the hip->target line.
    const V3 hk = sub3(knee, hip);
    V3 bend = sub3(hk, V3{dir[0] * dot3(hk, dir), dir[1] * dot3(hk, dir), dir[2] * dot3(hk, dir)});
    float bend_length = length3(bend);
    if (bend_length < 1e-4f) {
        bend = {1.0f, 0.0f, 0.0f}; // straight leg: knees bend forward (+X)
        bend_length = 1.0f;
    }
    bend = {bend[0] / bend_length, bend[1] / bend_length, bend[2] / bend_length};
    const float along = (upper * upper - lower * lower + reach * reach) / (2.0f * reach);
    const float out = std::sqrt(std::max(0.0f, upper * upper - along * along));
    const V3 new_knee{hip[0] + dir[0] * along + bend[0] * out,
                      hip[1] + dir[1] * along + bend[1] * out,
                      hip[2] + dir[2] * along + bend[2] * out};
    aim_subtree(model, world, thigh, knee, new_knee);
    aim_subtree(model, world, calf, joint_position(world, foot), target);
}

void plant_feet(const SkinnedModel& model, std::vector<Mat4>& world, const BodyPose& body) {
    if (!body.ground) {
        return;
    }
    const int pelvis = find_joint(model, "pelvis");
    struct Leg {
        int thigh, calf, foot;
        float ground = 0.0f;
    };
    std::array<Leg, 2> legs{
        Leg{find_joint(model, "thigh_l"), find_joint(model, "calf_l"), find_joint(model, "foot_l")},
        Leg{find_joint(model, "thigh_r"), find_joint(model, "calf_r"),
            find_joint(model, "foot_r")}};
    for (Leg& leg : legs) {
        if (leg.foot < 0 || pelvis < 0) {
            return;
        }
        leg.ground = std::clamp(body.ground(joint_position(world, leg.foot)), -0.5f, 0.5f);
    }
    // Hips drop to let the lower foot reach down (limited); then each foot rises onto its floor.
    const float shift = std::clamp(std::min({legs[0].ground, legs[1].ground, 0.0f}), -0.3f, 0.0f);
    if (shift < -1e-4f) {
        for (std::size_t j = 0; j < model.joints.size(); ++j) {
            int p = static_cast<int>(j);
            while (p >= 0 && p != pelvis) {
                p = model.joints[static_cast<std::size_t>(p)].parent;
            }
            if (p == pelvis) {
                world[j][13] += shift;
            }
        }
    }
    for (const Leg& leg : legs) {
        raise_foot(model, world, leg.thigh, leg.calf, leg.foot, std::max(0.0f, leg.ground - shift));
    }
}

void apply_body_pose(const SkinnedModel& model, std::vector<Mat4>& world, const BodyPose& body) {
    constexpr std::array<float, 3> kPitch{0.0f, 0.0f, 1.0f};
    constexpr std::array<float, 3> kYaw{0.0f, 1.0f, 0.0f};
    constexpr std::array<float, 3> kRoll{1.0f, 0.0f, 0.0f};
    plant_feet(model, world, body);
    // Strafe lean from the waist (before pitch/twist so those act on the leaned spine).
    rotate_subtree(model, world, find_joint(model, "spine_01"), kRoll, -body.lean_degrees);
    // Aim pitch: spine bends 70%; arms (with the weapon) and head make up the rest.
    const float pitch = body.pitch_degrees;
    rotate_subtree(model, world, find_joint(model, "spine_01"), kPitch, 0.2f * pitch);
    rotate_subtree(model, world, find_joint(model, "spine_02"), kPitch, 0.2f * pitch);
    rotate_subtree(model, world, find_joint(model, "spine_03"), kPitch, 0.3f * pitch);
    for (const char* name : {"clavicle_l", "clavicle_r", "neck_01"}) {
        rotate_subtree(model, world, find_joint(model, name), kPitch, 0.3f * pitch);
    }
    // Twist toward the aim, spread up the spine (the hips and legs keep the body yaw).
    const float twist = body.twist_degrees;
    rotate_subtree(model, world, find_joint(model, "spine_01"), kYaw, 0.3f * twist);
    rotate_subtree(model, world, find_joint(model, "spine_02"), kYaw, 0.3f * twist);
    rotate_subtree(model, world, find_joint(model, "spine_03"), kYaw, 0.4f * twist);
}

[[nodiscard]] std::vector<Mat4> compute_world_matrices(const SkinnedModel& model, int clip_index,
                                                       float time, const ClipLayer* layer = nullptr,
                                                       const BodyPose* body = nullptr,
                                                       ClipPlayback playback = ClipPlayback::loop) {
    LocalPose pose = sample_local_pose(model, clip_index, time, playback);
    if (layer != nullptr && layer->weight > 0.0f && layer->mask != nullptr &&
        layer->mask->size() == model.joints.size() && layer->clip >= 0 &&
        layer->clip < static_cast<int>(model.clips.size())) {
        const LocalPose over = sample_local_pose(model, layer->clip, layer->time);
        const float w = std::min(layer->weight, 1.0f);
        for (std::size_t j = 0; j < model.joints.size(); ++j) {
            if ((*layer->mask)[j]) {
                pose.rotations[j] = slerp(pose.rotations[j], over.rotations[j], w);
                pose.translations[j] = lerp_array(pose.translations[j], over.translations[j], w);
                pose.scales[j] = lerp_array(pose.scales[j], over.scales[j], w);
            }
        }
    }
    const auto& translations = pose.translations;
    const auto& rotations = pose.rotations;
    const auto& scales = pose.scales;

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
        const Mat4 local = joint.bind_matrix
                               ? *joint.bind_matrix
                               : from_trs(translations[static_cast<std::size_t>(index)],
                                          rotations[static_cast<std::size_t>(index)],
                                          scales[static_cast<std::size_t>(index)]);
        const Mat4 parent_world = self(self, joint.parent);
        world[static_cast<std::size_t>(index)] = multiply(
            joint.parent_bridge ? multiply(parent_world, *joint.parent_bridge) : parent_world,
            local);
        for (const auto& grip : model.grips) {
            if (index == grip.hand) {
                // Keep the baked elbow and wrist reach. Orient fingers in the moving
                // grip frame, including when a reload moves the target off the gun.
                const Mat4 aligned = multiply(self(self, grip.target), grip.hand_in_target);
                auto& hand = world[static_cast<std::size_t>(index)];
                for (int col = 0; col < 3; ++col) {
                    std::copy_n(aligned.begin() + 4 * col, 3, hand.begin() + 4 * col);
                }
            }
        }
        solved[static_cast<std::size_t>(index)] = true;
        return world[static_cast<std::size_t>(index)];
    };
    for (int i = 0; i < static_cast<int>(model.joints.size()); ++i) {
        (void)solve(solve, i);
    }
    if (body != nullptr) {
        apply_body_pose(model, world, *body);
    }
    return world;
}

// Vertices are converted from glTF (Y-up) to engine space (Z-up) at load time:
// engine = C * gltf with C = [x, -z, y]. Joint matrices are evaluated in glTF space, so
// they must be conjugated (C * M * C^-1) before they are applied to engine-space vertices.
[[nodiscard]] Mat4 gltf_to_engine(const Mat4& m) {
    // Column-major. C maps (x, y, z) -> (x, -z, y); C^-1 maps (x, y, z) -> (x, z, -y).
    Mat4 c = identity();
    c[5] = 0.0f;
    c[6] = 1.0f;  // column 1 (y) -> +z
    c[9] = -1.0f; // column 2 (z) -> -y
    c[10] = 0.0f;
    Mat4 c_inv = identity();
    c_inv[5] = 0.0f;
    c_inv[6] = -1.0f;
    c_inv[9] = 1.0f;
    c_inv[10] = 0.0f;
    return multiply(multiply(c, m), c_inv);
}

[[nodiscard]] std::vector<Mat4> compute_skin_matrices(const SkinnedModel& model, int clip_index,
                                                      float time, const ClipLayer* layer = nullptr,
                                                      const BodyPose* body = nullptr,
                                                      ClipPlayback playback = ClipPlayback::loop) {
    const std::vector<Mat4> world =
        compute_world_matrices(model, clip_index, time, layer, body, playback);
    std::vector<Mat4> skin_matrices(model.joints.size(), identity());
    for (std::size_t i = 0; i < model.joints.size(); ++i) {
        Mat4 inverse_bind{};
        std::copy(model.joints[i].inverse_bind.begin(), model.joints[i].inverse_bind.end(),
                  inverse_bind.begin());
        skin_matrices[i] = gltf_to_engine(multiply(world[i], inverse_bind));
    }
    return skin_matrices;
}

} // namespace

std::string canonical_skin_joint_name(std::string_view name) {
    if (name == "forearm_l") {
        return "lowerarm_l";
    }
    if (name == "forearm_r") {
        return "lowerarm_r";
    }
    return std::string{name};
}

void configure_viewmodel_grips(SkinnedModel& model) {
    model.grips = {};
    const int weapon = find_joint(model, "weapon");
    if (weapon < 0)
        return;
    const auto rest = compute_world_matrices(model, -1, 0);
    for (int i = 0; i < 2; ++i) {
        const int hand = find_joint(model, i ? "hand_l" : "hand_r");
        const int target = find_joint(model, i ? "ik_hand_l" : "ik_hand_r");
        if (hand < 0 || target < 0 || model.joints[target].parent != weapon)
            continue;
        bool cycle = false;
        for (int parent = weapon; parent >= 0; parent = model.joints[parent].parent)
            cycle |= parent == hand;
        if (!cycle)
            model.grips[i] = {hand, target, multiply(model.joints[target].inverse_bind, rest[hand])};
    }
}

bool load_skinned_gltf(const std::string& path, SkinnedModel& model, std::string& error) {
    cgltf_options options{};
    cgltf_data* raw = nullptr;
    const cgltf_result result = cgltf_parse_file(&options, path.c_str(), &raw);
    if (result != cgltf_result_success) {
        error = "cannot parse skinned glTF: " + path;
        return false;
    }
    const std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(raw, cgltf_free);
    const cgltf_result loaded = cgltf_load_buffers(&options, data.get(), path.c_str());
    if (loaded != cgltf_result_success) {
        error = "cannot load skinned glTF buffers: " + path;
        return false;
    }
    if (cgltf_validate(data.get()) != cgltf_result_success) {
        error = "invalid skinned glTF: " + path;
        return false;
    }
    if (data->skins_count == 0 || data->skins[0].joints_count == 0) {
        error = "glTF has no skin: " + path;
        return false;
    }

    const cgltf_skin* skin = &data->skins[0];
    SkinnedModel parsed;
    std::vector<bool> bridge_nodes(data->nodes_count);
    std::vector<bool> seen_joints(data->nodes_count);
    const cgltf_accessor* inverse_bind = skin->inverse_bind_matrices;
    if (inverse_bind != nullptr && (inverse_bind->type != cgltf_type_mat4 ||
                                    inverse_bind->component_type != cgltf_component_type_r_32f ||
                                    inverse_bind->count < skin->joints_count)) {
        error = "invalid inverse-bind accessor: " + path;
        return false;
    }
    for (cgltf_size i = 0; i < skin->joints_count; ++i) {
        const cgltf_node* node = skin->joints[i];
        SkinJoint joint;
        joint.name = canonical_skin_joint_name(
            node->name != nullptr ? node->name : "joint_" + std::to_string(i));
        if (seen_joints[node - data->nodes]) {
            error = "duplicate skin joint: " + path;
            return false;
        }
        seen_joints[node - data->nodes] = true;
        for (const cgltf_node* parent = node->parent; parent != nullptr; parent = parent->parent) {
            joint.parent = joint_index_for_node(skin, parent);
            if (joint.parent >= 0) {
                break;
            }
            Mat4 local{};
            cgltf_node_transform_local(parent, local.data());
            joint.parent_bridge =
                joint.parent_bridge ? multiply(local, *joint.parent_bridge) : local;
            bridge_nodes[parent - data->nodes] = true;
        }
        if (node->has_matrix) {
            joint.bind_matrix.emplace();
            cgltf_node_transform_local(node, joint.bind_matrix->data());
        }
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
        joint.inverse_bind = identity();
        if (inverse_bind != nullptr &&
            !cgltf_accessor_read_float(inverse_bind, i, joint.inverse_bind.data(), 16)) {
            error = "cannot read inverse-bind matrix: " + path;
            return false;
        }
        if (!std::ranges::all_of(joint.inverse_bind, [](float v) { return std::isfinite(v); }) ||
            joint.inverse_bind[3] != 0.0f || joint.inverse_bind[7] != 0.0f ||
            joint.inverse_bind[11] != 0.0f || joint.inverse_bind[15] != 1.0f) {
            error = "invalid inverse-bind matrix: " + path;
            return false;
        }
        parsed.joints.push_back(joint);
    }

    for (cgltf_size i = 0; i < data->nodes_count; ++i) {
        const cgltf_node& node = data->nodes[i];
        if (node.mesh == nullptr || node.skin != skin) {
            continue;
        }
        if (data->scene != nullptr) {
            const cgltf_node* root = &node;
            while (root->parent != nullptr) {
                root = root->parent;
            }
            if (std::find(data->scene->nodes, data->scene->nodes + data->scene->nodes_count,
                          root) == data->scene->nodes + data->scene->nodes_count) {
                continue;
            }
        }
        for (cgltf_size j = 0; j < node.mesh->primitives_count; ++j) {
            if (!append_skinned_primitive(node.mesh->primitives[j], parsed)) {
                error = "invalid or unsupported skinned primitive at node " + std::to_string(i) +
                        ": " + path;
                return false;
            }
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
            if (bridge_nodes[source.target_node - data->nodes]) {
                error = "animation of non-joint skeleton ancestors is unsupported: " + path;
                return false;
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
                                                       float time, ClipPlayback playback) {
    return compute_skin_matrices(model, clip, time, nullptr, nullptr, playback);
}

std::vector<std::array<float, 16>> sample_bone_world_matrices(const SkinnedModel& model, int clip,
                                                              float time, ClipPlayback playback) {
    std::vector<Mat4> world = compute_world_matrices(model, clip, time, nullptr, nullptr, playback);
    for (Mat4& m : world) {
        m = gltf_to_engine(m);
    }
    return world;
}

std::vector<bool> upper_body_mask(const SkinnedModel& model) {
    static constexpr std::string_view kPrefixes[] = {
        "spine_02", "spine_03", "neck",   "head", "clavicle", "upperarm", "lowerarm",
        "hand_",    "index",    "middle", "ring", "pinky",    "thumb"};
    std::vector<bool> mask(model.joints.size(), false);
    for (std::size_t j = 0; j < model.joints.size(); ++j) {
        for (const std::string_view prefix : kPrefixes) {
            mask[j] = mask[j] || model.joints[j].name.starts_with(prefix);
        }
    }
    return mask;
}

std::vector<std::array<float, 16>> sample_skin_palette_layered(const SkinnedModel& model, int clip,
                                                               float time, const ClipLayer& layer,
                                                               const BodyPose& body) {
    return compute_skin_matrices(model, clip, time, &layer, &body);
}

std::vector<std::array<float, 16>> sample_bone_world_matrices_layered(const SkinnedModel& model,
                                                                      int clip, float time,
                                                                      const ClipLayer& layer,
                                                                      const BodyPose& body) {
    std::vector<Mat4> world = compute_world_matrices(model, clip, time, &layer, &body);
    for (Mat4& m : world) {
        m = gltf_to_engine(m);
    }
    return world;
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

std::vector<std::array<float, 16>>
skin_palette_from_world(const SkinnedModel& model,
                        const std::vector<std::array<float, 16>>& world) {
    std::vector<std::array<float, 16>> palette(model.joints.size(), identity());
    for (std::size_t i = 0; i < model.joints.size() && i < world.size(); ++i) {
        Mat4 inverse_bind{};
        std::copy(model.joints[i].inverse_bind.begin(), model.joints[i].inverse_bind.end(),
                  inverse_bind.begin());
        palette[i] = multiply(world[i], gltf_to_engine(inverse_bind));
    }
    return palette;
}

} // namespace ose::maps
