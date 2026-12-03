#pragma once

#include "engine/weapons/weapon_def.h"

namespace ose {

// Prototype weapon definitions used by the client/lab until the data-driven asset
// pipeline exists. Values are starting points for tuning, not CS-equivalent claims.
[[nodiscard]] inline WeaponDef make_default_rifle() {
    WeaponDef def;
    def.id = "ar_default";
    def.damage = 30;
    def.rpm = 600.0f;
    def.magazine = 30;
    def.reserve = 90;
    def.reload_seconds = 2.5f;
    def.range = 8192.0f;
    def.armor_penetration = 0.7f;
    def.first_shot_spread = 0.2f;
    def.spread_per_shot = 0.12f;
    def.max_spread = 2.5f;
    def.spread_recovery_per_second = 0.5f;
    def.moving_inaccuracy = 2.0f;
    def.jumping_inaccuracy = 8.0f;
    def.crouch_accuracy_multiplier = 0.75f;
    def.recoil_recovery_per_second = 8.0f;
    def.penetration_power = 1.0f;

    def.recoil_pattern.reserve(30);
    for (int i = 0; i < 30; ++i) {
        const float pitch = 0.08f + 0.055f * static_cast<float>(i);
        const float yaw = ((i % 2 == 0) ? 1.0f : -1.0f) * 0.02f * static_cast<float>(i % 5);
        def.recoil_pattern.push_back({yaw, pitch});
    }
    return def;
}

[[nodiscard]] inline WeaponDef make_default_pistol() {
    WeaponDef def;
    def.id = "pistol_default";
    def.damage = 35;
    def.rpm = 400.0f;
    def.magazine = 20;
    def.reserve = 60;
    def.reload_seconds = 2.0f;
    def.range = 4096.0f;
    def.armor_penetration = 0.5f;
    def.first_shot_spread = 0.15f;
    def.spread_per_shot = 0.25f;
    def.max_spread = 2.0f;
    def.spread_recovery_per_second = 8.0f;
    def.moving_inaccuracy = 2.5f;
    def.jumping_inaccuracy = 9.0f;
    def.crouch_accuracy_multiplier = 0.8f;
    def.recoil_recovery_per_second = 12.0f;
    def.penetration_power = 0.5f;
    def.recoil_pattern = {{0.0f, 0.6f}, {0.05f, 0.8f}, {-0.05f, 0.9f}};
    return def;
}

} // namespace ose
