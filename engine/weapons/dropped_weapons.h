#pragma once

#include "engine/weapons/weapon_catalog.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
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

    // Drops `weapon` at `eye` thrown along `yaw_degrees` (plus the thrower's velocity).
    const DroppedWeapon& drop(WeaponId weapon, int ammo_in_mag, int reserve_ammo,
                              const std::array<float, 3>& from, float yaw_degrees,
                              const std::array<float, 3>& carrier_velocity);
    // Gravity, floor contact with friction, ageing; removes expired weapons.
    void step(float dt, const Floor& floor);
    // Takes the nearest weapon within reach of `feet` that `wanted` accepts (e.g. a free slot).
    std::optional<DroppedWeapon> take_near(const std::array<float, 3>& feet,
                                           const std::function<bool(WeaponId)>& wanted);
    [[nodiscard]] const std::vector<DroppedWeapon>& items() const {
        return items_;
    }
    void clear() {
        items_.clear();
    }

  private:
    std::vector<DroppedWeapon> items_;
    uint16_t next_serial_ = 1;
};

} // namespace ose
