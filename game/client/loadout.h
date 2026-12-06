#pragma once

#include "engine/weapons/weapon.h"
#include "engine/weapons/weapon_catalog.h"

#include <array>
#include <cstddef>
#include <vector>

namespace ose::client {

// Client-side weapon inventory. Offline (practice) it is authoritative; online it mirrors
// the server's snapshot via sync_from_server() and only drives local prediction/effects.
class LocalLoadout {
  public:
    LocalLoadout() {
        for (const WeaponDef& def : weapon_catalog()) {
            arsenal_.emplace_back(def);
        }
        reset_defaults(1);
    }

    // Knife + team pistol, pistol in hand (team: 1 attackers, 2 defenders).
    void reset_defaults(uint8_t team) {
        team_ = team;
        slots_.fill(kNoWeapon);
        give(default_melee(team), false);
        give(default_pistol(team), true);
    }

    // Puts `id` in its slot with a full magazine, replacing whatever was there.
    void give(WeaponId id, bool make_active) {
        if (!is_valid_weapon(id)) {
            return;
        }
        const WeaponSlot slot = weapon_def(id).slot;
        slots_[index(slot)] = id;
        arsenal_[id].reset(states_[index(slot)]);
        if (make_active) {
            set_active(slot);
        }
    }

    // Removes the held gun (the knife and equipment stay) and switches to the best remaining slot.
    // Returns the dropped weapon with its ammo, or kNoWeapon when nothing can be dropped.
    WeaponId drop_active(WeaponState& dropped) {
        const WeaponId id = slots_[index(active_)];
        if (!is_valid_weapon(id) || active_ == WeaponSlot::melee ||
            active_ == WeaponSlot::equipment) {
            return kNoWeapon;
        }
        dropped = states_[index(active_)];
        slots_[index(active_)] = kNoWeapon;
        for (const WeaponSlot next : {WeaponSlot::primary, WeaponSlot::secondary,
                                      WeaponSlot::equipment, WeaponSlot::melee}) {
            if (select(next)) {
                break;
            }
        }
        return id;
    }
    [[nodiscard]] bool has(WeaponSlot slot) const {
        return slots_[index(slot)] != kNoWeapon;
    }
    // Picks up a dropped weapon into its (empty) slot with the ammo it had.
    void pick_up(WeaponId id, int ammo_in_mag, int reserve_ammo) {
        give(id, false);
        WeaponState& s = states_[index(weapon_def(id).slot)];
        s.ammo_in_mag = ammo_in_mag;
        s.reserve_ammo = reserve_ammo;
    }

    // Returns false when the slot is empty.
    bool select(WeaponSlot slot) {
        if (slots_[index(slot)] == kNoWeapon) {
            return false;
        }
        if (slot != active_) {
            state().reloading = false;
            set_active(slot);
        }
        return true;
    }

    // CS `lastinv` (quick switch): the slot held before the current one, if it still has a
    // weapon; otherwise the best other slot. Returns false when there is nothing else to hold.
    [[nodiscard]] bool last_slot(WeaponSlot& slot) const {
        if (previous_ != active_ && has(previous_)) {
            slot = previous_;
            return true;
        }
        for (const WeaponSlot next : {WeaponSlot::primary, WeaponSlot::secondary,
                                      WeaponSlot::equipment, WeaponSlot::melee}) {
            if (next != active_ && has(next)) {
                slot = next;
                return true;
            }
        }
        return false;
    }

    // Mirrors the authoritative inventory. A slot whose weapon changed gets a fresh state.
    void sync_from_server(WeaponId active, WeaponId primary, WeaponId secondary,
                          WeaponId equipment = kNoWeapon) {
        sync_slot(WeaponSlot::primary, primary);
        sync_slot(WeaponSlot::secondary, secondary);
        sync_slot(WeaponSlot::equipment, equipment);
        if (slots_[index(WeaponSlot::melee)] == kNoWeapon) {
            give(default_melee(team_), false);
        }
        if (is_valid_weapon(active)) {
            const WeaponSlot slot = weapon_def(active).slot;
            if (slots_[index(slot)] != active) {
                give(active, false);
                deploy_pending_ = true;
            }
            if (active_ != slot) {
                set_active(slot); // predict the server's draw time
            }
        }
    }

    // Refills every owned weapon (new round / respawn).
    void refill() {
        for (std::size_t i = 0; i < slots_.size(); ++i) {
            if (is_valid_weapon(slots_[i])) {
                arsenal_[slots_[i]].reset(states_[i]);
            }
        }
    }

    [[nodiscard]] WeaponId in(WeaponSlot slot) const {
        return slots_[index(slot)];
    }
    [[nodiscard]] WeaponSlot active_slot() const {
        return active_;
    }
    [[nodiscard]] WeaponId active_id() const {
        const WeaponId id = slots_[index(active_)];
        return is_valid_weapon(id) ? id : default_melee(team_);
    }
    [[nodiscard]] Weapon& weapon() {
        return arsenal_[active_id()];
    }
    [[nodiscard]] const Weapon& weapon() const {
        return arsenal_[active_id()];
    }
    [[nodiscard]] WeaponState& state() {
        return states_[index(active_)];
    }
    [[nodiscard]] const WeaponState& state() const {
        return states_[index(active_)];
    }
    // Advances every weapon; a weapon equipped since the last tick starts its draw now.
    void tick(double now) {
        if (deploy_pending_) {
            deploy_pending_ = false;
            weapon().deploy(state(), now);
        }
        for (std::size_t i = 0; i < slots_.size(); ++i) {
            if (is_valid_weapon(slots_[i])) {
                arsenal_[slots_[i]].tick(states_[i], now);
            }
        }
    }

  private:
    void set_active(WeaponSlot slot) {
        if (slot != active_) {
            previous_ = active_;
        }
        active_ = slot;
        deploy_pending_ = true;
    }

    [[nodiscard]] static constexpr std::size_t index(WeaponSlot slot) {
        return static_cast<std::size_t>(slot);
    }

    void sync_slot(WeaponSlot slot, WeaponId id) {
        if (slots_[index(slot)] == id) {
            return;
        }
        if (is_valid_weapon(id)) {
            give(id, false);
        } else {
            slots_[index(slot)] = kNoWeapon;
        }
    }

    std::vector<Weapon> arsenal_;
    std::array<WeaponId, static_cast<std::size_t>(WeaponSlot::count)> slots_{kNoWeapon, kNoWeapon,
                                                                             kNoWeapon, kNoWeapon};
    std::array<WeaponState, static_cast<std::size_t>(WeaponSlot::count)> states_{};
    uint8_t team_ = 2;
    WeaponSlot active_ = WeaponSlot::secondary;
    WeaponSlot previous_ = WeaponSlot::melee;
    bool deploy_pending_ = false; // equipped since the last tick(); the draw starts there
};

} // namespace ose::client
