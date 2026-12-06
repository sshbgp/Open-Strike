#include "engine/weapons/scope.h"
#include "engine/weapons/weapon.h"
#include "engine/weapons/weapon_catalog.h"
#include "engine/weapons/weapon_file.h"

#include <gtest/gtest.h>

#include <cmath>
#include <set>
#include <string>

namespace {

using namespace ose;

// A no-spread, no-recovery 30-shot rifle spray lands on the authored aim points (M2.1).
TEST(WeaponCatalog, RifleSprayReproducesTheAuthoredPattern) {
    const auto id = find_weapon("rifle");
    ASSERT_TRUE(id.has_value());
    WeaponDef def = weapon_def(*id);
    def.first_shot_spread = def.spread_per_shot = def.max_spread = 0.0f;
    def.recoil_recovery_per_second = 0.0f;
    Weapon weapon{def};
    WeaponState state;
    weapon.reset(state);
    FireContext ctx;
    ctx.direction = {1.0f, 0.0f, 0.0f};
    ctx.grounded = true;
    // (shot number, yaw, pitch) checkpoints from the table in weapon_catalog.cpp.
    struct Point {
        int shot;
        float yaw;
        float pitch;
    };
    constexpr Point kCheck[] = {{1, 0.0f, 0.0f},
                                {10, -0.25f, 5.8f},
                                {17, 2.5f, 7.0f},
                                {25, -2.0f, 7.55f},
                                {30, -0.4f, 7.85f}};
    std::size_t next = 0;
    for (int shot = 1; shot <= 30; ++shot) {
        const double now = 0.1 * (shot - 1);
        weapon.tick(state, now);
        ShotEvent event;
        ASSERT_TRUE(weapon.try_fire(state, now, ctx, event)) << shot;
        if (next < std::size(kCheck) && kCheck[next].shot == shot) {
            const float pitch = std::asin(event.direction.z) * 180.0f / 3.14159265f;
            const float yaw =
                std::atan2(event.direction.y, event.direction.x) * 180.0f / 3.14159265f;
            EXPECT_NEAR(std::abs(yaw), std::abs(kCheck[next].yaw), 0.05f) << "shot " << shot;
            EXPECT_NEAR(pitch, kCheck[next].pitch, 0.05f) << "shot " << shot;
            EXPECT_NEAR(event.recoil_yaw_degrees, kCheck[next].yaw, 0.05f) << "shot " << shot;
            ++next;
        }
    }
    EXPECT_EQ(next, std::size(kCheck));
}

TEST(WeaponCatalog, IdsAreUniqueAndDefinitionsAreSane) {
    const auto catalog = weapon_catalog();
    ASSERT_GE(catalog.size(), 3u); // knife, pistol, rifle + any assets/weapons files
    ASSERT_LT(catalog.size(), static_cast<std::size_t>(kNoWeapon)); // fits in one byte
    std::set<std::string> ids;
    std::set<std::string> names;
    for (const WeaponDef& def : catalog) {
        EXPECT_TRUE(ids.insert(def.id).second) << def.id;
        EXPECT_TRUE(names.insert(def.name).second) << def.name;
        EXPECT_GT(def.damage, 0) << def.id;
        EXPECT_GT(def.rpm, 0.0f) << def.id;
        EXPECT_GE(def.pellets, 1) << def.id;
        if (def.melee) {
            EXPECT_EQ(def.slot, WeaponSlot::melee) << def.id;
            EXPECT_EQ(def.price, 0) << def.id;
        } else {
            EXPECT_GT(def.price, 0) << def.id;
            EXPECT_GT(def.magazine, 0) << def.id;
            EXPECT_EQ(def.recoil_pattern.size(), static_cast<std::size_t>(def.magazine)) << def.id;
            EXPECT_EQ(def.slot, def.category == WeaponCategory::pistol      ? WeaponSlot::secondary
                                : def.category == WeaponCategory::equipment ? WeaponSlot::equipment
                                                                            : WeaponSlot::primary)
                << def.id;
        }
    }
}

TEST(WeaponCatalog, DefaultsExistForBothTeams) {
    for (const char* id : {"m9_bayonet", "butterfly", "usp_s", "glock17", "rifle", "awp"}) {
        EXPECT_TRUE(find_weapon(id).has_value()) << id;
    }
    EXPECT_EQ(weapon_def(default_pistol(1)).id, "glock17");
    EXPECT_EQ(weapon_def(default_pistol(2)).id, "usp_s");
    EXPECT_EQ(weapon_def(default_melee(1)).id, "butterfly");
    EXPECT_EQ(weapon_def(default_melee(2)).id, "m9_bayonet");
    for (const uint8_t team : {uint8_t{1}, uint8_t{2}}) {
        EXPECT_TRUE(weapon_available_to(default_pistol(team), team));
        EXPECT_FALSE(weapon_available_to(default_pistol(team), static_cast<uint8_t>(3 - team)));
        EXPECT_EQ(weapon_def(default_melee(team)).slot, WeaponSlot::melee);
    }
    EXPECT_EQ(weapon_def(*find_weapon("usp_s")).model, "usp_s");
    EXPECT_FALSE(find_weapon("does_not_exist").has_value());
    EXPECT_FALSE(is_valid_weapon(kNoWeapon));
}

TEST(WeaponCatalog, WeaponFilesRoundTripAndCanBeAdded) {
    WeaponDef def = weapon_def(*find_weapon("rifle"));
    def.id = "test_defender_smg";
    def.name = "Test SMG";
    def.category = WeaponCategory::smg;
    def.team = WeaponTeam::defenders;
    def.price = 1234;
    const std::string path = std::string{OS_SOURCE_DIR} + "/build/test_weapon.osweapon";
    std::string error;
    ASSERT_TRUE(save_weapon(path, def, error)) << error;
    WeaponDef loaded;
    ASSERT_TRUE(load_weapon(path, loaded, error)) << error;
    EXPECT_EQ(loaded.name, "Test SMG");
    EXPECT_EQ(loaded.category, WeaponCategory::smg);
    EXPECT_EQ(loaded.team, WeaponTeam::defenders);
    EXPECT_EQ(loaded.price, 1234);
    EXPECT_EQ(loaded.recoil_pattern.size(), def.recoil_pattern.size());

    const auto id = add_weapon(loaded);
    ASSERT_TRUE(id.has_value());
    EXPECT_FALSE(add_weapon(loaded).has_value()); // duplicate id
    EXPECT_TRUE(weapon_available_to(*id, 2));
    EXPECT_FALSE(weapon_available_to(*id, 1));
}

TEST(WeaponCatalog, KnifeNeverRunsOutAndShotgunsFirePellets) {
    Weapon knife{weapon_def(default_melee())};
    WeaponState state;
    knife.reset(state);
    FireContext context;
    ShotEvent event;
    double now = 0.0;
    for (int i = 0; i < 10; ++i) {
        ASSERT_TRUE(knife.try_fire(state, now, context, event)) << i;
        now += 1.0;
    }
    EXPECT_FALSE(knife.start_reload(state, now));

    WeaponDef shotgun_def = weapon_def(*find_weapon("rifle"));
    shotgun_def.category = WeaponCategory::shotgun;
    shotgun_def.pellets = 9;
    Weapon shotgun{shotgun_def};
    shotgun.reset(state);
    ASSERT_TRUE(shotgun.try_fire(state, 0.0, context, event));
    const auto pellets = shotgun.pellet_directions(event);
    ASSERT_EQ(pellets.size(), static_cast<std::size_t>(shotgun.def().pellets));
    EXPECT_EQ(shotgun.pellet_directions(event).size(), pellets.size()); // deterministic
    std::set<float> distinct_y;
    for (const Vec3& direction : pellets) {
        EXPECT_NEAR(length(direction), 1.0f, 1e-4f);
        distinct_y.insert(direction.y);
    }
    EXPECT_GT(distinct_y.size(), 1u);
}

} // namespace

