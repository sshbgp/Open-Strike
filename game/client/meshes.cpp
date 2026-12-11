#include "game/client/meshes.h"
#include "game/viewmodel/sleeves.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

namespace ose::client {

[[nodiscard]] std::string lower_copy(std::string_view text) {
    std::string value{text};
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

[[nodiscard]] int find_clip(const ose::maps::SkinnedModel& model, std::string_view name) {
    const std::string key = lower_copy(name);
    for (std::size_t i = 0; i < model.clips.size(); ++i) {
        if (lower_copy(model.clips[i].name) == key) {
            return static_cast<int>(i);
        }
    }
    for (std::size_t i = 0; i < model.clips.size(); ++i) {
        const std::string clip = lower_copy(model.clips[i].name);
        const bool matches = (key == "idle" && clip.find("idle") != std::string::npos) ||
                             (key == "walk" && clip.find("walk") != std::string::npos) ||
                             (key == "fire" && (clip.find("shot") != std::string::npos ||
                                                clip.find("fire") != std::string::npos)) ||
                             (key == "reload" && clip.find("reload") != std::string::npos);
        if (matches) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

[[nodiscard]] ose::RenderMesh to_world_weapon_render_mesh(const ose::maps::GeometryMesh& geometry,
                                                          float target_length) {
    ose::RenderMesh mesh;
    if (geometry.vertices.empty()) {
        return mesh;
    }
    ose::Vec3 min = geometry.vertices.front().position;
    ose::Vec3 max = min;
    for (const ose::maps::GeometryVertex& vertex : geometry.vertices) {
        min = {std::min(min.x, vertex.position.x), std::min(min.y, vertex.position.y),
               std::min(min.z, vertex.position.z)};
        max = {std::max(max.x, vertex.position.x), std::max(max.y, vertex.position.y),
               std::max(max.z, vertex.position.z)};
    }
    const ose::Vec3 extent = max - min;
    const float longest = std::max({extent.x, extent.y, extent.z, 0.001f});
    const float scale = target_length / longest;
    mesh.vertices.reserve(geometry.vertices.size());
    for (const ose::maps::GeometryVertex& vertex : geometry.vertices) {
        // Keep the authored origin (the grip) so the weapon sits in the hand socket.
        mesh.vertices.push_back({vertex.position * scale, vertex.normal, vertex.color, vertex.u,
                                 vertex.v, vertex.material});
    }
    mesh.indices = geometry.indices;
    return mesh;
}

[[nodiscard]] ose::RenderMesh
to_viewmodel_weapon_render_mesh(const ose::maps::GeometryMesh& geometry, float target_length) {
    ose::RenderMesh mesh;
    if (geometry.vertices.empty()) {
        return mesh;
    }
    ose::Vec3 min = geometry.vertices.front().position;
    ose::Vec3 max = min;
    for (const ose::maps::GeometryVertex& vertex : geometry.vertices) {
        min = {std::min(min.x, vertex.position.x), std::min(min.y, vertex.position.y),
               std::min(min.z, vertex.position.z)};
        max = {std::max(max.x, vertex.position.x), std::max(max.y, vertex.position.y),
               std::max(max.z, vertex.position.z)};
    }
    const ose::Vec3 extent = max - min;
    const float longest = std::max({extent.x, extent.y, extent.z, 0.001f});
    const float scale = target_length / longest;
    const ose::Vec3 center = (min + max) * 0.5f;
    mesh.vertices.reserve(geometry.vertices.size());
    for (const ose::maps::GeometryVertex& vertex : geometry.vertices) {
        const ose::Vec3 local = vertex.position - center;
        // glTF weapon assets point along +X with +Z up. The viewmodel camera
        // looks down -Z with +Y up. Rotate the asset basis into view space.
        const ose::Vec3 position{local.y * scale, local.z * scale, local.x * scale};
        const ose::Vec3 normal{vertex.normal.y, vertex.normal.z, vertex.normal.x};
        mesh.vertices.push_back(
            {position, normal, vertex.color, vertex.u, vertex.v, vertex.material});
    }
    mesh.indices = geometry.indices;
    return mesh;
}

// Authored viewmodels are exported from Blender with the eye at the origin looking down +Y
// (Z up), in metres. Remap to viewmodel camera space and engine inches.
[[nodiscard]] ose::RenderMesh
to_authored_viewmodel_render_mesh(const ose::maps::GeometryMesh& geometry) {
    constexpr float kMetresToInches = 39.37f;
    ose::RenderMesh mesh;
    mesh.vertices.reserve(geometry.vertices.size());
    for (const ose::maps::GeometryVertex& vertex : geometry.vertices) {
        // Loader output is Z-up (right, forward, up); view space is (right, up, -forward).
        const Vec3 p = vertex.position;
        const Vec3 n = vertex.normal;
        // Blender +X is screen-right (a proper rotation: winding unchanged).
        mesh.vertices.push_back({Vec3{p.x, p.z, -p.y} * kMetresToInches, Vec3{n.x, n.z, -n.y},
                                 vertex.color, vertex.u, vertex.v, vertex.material});
    }
    mesh.indices = geometry.indices;
    return mesh;
}

[[nodiscard]] glm::mat4 matrix_from_array(const std::array<float, 16>& values) {
    glm::mat4 result{1.0f};
    for (std::size_t column = 0; column < 4; ++column) {
        for (std::size_t row = 0; row < 4; ++row) {
            result[column][row] = values[column * 4 + row];
        }
    }
    return result;
}

[[nodiscard]] std::array<float, 16> array_from_matrix(const glm::mat4& matrix) {
    std::array<float, 16> result{};
    for (std::size_t column = 0; column < 4; ++column) {
        for (std::size_t row = 0; row < 4; ++row) {
            result[column * 4 + row] = matrix[column][row];
        }
    }
    return result;
}

[[nodiscard]] ose::RenderSkinnedModel
to_render_skinned_model(const ose::maps::SkinnedModel& model) {
    ose::RenderSkinnedModel mesh;
    mesh.vertices.reserve(model.vertices.size());
    for (const ose::maps::SkinVertex& source : model.vertices) {
        ose::RenderSkinnedVertex vertex;
        vertex.position = source.vertex.position;
        vertex.normal = source.vertex.normal;
        vertex.color = source.vertex.color;
        vertex.u = source.vertex.u;
        vertex.v = source.vertex.v;
        vertex.material = source.vertex.material;
        vertex.joints = source.joints;
        vertex.weights = source.weights;
        mesh.vertices.push_back(vertex);
    }
    mesh.indices = model.indices;
    return mesh;
}

[[nodiscard]] ose::RenderMesh to_render_mesh(const ose::maps::GeometryMesh& geometry) {
    ose::RenderMesh mesh;
    mesh.vertices.reserve(geometry.vertices.size());
    for (const ose::maps::GeometryVertex& vertex : geometry.vertices) {
        mesh.vertices.push_back({vertex.position, vertex.normal, vertex.color, vertex.u, vertex.v,
                                 vertex.material, vertex.lightmap_u, vertex.lightmap_v});
    }
    mesh.indices = geometry.indices;
    return mesh;
}

[[nodiscard]] ose::CombatTarget make_local_target() {
    using namespace ose;
    CombatTarget target;
    target.id = 1;
    target.health = 10000.0f; // local test target for repeated shots
    target.alive = true;

    target.hitboxes.boxes[hit_group_index(HitGroup::head)] =
        Aabb{{200.0f, -8.0f, 56.0f}, {216.0f, 8.0f, 72.0f}};
    target.hitboxes.boxes[hit_group_index(HitGroup::chest)] =
        Aabb{{200.0f, -10.0f, 36.0f}, {216.0f, 10.0f, 56.0f}};
    target.hitboxes.boxes[hit_group_index(HitGroup::stomach)] =
        Aabb{{200.0f, -10.0f, 16.0f}, {216.0f, 10.0f, 36.0f}};
    target.hitboxes.boxes[hit_group_index(HitGroup::legs)] =
        Aabb{{200.0f, -10.0f, 0.0f}, {216.0f, 10.0f, 16.0f}};
    return target;
}

ose::RenderSkinnedModel to_authored_viewmodel_skinned_model(const ose::maps::SkinnedModel& model,
                                                            ose::viewmodel::Team team) {
    ose::maps::SkinnedModel team_model = model;
    ose::viewmodel::apply_sleeve_variant(team_model, team);
    return to_render_skinned_model(team_model); // first-person mapping keeps winding
}

std::vector<std::array<float, 16>> viewmodel_palette(const ose::maps::SkinnedModel& model,
                                                     const ose::maps::ViewmodelAnimator& animator) {
    std::vector<std::array<float, 16>> palette = ose::maps::sample_skin_palette(
        model, animator.clip(), animator.time(), ose::maps::ClipPlayback::clamp);
    if (animator.blend() < 1.0f && animator.previous_clip() >= 0) {
        palette = ose::maps::blend_skin_palettes(
            ose::maps::sample_skin_palette(model, animator.previous_clip(),
                                           animator.previous_time(), animator.previous_playback()),
            palette, animator.blend());
    }
    ose::maps::to_first_person_view(palette); // same mapping as to_authored_viewmodel_render_mesh
    return palette;
}

} // namespace ose::client
