#include "game/viewmodel/sleeves.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace ose::viewmodel {
namespace {

constexpr Vec3 kCtSleeveColor{0.14f, 0.19f, 0.27f};
constexpr Vec3 kTSleeveColor{0.27f, 0.24f, 0.15f};

[[nodiscard]] bool is_sleeve_joint(std::string_view name) {
    return name.starts_with("clavicle_") || name.starts_with("upperarm_") ||
           name.starts_with("forearm_") || name.starts_with("lowerarm_");
}

} // namespace

void apply_sleeve_variant(maps::SkinnedModel& model, Team team) {
    const Vec3 color = team == Team::t ? kTSleeveColor : kCtSleeveColor;
    const auto selected_variant =
        team == Team::t ? maps::SkinVertex::TeamVariant::t : maps::SkinVertex::TeamVariant::ct;
    std::vector<std::uint32_t> visible_indices;
    visible_indices.reserve(model.indices.size());
    for (std::size_t i = 0; i + 2 < model.indices.size(); i += 3) {
        const std::array<std::uint32_t, 3> triangle{model.indices[i], model.indices[i + 1],
                                                    model.indices[i + 2]};
        const bool visible =
            std::all_of(triangle.begin(), triangle.end(), [&](std::uint32_t index) {
                if (index >= model.vertices.size()) {
                    return false;
                }
                const maps::SkinVertex::TeamVariant variant = model.vertices[index].team_variant;
                return variant == maps::SkinVertex::TeamVariant::shared ||
                       variant == selected_variant;
            });
        if (visible) {
            visible_indices.insert(visible_indices.end(), triangle.begin(), triangle.end());
        }
    }
    model.indices = std::move(visible_indices);

    for (maps::SkinVertex& vertex : model.vertices) {
        if (vertex.team_variant != maps::SkinVertex::TeamVariant::shared) {
            continue;
        }
        float sleeve_weight = 0.0f;
        for (std::size_t i = 0; i < vertex.joints.size(); ++i) {
            const std::uint32_t joint = vertex.joints[i];
            if (joint < model.joints.size() && vertex.weights[i] > 0.0f &&
                is_sleeve_joint(model.joints[joint].name)) {
                sleeve_weight += vertex.weights[i];
            }
        }
        sleeve_weight = std::clamp(sleeve_weight, 0.0f, 1.0f);
        if (sleeve_weight == 0.0f) {
            continue;
        }

        const Vec3 original = vertex.vertex.color;
        const float keep = 1.0f - sleeve_weight;
        vertex.vertex.color = {original.x * keep + color.x * sleeve_weight,
                               original.y * keep + color.y * sleeve_weight,
                               original.z * keep + color.z * sleeve_weight};
    }
}

} // namespace ose::viewmodel
