#include "game/maps/player_model.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace ose::maps {
namespace {

using Mat4 = std::array<float, 16>;

enum Joint : std::size_t {
    root = 0,
    pelvis,
    chest,
    head,
    arm_left,
    arm_right,
    leg_left,
    leg_right,
    hand_left,
    hand_right,
    weapon_socket,
    back_socket,
    joint_count,
};

[[nodiscard]] Mat4 identity_matrix() {
    return {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
}

[[nodiscard]] std::array<float, 4> quat_axis_angle(const Vec3& axis, float degrees) {
    const Vec3 unit = normalized(axis);
    const float radians = degrees * (kPi / 180.0f);
    const float half = radians * 0.5f;
    const float s = std::sin(half);
    return {unit.x * s, unit.y * s, unit.z * s, std::cos(half)};
}

void add_box(SkinnedModel& model, std::size_t joint, const Vec3& center, const Vec3& half,
             const Vec3& color) {
    const Vec3 min = center - half;
    const Vec3 max = center + half;
    const auto vertex = [&](const Vec3& position, const Vec3& normal) {
        SkinVertex out;
        out.vertex.position = position;
        out.vertex.normal = normal;
        out.vertex.color = color;
        out.joints = {static_cast<std::uint32_t>(joint), 0, 0, 0};
        out.weights = {1.0f, 0.0f, 0.0f, 0.0f};
        return out;
    };
    const auto face = [&](const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d,
                          const Vec3& normal) {
        const std::uint32_t base = static_cast<std::uint32_t>(model.vertices.size());
        model.vertices.push_back(vertex(a, normal));
        model.vertices.push_back(vertex(b, normal));
        model.vertices.push_back(vertex(c, normal));
        model.vertices.push_back(vertex(d, normal));
        model.indices.insert(model.indices.end(),
                             {base, base + 1, base + 2, base, base + 2, base + 3});
    };

    face({min.x, min.y, max.z}, {max.x, min.y, max.z}, {max.x, max.y, max.z}, {min.x, max.y, max.z},
         {0.0f, 0.0f, 1.0f});
    face({min.x, min.y, min.z}, {min.x, max.y, min.z}, {max.x, max.y, min.z}, {max.x, min.y, min.z},
         {0.0f, 0.0f, -1.0f});
    face({max.x, min.y, min.z}, {max.x, max.y, min.z}, {max.x, max.y, max.z}, {max.x, min.y, max.z},
         {0.0f, 1.0f, 0.0f});
    face({min.x, min.y, min.z}, {min.x, min.y, max.z}, {min.x, max.y, max.z}, {min.x, max.y, min.z},
         {-1.0f, 0.0f, 0.0f});
    face({min.x, max.y, min.z}, {min.x, max.y, max.z}, {max.x, max.y, max.z}, {max.x, max.y, min.z},
         {0.0f, 1.0f, 0.0f});
    face({min.x, min.y, min.z}, {max.x, min.y, min.z}, {max.x, min.y, max.z}, {min.x, min.y, max.z},
         {0.0f, -1.0f, 0.0f});
}

void add_rotation_channel(AnimationClip& clip, std::size_t joint, const Vec3& axis,
                          const std::vector<float>& times, const std::vector<float>& angles) {
    AnimationChannel channel;
    channel.joint = static_cast<int>(joint);
    channel.path = AnimationPath::rotation;
    channel.times = times;
    for (const float angle : angles) {
        channel.values.push_back(quat_axis_angle(axis, angle));
    }
    for (const float time : times) {
        clip.duration = std::max(clip.duration, time);
    }
    clip.channels.push_back(std::move(channel));
}

void add_joint(SkinnedModel& model, std::size_t index, const char* name, int parent,
               const Vec3& local) {
    SkinJoint joint;
    joint.name = name;
    joint.parent = parent;
    joint.bind_translation = {local.x, local.y, local.z};
    joint.inverse_bind = identity_matrix();
    model.joints[index] = joint;
}

} // namespace

SkinnedModel make_blockout_player_model() {
    SkinnedModel model;
    model.joints.resize(joint_count);
    add_joint(model, root, "root", -1, {0.0f, 0.0f, 0.0f});
    add_joint(model, pelvis, "pelvis", static_cast<int>(root), {0.0f, 0.0f, 34.0f});
    add_joint(model, chest, "spine", static_cast<int>(pelvis), {0.0f, 0.0f, 11.0f});
    add_joint(model, head, "head", static_cast<int>(chest), {0.0f, 0.0f, 13.0f});
    add_joint(model, arm_left, "arm_left", static_cast<int>(chest), {0.0f, -14.0f, 0.0f});
    add_joint(model, arm_right, "arm_right", static_cast<int>(chest), {0.0f, 14.0f, 0.0f});
    add_joint(model, leg_left, "leg_left", static_cast<int>(pelvis), {0.0f, -6.0f, -1.0f});
    add_joint(model, leg_right, "leg_right", static_cast<int>(pelvis), {0.0f, 6.0f, -1.0f});
    add_joint(model, hand_left, "hand_left", static_cast<int>(arm_left), {0.0f, 0.0f, -26.0f});
    add_joint(model, hand_right, "hand_right", static_cast<int>(arm_right), {0.0f, 0.0f, -26.0f});
    add_joint(model, weapon_socket, "weapon_socket", static_cast<int>(hand_right),
              {0.0f, 0.0f, 0.0f});
    add_joint(model, back_socket, "back_socket", static_cast<int>(chest), {0.0f, 7.0f, 5.0f});

    const Vec3 suit{0.68f, 0.70f, 0.74f};
    const Vec3 dark{0.44f, 0.46f, 0.50f};
    const Vec3 skin{0.78f, 0.65f, 0.52f};
    add_box(model, pelvis, {0.0f, 0.0f, 0.0f}, {10.0f, 6.0f, 6.0f}, dark);
    add_box(model, chest, {0.0f, 0.0f, 4.0f}, {11.0f, 6.0f, 8.0f}, suit);
    add_box(model, head, {0.0f, 0.0f, 7.0f}, {5.5f, 5.5f, 5.5f}, skin);
    add_box(model, arm_left, {0.0f, 0.0f, -13.0f}, {4.0f, 4.0f, 13.0f}, suit);
    add_box(model, arm_right, {0.0f, 0.0f, -13.0f}, {4.0f, 4.0f, 13.0f}, suit);
    add_box(model, leg_left, {0.0f, 0.0f, -16.0f}, {4.5f, 4.5f, 16.0f}, dark);
    add_box(model, leg_right, {0.0f, 0.0f, -16.0f}, {4.5f, 4.5f, 16.0f}, dark);

    AnimationClip idle;
    idle.name = "idle";
    add_rotation_channel(idle, arm_left, {0.0f, 1.0f, 0.0f}, {0.0f, 1.3f, 2.6f},
                         {0.0f, 3.0f, 0.0f});
    add_rotation_channel(idle, arm_right, {0.0f, 1.0f, 0.0f}, {0.0f, 1.3f, 2.6f},
                         {0.0f, -3.0f, 0.0f});
    add_rotation_channel(idle, chest, {0.0f, 1.0f, 0.0f}, {0.0f, 1.3f, 2.6f}, {0.0f, 1.0f, 0.0f});
    model.clips.push_back(std::move(idle));

    AnimationClip run;
    run.name = "run";
    add_rotation_channel(run, arm_left, {0.0f, 1.0f, 0.0f}, {0.0f, 0.17f, 0.35f, 0.52f, 0.7f},
                         {0.0f, -24.0f, 0.0f, 24.0f, 0.0f});
    add_rotation_channel(run, arm_right, {0.0f, 1.0f, 0.0f}, {0.0f, 0.17f, 0.35f, 0.52f, 0.7f},
                         {0.0f, 24.0f, 0.0f, -24.0f, 0.0f});
    add_rotation_channel(run, leg_left, {0.0f, 1.0f, 0.0f}, {0.0f, 0.17f, 0.35f, 0.52f, 0.7f},
                         {0.0f, 30.0f, 0.0f, -30.0f, 0.0f});
    add_rotation_channel(run, leg_right, {0.0f, 1.0f, 0.0f}, {0.0f, 0.17f, 0.35f, 0.52f, 0.7f},
                         {0.0f, -30.0f, 0.0f, 30.0f, 0.0f});
    add_rotation_channel(run, chest, {0.0f, 1.0f, 0.0f}, {0.0f, 0.35f, 0.7f}, {0.0f, 4.0f, 0.0f});
    model.clips.push_back(std::move(run));

    return model;
}

} // namespace ose::maps
