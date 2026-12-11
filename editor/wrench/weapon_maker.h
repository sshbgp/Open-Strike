#pragma once

// Weapon Maker window.

#include "engine/weapons/weapon_def.h"

#include <string>

namespace ose::editor {

struct WeaponMakerContext {
    WeaponDef& weapon;
    bool& show_weapon_editor;
    std::string& status;
    const char* kWeaponPath;
};

void draw_weapon_maker(WeaponMakerContext& ctx);

} // namespace ose::editor
