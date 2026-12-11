#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ose {

enum class HitGroup : std::size_t {
    head = 0,
    chest,
    stomach,
    legs,
    count,
};

[[nodiscard]] inline constexpr std::size_t hit_group_index(HitGroup group) {
    return static_cast<std::size_t>(group);
}

[[nodiscard]] inline constexpr const char* hit_group_name(HitGroup group) {
    switch (group) {
    case HitGroup::head:
        return "head";
    case HitGroup::chest:
        return "chest";
    case HitGroup::stomach:
        return "stomach";
    case HitGroup::legs:
        return "legs";
    case HitGroup::count:
        break;
    }
    return "?";
}

enum class WeaponCategory : uint8_t {
    melee = 0,
    pistol,
    smg,
    shotgun,
    heavy,
    rifle,
    sniper,
    equipment, // Zeus and anything else that is not a gun in the three weapon slots
    count,
};

// Inventory slot a weapon occupies. Values double as the 1/2/3 select keys.
enum class WeaponSlot : uint8_t {
    primary = 0,
    secondary = 1,
    melee = 2,
    equipment = 3, // key is slot5; slot4 stays the grenade
    count,
};

// Which side may buy a weapon. Values match game::Team (1 attackers, 2 defenders).
enum class WeaponTeam : uint8_t {
    both = 0,
    attackers = 1,
    defenders = 2,
};

[[nodiscard]] inline constexpr const char* weapon_category_name(WeaponCategory category) {
    switch (category) {
    case WeaponCategory::melee:
        return "Melee";
    case WeaponCategory::pistol:
        return "Pistols";
    case WeaponCategory::smg:
        return "SMGs";
    case WeaponCategory::shotgun:
        return "Shotguns";
    case WeaponCategory::heavy:
        return "Heavy";
    case WeaponCategory::rifle:
        return "Rifles";
    case WeaponCategory::sniper:
        return "Snipers";
    case WeaponCategory::equipment:
        return "Equipment";
    case WeaponCategory::count:
        break;
    }
    return "?";
}

struct RecoilSample {
    float yaw_degrees = 0.0f;
    float pitch_degrees = 0.0f;
};

// Data-driven weapon definition. Values are starting points and must be tuned
// against our own tests; they are not claims of the reference game equivalence.
// Placement used when a weapon file does not set one: pistols and knives close,
// long guns further right, forward and lower.
inline std::array<float, 3> default_viewmodel_origin(WeaponCategory category) {
    const bool close = category == WeaponCategory::pistol || category == WeaponCategory::melee ||
                       category == WeaponCategory::equipment;
    return close ? std::array<float, 3>{1.0f, 4.0f, -1.4f}
                 : std::array<float, 3>{3.5f, 8.0f, -2.0f};
}

struct WeaponDef {
    std::string id = "rifle";
    std::string name = "Rifle"; // display name
    std::string model;          // model asset stem (viewmodels/<model>.glb); empty = id
    WeaponCategory category = WeaponCategory::rifle;
    WeaponSlot slot = WeaponSlot::primary;
    WeaponTeam team = WeaponTeam::both;
    int price = 0;
    int kill_reward = 300;
    float move_speed = 250.0f; // max ground speed while held (units/s), applied by movement
    float zoom_fov = 0.0f;     // > 0 for scoped weapons
    bool melee = false;        // melee weapons never use ammo
    bool automatic = true;     // false = semi-auto: one shot per trigger press (pistols)
    // First-person placement at viewmodel_offset 0/0/0, Source-style units: +x right,
    // +y forward, +z up. Authored per weapon; default comes from the category.
    std::array<float, 3> viewmodel_origin{1.0f, 4.0f, -1.4f};
    int damage = 30;
    float rpm = 600.0f;
    int magazine = 30;
    int reserve = 90;
    float reload_seconds = 2.5f;
    float deploy_seconds = 1.0f; // after equipping, the weapon cannot fire for this long
    float range = 8192.0f;

    // 0 = no armour penetration, 1 = ignores most armour.
    float armor_penetration = 0.7f;

    std::array<float, static_cast<std::size_t>(HitGroup::count)> hit_multipliers{4.0f, 1.0f, 1.25f,
                                                                                 0.75f};

    float first_shot_spread = 0.2f; // degrees
    float spread_per_shot = 0.15f;  // degrees added per shot
    float max_spread = 2.5f;        // degrees
    float spread_recovery_per_second = 6.0f;
    float moving_inaccuracy = 2.0f;  // degrees at max speed
    float jumping_inaccuracy = 8.0f; // extra degrees while airborne
    float crouch_accuracy_multiplier = 0.75f;

    std::vector<RecoilSample> recoil_pattern;
    float recoil_recovery_per_second = 8.0f; // degrees per second

    int pellets = 1;
    float penetration_power = 1.0f;

    // Presentation metadata edited by Wrench. Gameplay does not depend on these.
    std::string viewmodel = "assets/models/weapons/rifle.glb";
    std::string skin_name = "Default";
    std::string skin_texture;
};

} // namespace ose
