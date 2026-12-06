#include "engine/weapons/weapon_catalog.h"

#include "engine/weapons/weapon_file.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <vector>

namespace ose {
namespace {

// Deterministic spray shape: a vertical climb that eases off after `climb_shots`,
// then a slow left/right sway. `kick` scales the climb, `sway` the side drift and
// `bias` (-1..1) leans the sway to one side so each weapon has its own pattern.
[[nodiscard]] std::vector<RecoilSample> make_recoil(int shots, float kick, float sway, float bias,
                                                    int climb_shots) {
    std::vector<RecoilSample> pattern;
    pattern.reserve(static_cast<std::size_t>(shots));
    for (int i = 0; i < shots; ++i) {
        const float t = static_cast<float>(i);
        const float climb_ramp = std::min(1.0f, t / static_cast<float>(std::max(climb_shots, 1)));
        const float pitch = kick * (0.35f + 0.65f * climb_ramp) *
                            (i < climb_shots ? 1.0f : 0.25f + 0.1f * std::sin(t * 0.9f));
        const float yaw = i < climb_shots / 2
                              ? sway * 0.15f * bias
                              : sway * (std::sin(t * 0.45f + bias * 1.7f) + bias * 0.35f);
        pattern.push_back({yaw, pitch});
    }
    return pattern;
}

struct Spec {
    const char* id;
    const char* name;
    WeaponCategory category;
    WeaponTeam team;
    int price;
    int kill_reward;
    int damage;
    float rpm;
    int magazine;
    int reserve;
    float reload_seconds;
    float armor_penetration;
    float range;
    float first_shot_spread;
    float spread_per_shot;
    float max_spread;
    float spread_recovery;
    float moving_inaccuracy;
    float move_speed;
    float penetration_power;
    int pellets;
    float zoom_fov;
    // Recoil shape.
    float kick;
    float sway;
    float bias;
    int climb_shots;
};

[[nodiscard]] WeaponDef build(const Spec& s) {
    WeaponDef def;
    def.id = s.id;
    def.name = s.name;
    def.category = s.category;
    def.team = s.team;
    def.price = s.price;
    def.kill_reward = s.kill_reward;
    def.damage = s.damage;
    def.rpm = s.rpm;
    def.magazine = s.magazine;
    def.reserve = s.reserve;
    def.reload_seconds = s.reload_seconds;
    def.armor_penetration = s.armor_penetration;
    def.range = s.range;
    def.first_shot_spread = s.first_shot_spread;
    def.spread_per_shot = s.spread_per_shot;
    def.max_spread = s.max_spread;
    def.spread_recovery_per_second = s.spread_recovery;
    def.moving_inaccuracy = s.moving_inaccuracy;
    def.jumping_inaccuracy = s.category == WeaponCategory::sniper ? 12.0f : 8.0f;
    def.move_speed = s.move_speed;
    def.penetration_power = s.penetration_power;
    def.pellets = s.pellets;
    def.zoom_fov = s.zoom_fov;
    def.recoil_recovery_per_second = s.category == WeaponCategory::pistol ? 12.0f : 8.0f;

    // Draw time by class (own tuning): light weapons come out faster, the sniper slowest.
    def.deploy_seconds = s.category == WeaponCategory::melee    ? 0.5f
                         : s.category == WeaponCategory::pistol ? 0.8f
                         : s.category == WeaponCategory::sniper ? 1.25f
                                                                : 1.0f;
    switch (s.category) {
    case WeaponCategory::melee:
        def.slot = WeaponSlot::melee;
        def.melee = true;
        def.hit_multipliers = {1.5f, 1.0f, 1.0f, 0.75f};
        break;
    case WeaponCategory::pistol:
        def.slot = WeaponSlot::secondary;
        break;
    default:
        def.slot = WeaponSlot::primary;
        break;
    }
    if (s.category == WeaponCategory::shotgun) {
        def.hit_multipliers = {2.0f, 1.0f, 1.25f, 0.75f};
    }
    // World/third-person model: assets/models/weapons/<id>.glb.
    if (def.model.empty()) {
        def.model = def.id;
    }
    def.viewmodel = "assets/models/weapons/" + def.model + ".glb";
    if (!def.melee) {
        def.recoil_pattern = make_recoil(s.magazine, s.kick, s.sway, s.bias, s.climb_shots);
    }
    return def;
}

using C = WeaponCategory;
using T = WeaponTeam;

// clang-format off
// id, name, category, team, price, kill reward, damage, rpm, mag, reserve, reload,
// armour pen, range, first-shot spread, spread/shot, max spread, spread recovery,
// moving inaccuracy, move speed, wall pen, pellets, zoom fov, kick, sway, bias, climb shots
// Built-in defaults only (like an engine's starter content). Make new weapons in Wrench's
// Weapon Maker; files saved to assets/weapons/*.osweapon are added after these at startup.
constexpr Spec kSpecs[] = {
    // Team knives (same stats): defenders M9 Bayonet, attackers Butterfly.
    {"m9_bayonet", "M9 Bayonet", C::melee, T::defenders, 0, 1500, 40, 120.0f, 1, 0, 0.0f,
     0.85f, 64.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 250.0f, 0.0f, 1, 0.0f, 0.0f, 0.0f, 0.0f, 1},
    {"butterfly", "Butterfly Knife", C::melee, T::attackers, 0, 1500, 40, 120.0f, 1, 0, 0.0f,
     0.85f, 64.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 250.0f, 0.0f, 1, 0.0f, 0.0f, 0.0f, 0.0f, 1},
    // Team pistols: defenders USP-S (suppressed, accurate, 12 rounds), attackers Glock-17
    // (20 rounds, faster, weaker).
    {"usp_s", "USP-S", C::pistol, T::defenders, 200, 300, 35, 352.0f, 12, 24, 2.2f,
     0.505f, 4096.0f, 0.15f, 0.28f, 2.4f, 7.0f, 2.6f, 240.0f, 0.5f, 1, 0.0f, 0.60f, 0.25f, 0.3f, 3},
    {"glock17", "Glock-17", C::pistol, T::attackers, 200, 300, 30, 400.0f, 20, 120, 2.2f,
     0.47f, 4096.0f, 0.18f, 0.30f, 2.4f, 7.0f, 2.6f, 240.0f, 0.5f, 1, 0.0f, 0.55f, 0.25f, 0.3f, 3},
    {"rifle", "Default Rifle", C::rifle, T::both, 2700, 300, 36, 600.0f, 30, 90, 2.5f,
     0.775f, 8192.0f, 0.20f, 0.13f, 2.6f, 5.5f, 2.2f, 215.0f, 2.0f, 1, 0.0f, 0.55f, 0.38f, 0.45f, 10},
    // Pump shotgun: 9 pellets in a ~3 degree cone, lethal up close, falls off past mid range.
    {"shotgun", "Pump Shotgun", C::shotgun, T::both, 1200, 900, 26, 70.0f, 8, 32, 3.6f,
     0.5f, 1400.0f, 3.0f, 0.6f, 4.0f, 6.0f, 1.2f, 220.0f, 0.5f, 9, 0.0f, 2.2f, 0.4f, 0.6f, 1},
    // Bolt-action sniper: one-shot body kill through armour, slow cycle, 40 degree scope.
    {"awp", "AWP", C::sniper, T::both, 4750, 100, 115, 41.0f, 5, 30, 3.7f,
     0.975f, 8192.0f, 0.06f, 2.0f, 5.0f, 4.0f, 6.0f, 200.0f, 2.5f, 1, 40.0f, 3.0f, 0.3f, 0.5f, 1},
};
// clang-format on

// Built at first use: the defaults, then assets/weapons/*.osweapon (sorted, so every client
// and the server get the same ids from the same files).
[[nodiscard]] std::vector<WeaponDef>& catalog_storage() {
    static std::vector<WeaponDef> catalog = [] {
        std::vector<WeaponDef> defs;
        for (const Spec& spec : kSpecs) {
            defs.push_back(build(spec));
        }
        std::vector<std::filesystem::path> files;
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator("assets/weapons", ec)) {
            if (entry.path().extension() == ".osweapon") {
                files.push_back(entry.path());
            }
        }
        std::ranges::sort(files);
        for (const auto& file : files) {
            WeaponDef def;
            std::string error;
            const bool duplicate = std::ranges::any_of(
                defs, [&](const WeaponDef& d) { return d.id == file.stem().string(); });
            if (defs.size() < kNoWeapon && !duplicate && load_weapon(file.string(), def, error)) {
                def.id = file.stem().string(); // the file name is the id
                defs.push_back(std::move(def));
            }
        }
        return defs;
    }();
    return catalog;
}

} // namespace

