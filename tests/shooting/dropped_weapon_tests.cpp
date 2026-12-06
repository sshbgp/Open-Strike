#include "engine/weapons/dropped_weapons.h"

#include <gtest/gtest.h>

using ose::DroppedWeapons;

TEST(DroppedWeapons, FallsLandsAndKeepsAmmo) {
    DroppedWeapons world;
    world.drop(3, 17, 60, {0, 0, 64}, 0.0f, {0, 0, 0});
    const auto floor = [](float, float, float) { return 0.0f; };
    for (int i = 0; i < 240; ++i) {
        world.step(1.0f / 60.0f, floor);
    }
    ASSERT_EQ(world.items().size(), 1u);
    const auto& item = world.items()[0];
    EXPECT_TRUE(item.resting);
    EXPECT_NEAR(item.position[2], 2.0f, 0.01f);
    EXPECT_GT(item.position[0], 20.0f); // thrown forward along +X (yaw 0)
    EXPECT_EQ(item.ammo_in_mag, 17);
    EXPECT_EQ(item.reserve_ammo, 60);
}

TEST(DroppedWeapons, PickupNeedsReachDelayAndAWantedWeapon) {
    DroppedWeapons world;
    world.drop(3, 30, 90, {0, 0, 2}, 0.0f, {-260, 0, -120}); // cancels the throw: lands in place
    const auto floor = [](float, float, float) { return 0.0f; };
    world.step(0.1f, floor);
    EXPECT_FALSE(world.take_near({0, 0, 0}, nullptr)) << "too soon after the drop";
    for (int i = 0; i < 60; ++i) {
        world.step(1.0f / 60.0f, floor);
    }
    EXPECT_FALSE(world.take_near({500, 0, 0}, nullptr)) << "out of reach";
    EXPECT_FALSE(world.take_near({0, 0, 0}, [](ose::WeaponId) { return false; })) << "slot taken";
    const auto taken = world.take_near({0, 0, 0}, nullptr);
    ASSERT_TRUE(taken);
    EXPECT_EQ(taken->weapon, 3);
    EXPECT_TRUE(world.items().empty());
}

TEST(DroppedWeapons, CapsCountAndExpires) {
    DroppedWeapons world;
    for (std::size_t i = 0; i < DroppedWeapons::kMaxDropped + 5; ++i) {
        world.drop(1, 1, 1, {0, 0, 2}, 0.0f, {0, 0, 0});
    }
    EXPECT_EQ(world.items().size(), DroppedWeapons::kMaxDropped);
    for (int i = 0; i < 1300; ++i) {
        world.step(0.1f, nullptr);
    }
    EXPECT_TRUE(world.items().empty());
}

#include "game/client/loadout.h"

TEST(LocalLoadout, DropKeepsAmmoAndKnifeStays) {
    ose::client::LocalLoadout loadout;
    loadout.reset_defaults(1);
    const auto ak = *ose::find_weapon("rifle"); // built in: tests may run outside the asset folder
    loadout.give(ak, true);
    ose::WeaponState dropped;
    EXPECT_EQ(loadout.drop_active(dropped), ak);
    EXPECT_FALSE(loadout.has(ose::WeaponSlot::primary));
    EXPECT_EQ(ose::weapon_def(loadout.active_id()).id, "glock17") << "falls back to the pistol";
    EXPECT_EQ(loadout.drop_active(dropped), *ose::find_weapon("glock17"));
    EXPECT_EQ(loadout.drop_active(dropped), ose::kNoWeapon) << "the knife cannot be dropped";
    loadout.pick_up(ak, 7, 30);
    ASSERT_TRUE(loadout.select(ose::WeaponSlot::primary));
    EXPECT_EQ(loadout.state().ammo_in_mag, 7);
    EXPECT_EQ(loadout.state().reserve_ammo, 30);
}