TEST(WeaponCatalog, RiflesDifferByTeamAndOpenCategoriesHaveATemplate) {
    const WeaponDef& ak = weapon_def(*find_weapon("ak47"));
    const WeaponDef& defender = weapon_def(*find_weapon("rifle"));
    EXPECT_EQ(ak.team, WeaponTeam::attackers);
    EXPECT_EQ(defender.team, WeaponTeam::defenders);
    EXPECT_NE(ak.damage, defender.damage);
    EXPECT_NE(ak.rpm, defender.rpm);
    EXPECT_TRUE(weapon_available_to(*find_weapon("ak47"), 1));
    EXPECT_FALSE(weapon_available_to(*find_weapon("ak47"), 2));
    EXPECT_TRUE(weapon_available_to(*find_weapon("rifle"), 2));
    EXPECT_FALSE(weapon_available_to(*find_weapon("rifle"), 1));

    const WeaponDef& smg = weapon_def(*find_weapon("smg"));
    const WeaponDef& lmg = weapon_def(*find_weapon("lmg"));
    EXPECT_EQ(smg.category, WeaponCategory::smg);
    EXPECT_EQ(lmg.category, WeaponCategory::heavy);
    EXPECT_EQ(smg.team, WeaponTeam::both);
    EXPECT_EQ(lmg.team, WeaponTeam::both);
    EXPECT_EQ(smg.model, "smg");
    EXPECT_EQ(lmg.model, "lmg");
    EXPECT_EQ(smg.viewmodel, "assets/models/weapons/smg.glb");
    EXPECT_EQ(lmg.viewmodel, "assets/models/weapons/lmg.glb");
    EXPECT_EQ(weapon_def(*find_weapon("zeus")).model, "zeus");
    EXPECT_EQ(weapon_def(*find_weapon("zeus")).viewmodel, "assets/models/weapons/zeus.glb");
    EXPECT_EQ(smg.recoil_pattern.size(), static_cast<std::size_t>(smg.magazine));
    EXPECT_EQ(lmg.recoil_pattern.size(), static_cast<std::size_t>(lmg.magazine));
    EXPECT_GT(lmg.magazine, smg.magazine);
}

