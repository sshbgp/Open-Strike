#pragma once

// .osweapon files (JSON, written by Wrench's Weapon Maker). The game loads every file in
// assets/weapons/ into the weapon catalog at startup.

#include "engine/weapons/weapon_def.h"

#include <string>

namespace ose {

[[nodiscard]] bool save_weapon(const std::string& path, const WeaponDef& weapon,
                               std::string& error);
[[nodiscard]] bool load_weapon(const std::string& path, WeaponDef& weapon, std::string& error);

} // namespace ose
