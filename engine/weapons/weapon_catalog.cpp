#include "engine/weapons/weapon_catalog.h"

#include "engine/weapons/spray_author.h"
#include "engine/weapons/weapon_file.h"

#include <algorithm>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

namespace ose {
namespace {

// Hand-authored spray patterns (own design). Each entry is where shot N lands relative to the
// first shot, in degrees (yaw right, pitch up). Weapon applies per-shot deltas, so the table is
// converted below. One point per round in the magazine.
struct AimPoint {
    float yaw;
    float pitch;
};

// Rifle: climbs straight with a slight left lean for 10 shots, swings right, sweeps back left,
// then settles with a small right hook.
constexpr AimPoint kRifleSpray[] = {
    {0.0f, 0.0f},   {0.0f, 0.35f}, {-0.05f, 0.9f}, {-0.1f, 1.6f},  {-0.15f, 2.4f}, {-0.2f, 3.2f},
    {-0.25f, 4.0f}, {-0.3f, 4.7f}, {-0.3f, 5.3f},  {-0.25f, 5.8f}, {0.2f, 6.1f},   {0.7f, 6.35f},
    {1.2f, 6.55f},  {1.7f, 6.7f},  {2.1f, 6.8f},   {2.4f, 6.9f},   {2.5f, 7.0f},   {2.3f, 7.1f},
    {1.7f, 7.15f},  {1.0f, 7.2f},  {0.3f, 7.3f},   {-0.4f, 7.35f}, {-1.1f, 7.4f},  {-1.7f, 7.5f},
    {-2.0f, 7.55f}, {-1.8f, 7.6f}, {-1.3f, 7.7f},  {-0.8f, 7.75f}, {-0.5f, 7.8f},  {-0.4f, 7.85f},
};
// Glock-17: fast shallow climb that flattens into a small wobble.
constexpr AimPoint kGlockSpray[] = {
    {0.0f, 0.0f},  {0.0f, 0.5f},   {0.1f, 1.1f},   {0.05f, 1.7f}, {-0.1f, 2.2f},
    {-0.2f, 2.6f}, {-0.1f, 2.95f}, {0.1f, 3.25f},  {0.3f, 3.5f},  {0.35f, 3.7f},
    {0.2f, 3.85f}, {0.0f, 4.0f},   {-0.25f, 4.1f}, {-0.4f, 4.2f}, {-0.3f, 4.3f},
    {0.0f, 4.35f}, {0.3f, 4.4f},   {0.45f, 4.45f}, {0.3f, 4.5f},  {0.1f, 4.55f},
};
// USP-S: steeper per-shot climb than the Glock, nearly straight.
constexpr AimPoint kUspSpray[] = {
    {0.0f, 0.0f},    {0.0f, 0.7f},    {0.05f, 1.4f}, {0.1f, 2.0f},  {0.0f, 2.5f},   {-0.1f, 2.9f},
    {-0.15f, 3.25f}, {-0.05f, 3.55f}, {0.1f, 3.8f},  {0.15f, 4.0f}, {0.05f, 4.15f}, {-0.05f, 4.3f},
};
// Pump shotgun: a big lift per pump; recovery between pumps eats most of it.
constexpr AimPoint kShotgunSpray[] = {
    {0.0f, 0.0f}, {0.1f, 2.2f},  {-0.1f, 4.4f}, {0.15f, 6.4f},
    {0.0f, 8.2f}, {-0.2f, 9.8f}, {0.1f, 11.2f}, {0.0f, 12.4f},
};
// AWP: one heavy lift per bolt cycle.
constexpr AimPoint kAwpSpray[] = {
    {0.0f, 0.0f}, {0.0f, 3.0f}, {0.2f, 6.0f}, {-0.1f, 9.0f}, {0.1f, 12.0f},
};
constexpr AimPoint kZeusSpray[] = {{0.0f, 0.0f}};

[[nodiscard]] std::vector<RecoilSample> to_deltas(std::span<const AimPoint> points) {
    std::vector<RecoilSample> pattern;
    pattern.reserve(points.size());
    AimPoint previous{0.0f, 0.0f};
    for (const AimPoint& point : points) {
        pattern.push_back({point.yaw - previous.yaw, point.pitch - previous.pitch});
        previous = point;
    }
    return pattern;
}

// The rifles, pistols, Nova, AWP and Zeus below are hand tables. Every other gun uses
// spray_author.h, including a file that was saved without a pattern.
[[nodiscard]] std::span<const AimPoint> authored_spray(std::string_view id) {
    if (id == "rifle") {
        return kRifleSpray;
    }
    if (id == "glock17") {
        return kGlockSpray;
    }
    if (id == "usp_s") {
        return kUspSpray;
    }
    if (id == "shotgun") {
        return kShotgunSpray;
    }
    if (id == "awp") {
        return kAwpSpray;
    }
    if (id == "zeus") {
        return kZeusSpray;
    }
    return {};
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
};

[[nodiscard]] WeaponDef build(const Spec& s) {
    WeaponDef def;
    def.id = s.id;
    def.name = s.name;
    def.category = s.category;
    def.viewmodel_origin = default_viewmodel_origin(s.category);
    // Per-gun placement (barrel tip lower right, checked by
    // Viewmodel.EveryWeaponMuzzleSitsLowerRight).
    if (def.id == "awp") {
        def.viewmodel_origin = {6.34f, 8.0f, -0.42f};
    } else if (def.id == "usp_s") {
        def.viewmodel_origin = {1.73f, 4.0f, -0.85f};
    } else if (def.id == "glock17") {
        def.viewmodel_origin = {0.45f, 4.0f, 1.38f};
    } else if (def.id == "rifle") {
        def.viewmodel_origin = {3.5f, 8.0f, 2.4f};
    } else if (def.id == "smg") {
        def.viewmodel_origin = {3.5f, 8.0f, -0.4f};
    } else if (def.id == "lmg") {
        def.viewmodel_origin = {3.5f, 8.0f, 0.7f};
    } else if (def.id == "shotgun") {
        def.viewmodel_origin = {3.5f, 8.0f, -0.6f};
    } else if (def.id == "zeus") {
        def.viewmodel_origin = {1.0f, 4.0f, 0.7f};
    } else if (def.id == "m9_bayonet" || def.id == "butterfly") {
        def.viewmodel_origin = {1.0f, 4.0f, 1.1f};
    }
    def.automatic = s.category != WeaponCategory::pistol && s.category != WeaponCategory::equipment;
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
    def.deploy_seconds =
        s.category == WeaponCategory::melee || s.category == WeaponCategory::equipment ? 0.5f
        : s.category == WeaponCategory::pistol                                         ? 0.8f
        : s.category == WeaponCategory::smg                                            ? 0.75f
        : s.category == WeaponCategory::heavy                                          ? 1.15f
        : s.category == WeaponCategory::sniper                                         ? 1.25f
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
    case WeaponCategory::equipment:
        def.slot = WeaponSlot::equipment;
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
        const std::span<const AimPoint> hand = authored_spray(def.id);
        def.recoil_pattern =
            hand.empty() ? authored_spray_deltas(def.id, def.magazine) : to_deltas(hand);
    }
    return def;
}

using C = WeaponCategory;
using T = WeaponTeam;

// clang-format off
// id, name, category, team, price, kill reward, damage, rpm, mag, reserve, reload,
// armour pen, range, first-shot spread, spread/shot, max spread, spread recovery,
// moving inaccuracy, move speed, wall pen, pellets, zoom fov
// Built-in defaults only (like an engine's starter content). Make new weapons in Wrench's
// Weapon Maker; files saved to assets/weapons/*.osweapon are added after these at startup.
constexpr Spec kSpecs[] = {
    // Team knives (same stats): defenders M9 Bayonet, attackers Butterfly.
    {"m9_bayonet", "M9 Bayonet", C::melee, T::defenders, 0, 1500, 40, 120.0f, 1, 0, 0.0f,
     0.85f, 64.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 250.0f, 0.0f, 1, 0.0f},
    {"butterfly", "Butterfly Knife", C::melee, T::attackers, 0, 1500, 40, 120.0f, 1, 0, 0.0f,
     0.85f, 64.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 250.0f, 0.0f, 1, 0.0f},
    // Starter pistols: defenders USP-S, attackers Glock-18. The other sidearms are files.
    {"usp_s", "USP-S", C::pistol, T::defenders, 200, 300, 35, 352.0f, 12, 24, 2.2f,
     0.505f, 4096.0f, 0.15f, 0.28f, 2.4f, 7.0f, 2.6f, 240.0f, 0.5f, 1, 0.0f},
    {"glock17", "Glock-18", C::pistol, T::attackers, 200, 300, 30, 400.0f, 20, 120, 2.2f,
     0.47f, 4096.0f, 0.18f, 0.30f, 2.4f, 7.0f, 2.6f, 240.0f, 0.5f, 1, 0.0f},
    // Defender carbine (M4A4). The attacker rifle is galil. The other rifles are files.
    {"rifle", "M4A4", C::rifle, T::defenders, 3100, 300, 33, 666.0f, 30, 90, 3.1f,
     0.70f, 8192.0f, 0.10f, 0.10f, 2.2f, 6.0f, 1.8f, 225.0f, 2.0f, 1, 0.0f},
    // MP9 is the defender SMG. MAC-10 and the shared SMGs are files.
    {"smg", "MP9", C::smg, T::defenders, 1250, 600, 26, 857.0f, 30, 120, 2.1f,
     0.60f, 4096.0f, 0.30f, 0.18f, 3.2f, 8.0f, 2.4f, 240.0f, 1.0f, 1, 0.0f},
    // M249, both sides. The Negev is a file.
    {"lmg", "M249", C::heavy, T::both, 5200, 300, 32, 750.0f, 100, 200, 5.7f,
     0.80f, 8192.0f, 0.28f, 0.06f, 4.0f, 4.0f, 3.5f, 195.0f, 2.0f, 1, 0.0f},
    // One charge, both teams. Range is short enough that a shot past a few steps misses.
    {"zeus", "Zeus", C::equipment, T::both, 200, 0, 100, 60.0f, 1, 0, 0.0f,
     1.0f, 160.0f, 0.0f, 0.0f, 0.1f, 1.0f, 0.0f, 250.0f, 0.0f, 1, 0.0f},
    // Pump shotgun: 9 pellets in a ~3 degree cone, lethal up close, falls off past mid range.
    {"shotgun", "Nova", C::shotgun, T::both, 1050, 900, 26, 68.0f, 8, 32, 3.6f,
     0.5f, 1400.0f, 3.0f, 0.6f, 4.0f, 6.0f, 1.2f, 220.0f, 0.5f, 9, 0.0f},
    // Bolt-action sniper: one-shot body kill through armour, slow cycle, 40 degree scope.
    {"awp", "AWP", C::sniper, T::both, 4750, 100, 115, 41.0f, 5, 30, 3.7f,
     0.975f, 8192.0f, 0.06f, 2.0f, 5.0f, 4.0f, 6.0f, 200.0f, 2.5f, 1, 40.0f},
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
                if (def.model.empty()) {
                    def.model = def.id;
                }
                if (def.viewmodel.empty() || def.viewmodel == "assets/models/weapons/rifle.glb") {
                    def.viewmodel = "assets/models/weapons/" + def.model + ".glb";
                }
                // A stored pattern is kept. A new file with none gets that gun's authored spray.
                if (!def.melee && def.recoil_pattern.empty()) {
                    def.recoil_pattern = authored_spray_deltas(def.id, std::max(def.magazine, 1));
                }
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