std::span<const WeaponDef> weapon_catalog() {
    return catalog_storage();
}

std::optional<WeaponId> add_weapon(WeaponDef def) {
    auto& catalog = catalog_storage();
    if (find_weapon(def.id) || catalog.size() >= kNoWeapon) {
        return std::nullopt;
    }
    catalog.push_back(std::move(def));
    return static_cast<WeaponId>(catalog.size() - 1);
}

bool is_valid_weapon(WeaponId id) {
    return id < catalog_storage().size();
}

const WeaponDef& weapon_def(WeaponId id) {
    const auto& catalog = catalog_storage();
    return id < catalog.size() ? catalog[id] : catalog.front();
}

std::optional<WeaponId> find_weapon(std::string_view id) {
    const auto& catalog = catalog_storage();
    for (std::size_t i = 0; i < catalog.size(); ++i) {
        if (catalog[i].id == id) {
            return static_cast<WeaponId>(i);
        }
    }
    return std::nullopt;
}

WeaponId default_pistol(uint8_t team) {
    return *find_weapon(team == 1 ? "glock17" : "usp_s");
}

WeaponId default_melee(uint8_t team) {
    return *find_weapon(team == 1 ? "butterfly" : "m9_bayonet");
}

uint32_t weapon_catalog_hash() {
    uint32_t h = 2166136261u;
    const auto bytes = [&h](const void* data, std::size_t size) {
        for (std::size_t i = 0; i < size; ++i) {
            h = (h ^ static_cast<const unsigned char*>(data)[i]) * 16777619u;
        }
    };
    const auto value = [&bytes](const auto& v) { bytes(&v, sizeof(v)); };
    for (const WeaponDef& d : catalog_storage()) {
        bytes(d.id.data(), d.id.size());
        value(d.category);
        value(d.slot);
        value(d.team);
        value(d.price);
        value(d.kill_reward);
        value(d.move_speed);
        value(d.zoom_fov);
        value(d.melee);
        value(d.damage);
        value(d.rpm);
        value(d.magazine);
        value(d.reserve);
        value(d.reload_seconds);
        value(d.deploy_seconds);
        value(d.range);
        value(d.armor_penetration);
        value(d.hit_multipliers);
        value(d.first_shot_spread);
        value(d.spread_per_shot);
        value(d.max_spread);
        value(d.spread_recovery_per_second);
        value(d.moving_inaccuracy);
        value(d.jumping_inaccuracy);
        value(d.crouch_accuracy_multiplier);
        for (const RecoilSample& r : d.recoil_pattern) {
            value(r.yaw_degrees);
            value(r.pitch_degrees);
        }
        value(d.recoil_recovery_per_second);
        value(d.pellets);
        value(d.penetration_power);
    }
    return h;
}

bool weapon_available_to(WeaponId id, uint8_t team) {
    if (!is_valid_weapon(id)) {
        return false;
    }
    const WeaponDef& def = weapon_def(id);
    return def.team == WeaponTeam::both || static_cast<uint8_t>(def.team) == team;
}

WeaponDef make_default_rifle() {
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

WeaponDef make_default_pistol() {
    WeaponDef def;
    def.id = "pistol_default";
    def.category = WeaponCategory::pistol;
    def.slot = WeaponSlot::secondary;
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
