#pragma once

#include "engine/weapons/weapon_def.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace ose {

// Index into weapon_catalog(). Sent over the network as one byte.
using WeaponId = uint8_t;
inline constexpr WeaponId kNoWeapon = 0xFF;

// The full Open-Strike arsenal. Every weapon is an original design (names, stats and
// recoil); roles mirror the usual tactical-shooter loadout. Server and client compile
// the same table, so indices are stable across the wire for a given protocol version.
[[nodiscard]] std::span<const WeaponDef> weapon_catalog();
[[nodiscard]] const WeaponDef& weapon_def(WeaponId id);
[[nodiscard]] bool is_valid_weapon(WeaponId id);
// Appends a weapon (tools/tests). Returns nullopt if the id exists or the catalog is full.
// Call before taking spans from weapon_catalog(): appending can invalidate them.
std::optional<WeaponId> add_weapon(WeaponDef def);
[[nodiscard]] std::optional<WeaponId> find_weapon(std::string_view id);

// Team defaults (team: 1 attackers, 2 defenders).
[[nodiscard]] WeaponId default_pistol(uint8_t team);
[[nodiscard]] WeaponId default_melee(uint8_t team = 2); // 1 attackers, 2 defenders

// True when `team` (1/2) may buy weapon `id`.
[[nodiscard]] bool weapon_available_to(WeaponId id, uint8_t team);
// FNV-1a over every weapon's id and gameplay values, in catalog order. Client and server compare it
// at connect: weapon ids are catalog indices, so different files would mean different weapons.
[[nodiscard]] uint32_t weapon_catalog_hash();

// Kept for tools/labs that predate the catalog.
[[nodiscard]] WeaponDef make_default_rifle();
[[nodiscard]] WeaponDef make_default_pistol();

} // namespace ose
