#pragma once

#include "game/maps/map_geometry.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ose::maps {

struct SkinVertex {
    GeometryVertex vertex;
    std::array<std::uint32_t, 4> joints{};
    std::array<float, 4> weights{};
    enum class TeamVariant : std::uint8_t { shared, ct, t };
    TeamVariant team_variant = TeamVariant::shared;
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
    // Static glTF transforms between this joint and its nearest parent joint (or scene root).
    std::optional<std::array<float, 16>> parent_bridge;
    std::optional<std::array<float, 16>> bind_matrix;
};

struct SkinnedModel {
    struct WristGrip {
        int hand = -1;
        int target = -1;
        std::array<float, 16> hand_in_target{};
    };
    std::array<WristGrip, 2> grips{};
    std::vector<SkinVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<SkinJoint> joints;
    std::vector<AnimationClip> clips;

    [[nodiscard]] bool empty() const {
        return vertices.empty();
    }
};

void configure_viewmodel_grips(SkinnedModel& model);

// Loads a skinned glTF 2.0 mesh, skeleton and animation clips.
[[nodiscard]] bool load_skinned_gltf(const std::string& path, SkinnedModel& model,
                                     std::string& error);
[[nodiscard]] std::string canonical_skin_joint_name(std::string_view name);

enum class ClipPlayback { loop, clamp };

// Computes the final skinning matrices for a clip/time. Each matrix is
// column-major, matching glTF and the renderer's palette layout.
[[nodiscard]] std::vector<std::array<float, 16>>
sample_skin_palette(const SkinnedModel& model, int clip, float time,
                    ClipPlayback playback = ClipPlayback::loop);

// Raw animated joint world matrices (not multiplied by inverse bind). Use for
// attachment sockets and editor skeleton visualisation.
[[nodiscard]] std::vector<std::array<float, 16>>
sample_bone_world_matrices(const SkinnedModel& model, int clip, float time,
                           ClipPlayback playback = ClipPlayback::loop);

// A clip applied on top of the base clip for masked joints only (e.g. fire/reload on the upper
// body while the legs keep walking). Mixed per joint in local space, so the hierarchy stays intact.
struct ClipLayer {
    int clip = -1;
    float time = 0.0f;
    float weight = 0.0f; // 0 = base only, 1 = layer fully replaces masked joints
    const std::vector<bool>* mask = nullptr; // one entry per joint
};

// Procedural aim applied after sampling (mannequin bone names): pitch bends spine, arms (with the
// weapon) and neck to look up (+) or down (-).
struct BodyPose {
    float pitch_degrees = 0.0f;
    float twist_degrees = 0.0f; // spine turns toward the aim (+ = left) while the hips stay put
    float lean_degrees = 0.0f;  // whole upper body leans sideways (+ = left)
    // Foot planting: given a foot (ankle) position in model space (glTF, metres, +Y up), returns
    // the floor height there relative to the character's origin (model units). Empty = flat.
    std::function<float(const std::array<float, 3>&)> ground;
};

// Spine (from spine_02 up), clavicles, arms, hands and fingers: the bones a weapon action drives.
// Neck and head belong to the weapon pose (cheek weld, looking over the sights); fingers are
// included for characters that have them.
[[nodiscard]] std::vector<bool> upper_body_mask(const SkinnedModel& model);

[[nodiscard]] std::vector<std::array<float, 16>>
sample_skin_palette_layered(const SkinnedModel& model, int clip, float time, const ClipLayer& layer,
                            const BodyPose& body = {});
[[nodiscard]] std::vector<std::array<float, 16>>
sample_bone_world_matrices_layered(const SkinnedModel& model, int clip, float time,
                                   const ClipLayer& layer, const BodyPose& body = {});

// Stable named-bone lookup. Returns -1 when the name is absent.
[[nodiscard]] int find_joint(const SkinnedModel& model, std::string_view name);
// Skin palette from joint world matrices in engine model space (as returned by
// sample_bone_world_matrices*), e.g. a ragdoll's pose.
[[nodiscard]] std::vector<std::array<float, 16>>
skin_palette_from_world(const SkinnedModel& model, const std::vector<std::array<float, 16>>& world);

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
