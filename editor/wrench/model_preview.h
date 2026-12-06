#pragma once

// Model inspector data for Wrench: loads any GLB (static or skinned) as a skinned model so one
// path previews both, and computes preview palettes for the renderer's viewmodel pass (which
// Wrench does not otherwise use). Same loaders and skinning as the game, so the preview matches.

#include "game/maps/skinned_gltf.h"

#include <array>
#include <string>
#include <vector>

namespace ose::editor {

struct ModelPreview {
    std::string path;
    maps::SkinnedModel model; // static models get one identity joint
    bool skinned = false;
    std::size_t triangles = 0;
    std::array<float, 3> bounds_min{};
    std::array<float, 3> bounds_max{};
    std::vector<std::string> materials; // texture layers used, e.g. "rifle_metal"
};

[[nodiscard]] bool load_model_preview(const std::string& path, ModelPreview& preview, std::string& error);

// Skin palette for `clip` at `time` (clip < 0 = bind pose), mapped into viewmodel space: model
// centred `distance` metres in front of the camera, scaled to unit radius, orbited by yaw/pitch.
[[nodiscard]] std::vector<std::array<float, 16>> model_preview_palette(const ModelPreview& preview, int clip,
                                                                      float time, float yaw_degrees,
                                                                      float pitch_degrees, float distance = 3.0f);

} // namespace ose::editor