TEST(WeaponCatalog, PumpShotgunFiresPellets) {
    const auto id = find_weapon("shotgun");
    ASSERT_TRUE(id.has_value());
    const WeaponDef& def = weapon_def(*id);
    EXPECT_EQ(def.category, WeaponCategory::shotgun);
    EXPECT_EQ(def.slot, WeaponSlot::primary);
    EXPECT_EQ(def.pellets, 9);
    EXPECT_EQ(def.viewmodel, "assets/models/weapons/shotgun.glb");
}

TEST(Scope, TogglesAndDropsOnShotOrBlock) {
    EXPECT_TRUE(next_scoped(false, {40.0f, true, false, false}));
    EXPECT_FALSE(next_scoped(true, {40.0f, true, false, false}));
    EXPECT_TRUE(next_scoped(true, {40.0f, false, false, false}));
    EXPECT_FALSE(next_scoped(true, {40.0f, false, true, false})); // fired: bolt cycles
    EXPECT_FALSE(next_scoped(true, {40.0f, false, false, true})); // reloading / switched
    EXPECT_FALSE(next_scoped(false, {0.0f, true, false, false})); // weapon without a scope
    EXPECT_FLOAT_EQ(scoped_sensitivity_scale(true, 40.0f, 90.0f), 40.0f / 90.0f);
    EXPECT_FLOAT_EQ(scoped_sensitivity_scale(false, 40.0f, 90.0f), 1.0f);
}

TEST(WeaponCatalog, BoltSniperHasScope) {
    const auto id = find_weapon("awp");
    ASSERT_TRUE(id.has_value());
    const WeaponDef& def = weapon_def(*id);
    EXPECT_EQ(def.category, WeaponCategory::sniper);
    EXPECT_GT(def.zoom_fov, 0.0f);
    EXPECT_GE(def.damage, 100.0f);
}

TEST(Scope, UnscopedSniperShotsAreInaccurate) {
    Weapon sniper{weapon_def(*find_weapon("awp"))};
    FireContext context;
    ShotEvent scoped_shot;
    ShotEvent unscoped_shot;
    WeaponState a;
    sniper.reset(a);
    WeaponState b;
    sniper.reset(b);
    context.scoped = true;
    ASSERT_TRUE(sniper.try_fire(a, 10.0, context, scoped_shot));
    context.scoped = false;
    ASSERT_TRUE(sniper.try_fire(b, 10.0, context, unscoped_shot));
    EXPECT_LT(scoped_shot.spread_degrees, 0.5f);
    EXPECT_GT(unscoped_shot.spread_degrees, 3.0f);

    // The flag means nothing on weapons without a scope.
    Weapon rifle{weapon_def(*find_weapon("rifle"))};
    WeaponState c;
    rifle.reset(c);
    WeaponState d;
    rifle.reset(d);
    ShotEvent r1;
    ShotEvent r2;
    ASSERT_TRUE(rifle.try_fire(c, 10.0, context, r1));
    context.scoped = true;
    ASSERT_TRUE(rifle.try_fire(d, 10.0, context, r2));
    EXPECT_FLOAT_EQ(r1.spread_degrees, r2.spread_degrees);
}

TEST(WeaponCatalog, PistolsAreSemiAutoTapOnly) {
    for (const ose::WeaponDef& def : ose::weapon_catalog()) {
        const bool tap_only = def.category == ose::WeaponCategory::pistol ||
                              def.category == ose::WeaponCategory::equipment;
        EXPECT_EQ(def.automatic, !tap_only) << def.id;
    }
    ose::Weapon glock(ose::weapon_def(*ose::find_weapon("glock17")));
    ose::WeaponState state;
    glock.reset(state);
    ose::FireContext press;
    ose::ShotEvent event;
    ASSERT_TRUE(glock.try_fire(state, 10.0, press, event));
    ose::FireContext held = press;
    held.trigger_pressed = false; // still holding: no second shot, however long it waits
    EXPECT_FALSE(glock.try_fire(state, 11.0, held, event));
    EXPECT_TRUE(glock.try_fire(state, 11.0, press, event)); // a new tap fires

    ose::Weapon rifle(ose::weapon_def(*ose::find_weapon("rifle")));
    rifle.reset(state);
    ASSERT_TRUE(rifle.try_fire(state, 10.0, press, event));
    EXPECT_TRUE(rifle.try_fire(state, 11.0, held, event)); // automatic keeps firing
}
