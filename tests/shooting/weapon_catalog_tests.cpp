#include "engine/weapons/loadout_pick.h"
#include "engine/weapons/scope.h"
#include "engine/weapons/spray_author.h"
#include "engine/weapons/weapon.h"
#include "engine/weapons/weapon_catalog.h"
#include "engine/weapons/weapon_file.h"
#include "game/ui/hud_layout.h"

#include <gtest/gtest.h>

#include <array>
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

// File guns and the MP9 / M249 store the per-gun spray, not one shared sine climb.
TEST(WeaponCatalog, EachGunKeepsItsOwnSpray) {
    const auto cumulative_yaw = [](const WeaponDef& def) {
        float yaw = 0.0f;
        for (const RecoilSample& sample : def.recoil_pattern) {
            yaw += sample.yaw_degrees;
        }
        return yaw;
    };
    for (const WeaponDef& def : weapon_catalog()) {
        if (def.melee || find_spray_recipe(def.id) == nullptr) {
            continue;
        }
        const std::vector<RecoilSample> expected = authored_spray_deltas(def.id, def.magazine);
        ASSERT_EQ(def.recoil_pattern.size(), expected.size()) << def.id;
        for (std::size_t i = 0; i < expected.size(); ++i) {
            EXPECT_NEAR(def.recoil_pattern[i].yaw_degrees, expected[i].yaw_degrees, 1e-4f)
                << def.id << " shot " << i;
            EXPECT_NEAR(def.recoil_pattern[i].pitch_degrees, expected[i].pitch_degrees, 1e-4f)
                << def.id << " shot " << i;
        }
    }
    const WeaponDef& ak = weapon_def(*find_weapon("galil"));
    const WeaponDef& silenced = weapon_def(*find_weapon("m4a1s"));
    const WeaponDef& deagle = weapon_def(*find_weapon("deagle"));
    const WeaponDef& p2000 = weapon_def(*find_weapon("p2000"));
    EXPECT_NE(cumulative_yaw(ak), cumulative_yaw(silenced));
    EXPECT_GT(cumulative_yaw(silenced), 0.0f);
    EXPECT_GT(deagle.recoil_pattern[1].pitch_degrees, p2000.recoil_pattern[1].pitch_degrees);
}

TEST(WeaponCatalog, IdsAreUniqueAndDefinitionsAreSane) {
    const auto catalog = weapon_catalog();
    ASSERT_GE(catalog.size(), 3u); // knife, pistol, rifle + any assets/weapons files
    ASSERT_LT(catalog.size(), static_cast<std::size_t>(kNoWeapon)); // fits in one byte
    std::set<std::string> ids;
    std::set<std::string> names;
    for (const WeaponDef& def : catalog) {
        if (def.id.starts_with("test_")) {
            continue; // added by other tests to the shared catalog
        }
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
    def.viewmodel_origin = {7.5f, 6.0f, -40.0f}; // z clamped to -30 on load
    const std::string path = std::string{OS_SOURCE_DIR} + "/build/test_weapon.osweapon";
    std::string error;
    ASSERT_TRUE(save_weapon(path, def, error)) << error;
    WeaponDef loaded;
    ASSERT_TRUE(load_weapon(path, loaded, error)) << error;
    EXPECT_EQ(loaded.name, "Test SMG");
    EXPECT_EQ(loaded.category, WeaponCategory::smg);
    EXPECT_EQ(loaded.team, WeaponTeam::defenders);
    EXPECT_EQ(loaded.price, 1234);
    EXPECT_FLOAT_EQ(loaded.viewmodel_origin[0], 7.5f);
    EXPECT_FLOAT_EQ(loaded.viewmodel_origin[1], 6.0f);
    EXPECT_FLOAT_EQ(loaded.viewmodel_origin[2], -30.0f);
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
    std::array<Vec3, 9> visited_pellets{};
    std::size_t visited_count = 0;
    struct PelletCollector {
        std::array<Vec3, 9>* directions;
        std::size_t* count;
    } collector{&visited_pellets, &visited_count};
    shotgun.for_each_pellet_direction(event, &collector, [](void* opaque, const Vec3& direction) {
        auto& output = *static_cast<PelletCollector*>(opaque);
        (*output.directions)[(*output.count)++] = direction;
    });
    ASSERT_EQ(visited_count, pellets.size());
    for (std::size_t i = 0; i < pellets.size(); ++i) {
        EXPECT_FLOAT_EQ(visited_pellets[i].x, pellets[i].x);
        EXPECT_FLOAT_EQ(visited_pellets[i].y, pellets[i].y);
        EXPECT_FLOAT_EQ(visited_pellets[i].z, pellets[i].z);
    }
    std::set<float> distinct_y;
    for (const Vec3& direction : pellets) {
        EXPECT_NEAR(length(direction), 1.0f, 1e-4f);
        distinct_y.insert(direction.y);
    }
    EXPECT_GT(distinct_y.size(), 1u);
}

} // namespace

