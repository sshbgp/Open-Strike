#pragma once

#include "engine/weapons/weapon_catalog.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace ose {

// Weapons lying in the world (dropped by a player or a dead body). Shared by the offline
// client and the authoritative server: positions in world units (Z up), ammo kept as dropped.
struct DroppedWeapon {
    uint16_t serial = 0; // stable id for snapshots
    WeaponId weapon = kNoWeapon;
    int ammo_in_mag = 0;
    int reserve_ammo = 0;
    std::array<float, 3> position{};
    std::array<float, 3> velocity{};
    float yaw_degrees = 0.0f;
    float age = 0.0f;
    bool resting = false;
};

class DroppedWeapons {
  public:
    static constexpr std::size_t kMaxDropped = 32;      // oldest goes first past this
    static constexpr float kLifetimeSeconds = 120.0f;   // then it disappears
    static constexpr float kPickupRadius = 48.0f;       // units, from the player's feet
    static constexpr float kPickupDelaySeconds = 0.75f; // the dropper can't instantly re-grab it
    static constexpr float kThrowSpeed = 260.0f;        // units/s forward when thrown

    using Floor = std::function<float(float x, float y, float z)>;
    using Wanted = std::function<bool(WeaponId)>;

    DroppedWeapons();

    // Drops `weapon` at `eye` thrown along `yaw_degrees` (plus the thrower's velocity).
    const DroppedWeapon& drop(WeaponId weapon, int ammo_in_mag, int reserve_ammo,
                              const std::array<float, 3>& from, float yaw_degrees,
                              const std::array<float, 3>& carrier_velocity);
    // Gravity, floor contact with friction, ageing; removes expired weapons.
    template <typename FloorFn> void step(float dt, FloorFn&& floor) {
        using Function = std::remove_reference_t<FloorFn>;
        if constexpr (std::is_pointer_v<std::remove_cvref_t<FloorFn>> ||
                      std::is_same_v<std::remove_cvref_t<FloorFn>, Floor>) {
            if (!static_cast<bool>(floor)) {
                step_impl(dt, nullptr, nullptr);
                return;
            }
        }
        step_impl(dt, const_cast<void*>(static_cast<const void*>(&floor)),
                  [](void* context, float x, float y, float z) {
                      return (*static_cast<Function*>(context))(x, y, z);
                  });
    }
    void step(float dt, std::nullptr_t) {
        step_impl(dt, nullptr, nullptr);
    }
    // Takes the nearest weapon within reach of `feet` that `wanted` accepts (e.g. a free slot).
    template <typename WantedFn>
    std::optional<DroppedWeapon> take_near(const std::array<float, 3>& feet, WantedFn&& wanted) {
        using Function = std::remove_reference_t<WantedFn>;
        return take_near_impl(
            feet, const_cast<void*>(static_cast<const void*>(&wanted)),
            [](void* context, WeaponId weapon) {
                auto& function = *static_cast<Function*>(context);
                if constexpr (std::is_pointer_v<std::remove_cvref_t<WantedFn>> ||
                              std::is_same_v<std::remove_cvref_t<WantedFn>, Wanted>) {
                    if (!static_cast<bool>(function)) {
                        return true;
                    }
                }
                return function(weapon);
            });
    }
    std::optional<DroppedWeapon> take_near(const std::array<float, 3>& feet, std::nullptr_t) {
        return take_near_impl(feet, nullptr, nullptr);
    }
    [[nodiscard]] const std::vector<DroppedWeapon>& items() const {
        return items_;
    }
    void clear() {
        items_.clear();
    }

  private:
    using FloorCallback = float (*)(void*, float, float, float);
    using WantedCallback = bool (*)(void*, WeaponId);
    void step_impl(float dt, void* context, FloorCallback floor);
    std::optional<DroppedWeapon> take_near_impl(const std::array<float, 3>& feet, void* context,
                                                WantedCallback wanted);

    std::vector<DroppedWeapon> items_;
    uint16_t next_serial_ = 1;
};

} // namespace ose
