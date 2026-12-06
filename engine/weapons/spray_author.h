#pragma once

// Original per-gun spray shapes. Each point is where shot N sits relative to the first
// shot; the returned samples are the per-shot kicks Weapon plays. These are not taken
// from another game's spray tables.

#include "engine/weapons/weapon_def.h"

#include <cmath>
#include <string_view>
#include <vector>

namespace ose {

enum class SprayKind : int { rifle, smg, pistol, heavy, shotgun, bolt, autosniper, lmg };

struct SprayRecipe {
    const char* id;
    SprayKind kind;
    float pitch; // degrees of climb by the last shot
    float yaw;   // degrees of horizontal travel
    float lean;  // -1 pulls the sweep left, +1 pulls it right
};

// pitch is the climb by the last round. yaw is how far the pattern travels sideways.
inline constexpr SprayRecipe kSprayRecipes[] = {
    {"ak47", SprayKind::rifle, 9.2f, 3.1f, 1.0f},
    {"galil", SprayKind::rifle, 8.0f, 2.6f, -1.0f},
    {"famas", SprayKind::rifle, 6.4f, 1.5f, 1.0f},
    {"m4a1s", SprayKind::rifle, 6.6f, 1.7f, -1.0f},
    {"aug", SprayKind::rifle, 5.4f, 0.7f, 1.0f},
    {"sg553", SprayKind::rifle, 5.8f, 1.0f, -1.0f},
    {"smg", SprayKind::smg, 4.2f, 1.5f, 0.15f},
    {"mac10", SprayKind::smg, 5.6f, 2.7f, 0.45f},
    {"mp7", SprayKind::smg, 3.3f, 1.0f, 0.0f},
    {"mp5sd", SprayKind::smg, 3.7f, 1.3f, 0.25f},
    {"ump45", SprayKind::smg, 5.0f, 1.15f, -0.35f},
    {"p90", SprayKind::smg, 3.5f, 1.7f, 0.2f},
    {"bizon", SprayKind::smg, 2.8f, 1.2f, -0.2f},
    {"p2000", SprayKind::pistol, 4.1f, 0.35f, 1.0f},
    {"p250", SprayKind::pistol, 4.7f, 0.55f, -1.0f},
    {"fiveseven", SprayKind::pistol, 3.5f, 0.25f, 1.0f},
    {"tec9", SprayKind::pistol, 5.4f, 1.3f, -1.0f},
    {"cz75", SprayKind::pistol, 6.1f, 1.05f, 1.0f},
    {"dual_berettas", SprayKind::smg, 4.0f, 1.7f, 0.7f},
    {"deagle", SprayKind::heavy, 14.0f, 0.7f, 1.0f},
    {"r8", SprayKind::heavy, 16.0f, 0.35f, -1.0f},
    {"xm1014", SprayKind::shotgun, 8.0f, 0.55f, 1.0f},
    {"mag7", SprayKind::shotgun, 12.0f, 0.85f, -1.0f},
    {"sawedoff", SprayKind::shotgun, 15.0f, 1.3f, 1.0f},
    {"ssg08", SprayKind::bolt, 7.0f, 0.25f, 1.0f},
    {"g3sg1", SprayKind::autosniper, 4.4f, 0.65f, -1.0f},
    {"scar20", SprayKind::autosniper, 4.0f, 0.5f, 1.0f},
    {"lmg", SprayKind::lmg, 7.4f, 2.1f, 0.2f},
    {"negev", SprayKind::lmg, 8.6f, 2.9f, 1.0f},
};

[[nodiscard]] inline const SprayRecipe* find_spray_recipe(std::string_view id) {
    for (const SprayRecipe& recipe : kSprayRecipes) {
        if (id == recipe.id) {
            return &recipe;
        }
    }
    return nullptr;
}

[[nodiscard]] inline std::vector<RecoilSample> authored_spray_deltas(std::string_view id,
                                                                     int count) {
    std::vector<RecoilSample> pattern;
    if (count < 1) {
        return pattern;
    }
    const SprayRecipe* found = find_spray_recipe(id);
    SprayRecipe recipe{"", SprayKind::rifle, 5.0f, 0.8f, 1.0f};
    if (found != nullptr) {
        recipe = *found;
    } else {
        unsigned hash = 2166136261u;
        for (const char ch : id) {
            hash = (hash ^ static_cast<unsigned char>(ch)) * 16777619u;
        }
        recipe.lean = (hash & 1u) != 0u ? 1.0f : -1.0f;
    }

    const auto aim = [&](int index) {
        if (index <= 0 || count <= 1) {
            return std::pair<float, float>{0.0f, 0.0f};
        }
        const float t = static_cast<float>(index) / static_cast<float>(count - 1);
        float pitch = 0.0f;
        float yaw = 0.0f;
        switch (recipe.kind) {
        case SprayKind::rifle:
        case SprayKind::autosniper: {
            const float remain = 1.0f - t;
            pitch = recipe.pitch * (1.0f - remain * remain);
            if (t < 0.28f) {
                yaw = recipe.lean * recipe.yaw * (t / 0.28f) * 0.15f;
            } else if (t < 0.62f) {
                const float u = (t - 0.28f) / 0.34f;
                yaw = recipe.lean * recipe.yaw * (0.15f + 0.85f * u);
            } else {
                const float u = (t - 0.62f) / 0.38f;
                yaw = recipe.lean * recipe.yaw * (1.0f - 1.6f * u);
            }
            break;
        }
        case SprayKind::smg:
            pitch = recipe.pitch * std::sqrt(t);
            yaw = recipe.yaw * std::sin((t * 2.5f + recipe.lean) * 3.14159265f);
            break;
        case SprayKind::pistol:
            pitch = recipe.pitch * (1.0f - std::exp(-3.0f * t));
            yaw = recipe.lean * recipe.yaw * t;
            break;
        case SprayKind::heavy:
        case SprayKind::shotgun:
        case SprayKind::bolt:
            pitch = recipe.pitch * t;
            yaw = (index % 2 == 0 ? recipe.yaw : -recipe.yaw) * 0.5f * recipe.lean;
            break;
        case SprayKind::lmg: {
            pitch = recipe.pitch * t;
            const float envelope =
                t < 0.25f ? (t / 0.25f) : std::exp(-(t - 0.25f) * 3.0f);
            yaw = recipe.yaw * envelope * std::sin((t * 6.0f + recipe.lean) * 3.14159265f);
            break;
        }
        }
        return std::pair<float, float>{yaw, pitch};
    };

    pattern.reserve(static_cast<std::size_t>(count));
    auto previous = aim(0);
    for (int i = 0; i < count; ++i) {
        const auto point = aim(i);
        pattern.push_back({point.first - previous.first, point.second - previous.second});
        previous = point;
    }
    return pattern;
}

} // namespace ose