TEST(WeaponCatalog, RiflesDifferByTeamAndOpenCategoriesHaveATemplate) {
    const WeaponDef& ak = weapon_def(*find_weapon("galil"));
    const WeaponDef& defender = weapon_def(*find_weapon("rifle"));
    EXPECT_EQ(ak.team, WeaponTeam::attackers);
    EXPECT_EQ(defender.team, WeaponTeam::defenders);
    EXPECT_NE(ak.damage, defender.damage);
    EXPECT_NE(ak.rpm, defender.rpm);
    EXPECT_TRUE(weapon_available_to(*find_weapon("galil"), 1));
    EXPECT_FALSE(weapon_available_to(*find_weapon("galil"), 2));
    EXPECT_TRUE(weapon_available_to(*find_weapon("rifle"), 2));
    EXPECT_FALSE(weapon_available_to(*find_weapon("rifle"), 1));

    const WeaponDef& smg = weapon_def(*find_weapon("smg"));
    const WeaponDef& lmg = weapon_def(*find_weapon("lmg"));
    EXPECT_EQ(weapon_def(*find_weapon("rifle")).name, "M4A4");
    EXPECT_EQ(weapon_def(*find_weapon("glock17")).name, "Glock-18");
    EXPECT_EQ(weapon_def(*find_weapon("shotgun")).name, "Nova");
    EXPECT_EQ(smg.name, "MP9");
    EXPECT_EQ(lmg.name, "M249");
    EXPECT_EQ(smg.category, WeaponCategory::smg);
    EXPECT_EQ(lmg.category, WeaponCategory::heavy);
    EXPECT_EQ(smg.team, WeaponTeam::defenders);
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

TEST(WeaponCatalog, SideOwnsTheMatchingGuns) {
    struct Row {
        const char* id;
        WeaponTeam team;
        WeaponCategory category;
    };
    constexpr Row kRows[] = {
        {"glock17", WeaponTeam::attackers, WeaponCategory::pistol},
        {"usp_s", WeaponTeam::defenders, WeaponCategory::pistol},
        {"p2000", WeaponTeam::defenders, WeaponCategory::pistol},
        {"p250", WeaponTeam::both, WeaponCategory::pistol},
        {"dual_berettas", WeaponTeam::both, WeaponCategory::pistol},
        {"tec9", WeaponTeam::attackers, WeaponCategory::pistol},
        {"fiveseven", WeaponTeam::defenders, WeaponCategory::pistol},
        {"cz75", WeaponTeam::both, WeaponCategory::pistol},
        {"deagle", WeaponTeam::both, WeaponCategory::pistol},
        {"r8", WeaponTeam::both, WeaponCategory::pistol},
        {"mac10", WeaponTeam::attackers, WeaponCategory::smg},
        {"smg", WeaponTeam::defenders, WeaponCategory::smg},
        {"mp7", WeaponTeam::both, WeaponCategory::smg},
        {"mp5sd", WeaponTeam::both, WeaponCategory::smg},
        {"ump45", WeaponTeam::both, WeaponCategory::smg},
        {"p90", WeaponTeam::both, WeaponCategory::smg},
        {"bizon", WeaponTeam::both, WeaponCategory::smg},
        {"galil", WeaponTeam::attackers, WeaponCategory::rifle},
        {"famas", WeaponTeam::defenders, WeaponCategory::rifle},
        {"galil", WeaponTeam::attackers, WeaponCategory::rifle},
        {"rifle", WeaponTeam::defenders, WeaponCategory::rifle},
        {"m4a1s", WeaponTeam::defenders, WeaponCategory::rifle},
        {"sg553", WeaponTeam::attackers, WeaponCategory::rifle},
        {"aug", WeaponTeam::defenders, WeaponCategory::rifle},
        {"ssg08", WeaponTeam::both, WeaponCategory::sniper},
        {"awp", WeaponTeam::both, WeaponCategory::sniper},
        {"g3sg1", WeaponTeam::attackers, WeaponCategory::sniper},
        {"scar20", WeaponTeam::defenders, WeaponCategory::sniper},
        {"nova", WeaponTeam::both, WeaponCategory::shotgun},
        {"xm1014", WeaponTeam::both, WeaponCategory::shotgun},
        {"sawedoff", WeaponTeam::attackers, WeaponCategory::shotgun},
        {"mag7", WeaponTeam::defenders, WeaponCategory::shotgun},
        {"negev", WeaponTeam::both, WeaponCategory::heavy},
        {"lmg", WeaponTeam::both, WeaponCategory::heavy},
    };
    for (const Row& row : kRows) {
        const auto id = find_weapon(row.id == std::string{"nova"} ? "shotgun" : row.id);
        ASSERT_TRUE(id.has_value()) << row.id;
        const WeaponDef& def = weapon_def(*id);
        EXPECT_EQ(def.team, row.team) << def.id;
        EXPECT_EQ(def.category, row.category) << def.id;
        EXPECT_EQ(def.model, def.id) << def.id;
        EXPECT_EQ(def.recoil_pattern.size(), static_cast<std::size_t>(def.magazine)) << def.id;
        EXPECT_EQ(def.slot, row.category == WeaponCategory::pistol ? WeaponSlot::secondary
                                                                   : WeaponSlot::primary)
            << def.id;
    }
    EXPECT_TRUE(weapon_def(*find_weapon("cz75")).automatic);
    EXPECT_FALSE(weapon_def(*find_weapon("deagle")).automatic);
    EXPECT_GT(weapon_def(*find_weapon("aug")).zoom_fov, 0.0f);
    EXPECT_GT(weapon_def(*find_weapon("sg553")).zoom_fov, 0.0f);
    EXPECT_FALSE(weapon_available_to(*find_weapon("famas"), 1));
    EXPECT_TRUE(weapon_available_to(*find_weapon("famas"), 2));
    EXPECT_FALSE(weapon_available_to(*find_weapon("galil"), 2));
    EXPECT_TRUE(weapon_available_to(*find_weapon("mac10"), 1));
    EXPECT_FALSE(weapon_available_to(*find_weapon("smg"), 1));

    EXPECT_TRUE(ose::ui::buy_column_sells(ose::ui::BuyColumn::mid_tier, WeaponCategory::smg));
    EXPECT_TRUE(ose::ui::buy_column_sells(ose::ui::BuyColumn::mid_tier, WeaponCategory::heavy));
    EXPECT_TRUE(ose::ui::buy_column_sells(ose::ui::BuyColumn::rifles, WeaponCategory::sniper));
    EXPECT_FALSE(ose::ui::buy_column_sells(ose::ui::BuyColumn::rifles, WeaponCategory::smg));
    EXPECT_STREQ(ose::ui::buy_column_title(ose::ui::BuyColumn::equipment), "EQUIPMENT");
    EXPECT_STREQ(ose::ui::buy_column_title(ose::ui::BuyColumn::grenades), "GRENADES");

    const auto panel = ose::ui::buy_menu_rect(1280.0f, 720.0f);
    const auto column =
        ose::ui::buy_menu_column_rect(panel, static_cast<int>(ose::ui::BuyColumn::mid_tier));
    const float card = ose::ui::buy_menu_card_height(column.h, 11, 1.0f);
    EXPECT_LE(card * 11.0f + ose::ui::buy_menu_card_gap(1.0f) * 10.0f, column.h + 0.5f);
}

TEST(LoadoutPicks, ArmorySellsOnlyTheChosenGun) {
    LoadoutPicks picks;
    EXPECT_TRUE(weapon_in_loadout("usp_s", 2, picks));
    EXPECT_FALSE(weapon_in_loadout("p2000", 2, picks));
    EXPECT_TRUE(weapon_in_loadout("rifle", 2, picks));
    EXPECT_FALSE(weapon_in_loadout("m4a1s", 2, picks));
    EXPECT_TRUE(weapon_in_loadout("deagle", 1, picks));
    EXPECT_FALSE(weapon_in_loadout("r8", 1, picks));
    EXPECT_TRUE(weapon_in_loadout("famas", 2, picks));
    EXPECT_TRUE(weapon_in_loadout("galil", 1, picks));

    picks.pistol = "p2000";
    picks.rifle = "m4a1s";
    picks.heavy = "r8";
    EXPECT_FALSE(weapon_in_loadout("usp_s", 2, picks));
    EXPECT_TRUE(weapon_in_loadout("p2000", 2, picks));
    EXPECT_FALSE(weapon_in_loadout("rifle", 2, picks));
    EXPECT_TRUE(weapon_in_loadout("m4a1s", 2, picks));
    EXPECT_FALSE(weapon_in_loadout("deagle", 2, picks));
    EXPECT_TRUE(weapon_in_loadout("r8", 2, picks));

    // A bad value falls back to the first gun in the pair.
    picks.pistol = "galil";
    EXPECT_TRUE(weapon_in_loadout("usp_s", 2, picks));
    EXPECT_FALSE(weapon_in_loadout("p2000", 2, picks));

    // The other team's pair is not this team's choice.
    EXPECT_TRUE(weapon_in_loadout("usp_s", 1, picks));
    EXPECT_TRUE(weapon_in_loadout("p2000", 1, picks));
    EXPECT_EQ(loadout_cvar_for("m4a1s"), std::string_view{"loadout_rifle"});
    EXPECT_EQ(loadout_cvar_for("galil"), nullptr);
}

TEST(WeaponCatalog, PistolsAreSemiAutoTapOnly) {
    for (const ose::WeaponDef& def : ose::weapon_catalog()) {
        const bool tap_only = (def.category == ose::WeaponCategory::pistol && def.id != "cz75") ||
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

    ose::Weapon cz(ose::weapon_def(*ose::find_weapon("cz75")));
    ose::WeaponState cz_state;
    cz.reset(cz_state);
    ASSERT_TRUE(cz.try_fire(cz_state, 10.0, press, event));
    EXPECT_TRUE(cz.try_fire(cz_state, 11.0, held, event)); // the one pistol that keeps firing
}

TEST(WeaponCatalog, ViewmodelOriginDefaultsByCategory) {
    // Weapons without a file or catalog placement get the category default; overrides win.
    EXPECT_FLOAT_EQ(default_viewmodel_origin(WeaponCategory::pistol)[0], 1.0f);
    EXPECT_FLOAT_EQ(default_viewmodel_origin(WeaponCategory::rifle)[0], 3.5f);
    EXPECT_FLOAT_EQ(weapon_def(*find_weapon("glock17")).viewmodel_origin[0], 0.45f); // tuned
    EXPECT_FLOAT_EQ(weapon_def(*find_weapon("shotgun")).viewmodel_origin[0], 3.5f);  // default
}
