#pragma once

#include "game/maps/map_geometry.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ose::maps {

struct SkinVertex {
    GeometryVertex vertex;
    std::array<std::uint32_t, 4> joints{};
    std::array<float, 4> weights{};
};

enum class AnimationPath {
    translation,
    rotation,
    scale,
};

struct AnimationChannel {
    int joint = -1;
    AnimationPath path = AnimationPath::translation;
    std::vector<float> times;
    std::vector<std::array<float, 4>> values;
};

struct AnimationClip {
    std::string name;
    float duration = 0.0f;
    std::vector<AnimationChannel> channels;
};

struct SkinJoint {
    std::string name;
    int parent = -1;
    std::array<float, 3> bind_translation{};
    std::array<float, 4> bind_rotation{0.0f, 0.0f, 0.0f, 1.0f};
    std::array<float, 3> bind_scale{1.0f, 1.0f, 1.0f};
    std::array<float, 16> inverse_bind{};
};

struct SkinnedModel {
    std::vector<SkinVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<SkinJoint> joints;
    std::vector<AnimationClip> clips;

    [[nodiscard]] bool empty() const {
        return vertices.empty();
    }
};

// Loads a skinned glTF 2.0 mesh, skeleton and animation clips.
[[nodiscard]] bool load_skinned_gltf(const std::string& path, SkinnedModel& model,
                                     std::string& error);

// Computes the final skinning matrices for a clip/time. Each matrix is
// column-major, matching glTF and the renderer's palette layout.
[[nodiscard]] std::vector<std::array<float, 16>> sample_skin_palette(const SkinnedModel& model,
                                                                     int clip, float time);

// Raw animated joint world matrices (not multiplied by inverse bind). Use for
// attachment sockets and editor skeleton visualisation.
[[nodiscard]] std::vector<std::array<float, 16>>
sample_bone_world_matrices(const SkinnedModel& model, int clip, float time);

// Stable named-bone lookup. Returns -1 when the name is absent.
[[nodiscard]] int find_joint(const SkinnedModel& model, std::string_view name);

// Linear matrix blend used to crossfade two sampled palettes.
[[nodiscard]] std::vector<std::array<float, 16>>
blend_skin_palettes(const std::vector<std::array<float, 16>>& a,
                    const std::vector<std::array<float, 16>>& b, float blend);

// CPU-skins the model at `time` into a standard geometry mesh. `clip` < 0
// produces the bind pose.
void sample_skinned_model(const SkinnedModel& model, int clip, float time, GeometryMesh& out);

// Crossfades between two clips of the same model. `blend` 0 = clip A, 1 = clip B.
void sample_skinned_model_blend(const SkinnedModel& model, int clip_a, float time_a, int clip_b,
                                float time_b, float blend, GeometryMesh& out);

} // namespace ose::maps
