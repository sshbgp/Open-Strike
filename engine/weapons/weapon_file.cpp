#include "engine/weapons/weapon_file.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

namespace ose {

using json = nlohmann::json;

bool save_weapon(const std::string& path, const WeaponDef& weapon, std::string& error) {
    try {
        json root;
        root["format"] = "openstrike-weapon";
        root["version"] = 1;
        root["id"] = weapon.id;
        root["name"] = weapon.name;
        root["category"] = static_cast<int>(weapon.category);
        root["slot"] = static_cast<int>(weapon.slot);
        root["team"] = static_cast<int>(weapon.team);
        root["price"] = weapon.price;
        root["kill_reward"] = weapon.kill_reward;
        root["move_speed"] = weapon.move_speed;
        root["zoom_fov"] = weapon.zoom_fov;
        root["melee"] = weapon.melee;
        root["viewmodel_origin"] = weapon.viewmodel_origin;
        root["damage"] = weapon.damage;
        root["rpm"] = weapon.rpm;
        root["magazine"] = weapon.magazine;
        root["reserve"] = weapon.reserve;
        root["reload_seconds"] = weapon.reload_seconds;
        root["deploy_seconds"] = weapon.deploy_seconds;
        root["range"] = weapon.range;
        root["armor_penetration"] = weapon.armor_penetration;
        root["first_shot_spread"] = weapon.first_shot_spread;
        root["spread_per_shot"] = weapon.spread_per_shot;
        root["max_spread"] = weapon.max_spread;
        root["spread_recovery_per_second"] = weapon.spread_recovery_per_second;
        root["moving_inaccuracy"] = weapon.moving_inaccuracy;
        root["jumping_inaccuracy"] = weapon.jumping_inaccuracy;
        root["crouch_accuracy_multiplier"] = weapon.crouch_accuracy_multiplier;
        root["recoil_recovery_per_second"] = weapon.recoil_recovery_per_second;
        root["penetration_power"] = weapon.penetration_power;
        root["pellets"] = weapon.pellets;
        root["viewmodel"] = weapon.viewmodel;
        root["skin_name"] = weapon.skin_name;
        root["skin_texture"] = weapon.skin_texture;
        root["hit_multipliers"] = json::array();
        for (const float multiplier : weapon.hit_multipliers) {
            root["hit_multipliers"].push_back(multiplier);
        }
        root["recoil_pattern"] = json::array();
        for (const RecoilSample& sample : weapon.recoil_pattern) {
            root["recoil_pattern"].push_back(
                {{"yaw", sample.yaw_degrees}, {"pitch", sample.pitch_degrees}});
        }

        std::error_code dir_error;
        const std::filesystem::path parent = std::filesystem::path{path}.parent_path();
        if (!parent.empty()) {
            std::filesystem::create_directories(parent, dir_error);
        }
        std::ofstream out{path, std::ios::binary | std::ios::trunc};
        if (!out) {
            error = "cannot open weapon for writing: " + path;
            return false;
        }
        out << root.dump(2) << '\n';
        return true;
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

bool load_weapon(const std::string& path, WeaponDef& weapon, std::string& error) {
    try {
        std::ifstream in{path, std::ios::binary};
        if (!in) {
            error = "cannot open weapon for reading: " + path;
            return false;
        }
        json root;
        in >> root;
        if (root.value("format", "") != "openstrike-weapon") {
            error = "not an Open-Strike Wrench weapon";
            return false;
        }
        if (root.value("version", 0) != 1) {
            error = "unsupported Wrench weapon version";
            return false;
        }

        WeaponDef parsed;
        parsed.id = root.value("id", "custom_weapon");
        parsed.name = root.value("name", parsed.id);
        // Enum fields are range-checked: files are user content.
        const int category = root.value("category", static_cast<int>(parsed.category));
        if (category >= 0 && category < static_cast<int>(WeaponCategory::count)) {
            parsed.category = static_cast<WeaponCategory>(category);
        }
        // Fire mode follows class. A file may override it (the CZ75-Auto is the automatic pistol).
        parsed.automatic = parsed.category != WeaponCategory::pistol &&
                           parsed.category != WeaponCategory::equipment;
        if (const auto fire = root.find("automatic"); fire != root.end() && fire->is_boolean()) {
            parsed.automatic = fire->get<bool>();
        }
        parsed.viewmodel_origin = default_viewmodel_origin(parsed.category);
        if (const auto vm = root.find("viewmodel_origin");
            vm != root.end() && vm->is_array() && vm->size() == 3) {
            for (std::size_t i = 0; i < 3 && (*vm)[i].is_number(); ++i) {
                // Keep it near the camera: a typo must not throw the gun off screen.
                parsed.viewmodel_origin[i] = std::clamp((*vm)[i].get<float>(), -30.0f, 30.0f);
            }
        }
        const int slot = root.value("slot", static_cast<int>(parsed.slot));
        if (slot >= 0 && slot < static_cast<int>(WeaponSlot::count)) {
            parsed.slot = static_cast<WeaponSlot>(slot);
        }
        const int team = root.value("team", static_cast<int>(parsed.team));
        if (team >= 0 && team <= static_cast<int>(WeaponTeam::defenders)) {
            parsed.team = static_cast<WeaponTeam>(team);
        }
        parsed.price = std::max(0, root.value("price", parsed.price));
        parsed.kill_reward = std::max(0, root.value("kill_reward", parsed.kill_reward));
        parsed.move_speed = root.value("move_speed", parsed.move_speed);
        parsed.zoom_fov = root.value("zoom_fov", parsed.zoom_fov);
        parsed.melee = root.value("melee", parsed.melee);
        parsed.damage = root.value("damage", parsed.damage);
        parsed.rpm = root.value("rpm", parsed.rpm);
        parsed.magazine = root.value("magazine", parsed.magazine);
        parsed.reserve = root.value("reserve", parsed.reserve);
        parsed.reload_seconds = root.value("reload_seconds", parsed.reload_seconds);
        parsed.deploy_seconds =
            std::clamp(root.value("deploy_seconds", parsed.deploy_seconds), 0.0f, 5.0f);
        parsed.range = root.value("range", parsed.range);
        parsed.armor_penetration = root.value("armor_penetration", parsed.armor_penetration);
        parsed.first_shot_spread = root.value("first_shot_spread", parsed.first_shot_spread);
        parsed.spread_per_shot = root.value("spread_per_shot", parsed.spread_per_shot);
        parsed.max_spread = root.value("max_spread", parsed.max_spread);
        parsed.spread_recovery_per_second =
            root.value("spread_recovery_per_second", parsed.spread_recovery_per_second);
        parsed.moving_inaccuracy = root.value("moving_inaccuracy", parsed.moving_inaccuracy);
        parsed.jumping_inaccuracy = root.value("jumping_inaccuracy", parsed.jumping_inaccuracy);
        parsed.crouch_accuracy_multiplier =
            root.value("crouch_accuracy_multiplier", parsed.crouch_accuracy_multiplier);
        parsed.recoil_recovery_per_second =
            root.value("recoil_recovery_per_second", parsed.recoil_recovery_per_second);
        parsed.penetration_power = root.value("penetration_power", parsed.penetration_power);
        parsed.pellets = root.value("pellets", parsed.pellets);
        parsed.viewmodel = root.value("viewmodel", parsed.viewmodel);
        parsed.skin_name = root.value("skin_name", parsed.skin_name);
        parsed.skin_texture = root.value("skin_texture", parsed.skin_texture);

        if (const auto it = root.find("hit_multipliers"); it != root.end() && it->is_array()) {
            for (std::size_t i = 0; i < parsed.hit_multipliers.size() && i < it->size(); ++i) {
                parsed.hit_multipliers[i] = (*it)[i].get<float>();
            }
        }
        if (const auto it = root.find("recoil_pattern"); it != root.end() && it->is_array()) {
            parsed.recoil_pattern.clear();
            for (const json& sample : *it) {
                // Content trust boundary: a NaN or huge kick would break aim and recovery maths.
                const auto kick = [](float v) {
                    return std::isfinite(v) ? std::clamp(v, -30.0f, 30.0f) : 0.0f;
                };
                parsed.recoil_pattern.push_back(
                    {kick(sample.value("yaw", 0.0f)), kick(sample.value("pitch", 0.0f))});
            }
        }

        weapon = std::move(parsed);
        return true;
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

} // namespace ose
