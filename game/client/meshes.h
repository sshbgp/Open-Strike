#pragma once

// Conversions from loaded glTF data to renderer meshes.

#include "engine/console/console.h"
#include "engine/renderer/renderer.h"
#include "engine/weapons/combat.h"
#include "game/maps/map_geometry.h"
#include "game/maps/skinned_gltf.h"
#include "game/maps/viewmodel_animator.h"
#include "game/viewmodel/viewmodel_controller.h"

#include <glm/glm.hpp>
#include <imgui.h>

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace ose::client {

[[nodiscard]] std::string lower_copy(std::string_view text);
[[nodiscard]] int find_clip(const ose::maps::SkinnedModel& model, std::string_view name);
[[nodiscard]] ose::RenderMesh to_world_weapon_render_mesh(const ose::maps::GeometryMesh& geometry,
                                                          float target_length);
[[nodiscard]] ose::RenderMesh
to_viewmodel_weapon_render_mesh(const ose::maps::GeometryMesh& geometry, float target_length);
[[nodiscard]] ose::RenderMesh
to_authored_viewmodel_render_mesh(const ose::maps::GeometryMesh& geometry);
[[nodiscard]] glm::mat4 matrix_from_array(const std::array<float, 16>& values);
[[nodiscard]] std::array<float, 16> array_from_matrix(const glm::mat4& matrix);
[[nodiscard]] ose::RenderSkinnedModel to_render_skinned_model(const ose::maps::SkinnedModel& model);
[[nodiscard]] ose::RenderMesh to_render_mesh(const ose::maps::GeometryMesh& geometry);
// Animated viewmodel rig: vertices stay in bind space (winding flipped for the mirrored view
// basis); viewmodel_palette maps the animated pose into viewmodel space, like the static
// to_authored_viewmodel_render_mesh does for vertices.
[[nodiscard]] ose::RenderSkinnedModel
to_authored_viewmodel_skinned_model(const ose::maps::SkinnedModel& model,
                                    ose::viewmodel::Team team);
[[nodiscard]] std::vector<std::array<float, 16>>
viewmodel_palette(const ose::maps::SkinnedModel& model,
                  const ose::maps::ViewmodelAnimator& animator);
[[nodiscard]] ose::CombatTarget make_local_target();

} // namespace ose::client
