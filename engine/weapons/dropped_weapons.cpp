#include "engine/weapons/dropped_weapons.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ose {
namespace {
constexpr float kGravity = 800.0f;
constexpr float kRestHeight = 2.0f; // the model lies on its side, centre ~2 units up
} // namespace

DroppedWeapons::DroppedWeapons() {
    items_.reserve(kMaxDropped);
}

const DroppedWeapon& DroppedWeapons::drop(WeaponId weapon, int ammo_in_mag, int reserve_ammo,
                                          const std::array<float, 3>& from, float yaw_degrees,
                                          const std::array<float, 3>& carrier_velocity) {
    if (items_.size() >= kMaxDropped) {
        items_.erase(items_.begin());
    }
    const float yaw = yaw_degrees * std::numbers::pi_v<float> / 180.0f;
    DroppedWeapon item;
    item.serial = next_serial_++;
    if (next_serial_ == 0) {
        next_serial_ = 1;
    }
    item.weapon = weapon;
    item.ammo_in_mag = std::max(0, ammo_in_mag);
    item.reserve_ammo = std::max(0, reserve_ammo);
    item.position = from;
    item.velocity = {carrier_velocity[0] + std::cos(yaw) * kThrowSpeed,
                     carrier_velocity[1] + std::sin(yaw) * kThrowSpeed,
                     carrier_velocity[2] + 120.0f};
    item.yaw_degrees = yaw_degrees + 90.0f; // lands across the throw direction
    items_.push_back(item);
    return items_.back();
}

void DroppedWeapons::step_impl(float dt, void* context, FloorCallback floor) {
    dt = std::clamp(dt, 0.0f, 0.1f);
    for (DroppedWeapon& item : items_) {
        item.age += dt;
        if (item.resting) {
            continue;
        }
        item.velocity[2] -= kGravity * dt;
        for (int i = 0; i < 3; ++i) {
            item.position[static_cast<std::size_t>(i)] +=
                item.velocity[static_cast<std::size_t>(i)] * dt;
        }
        item.yaw_degrees +=
            220.0f * dt * std::min(1.0f, std::hypot(item.velocity[0], item.velocity[1]) / 200.0f);
        const float ground =
            (floor ? floor(context, item.position[0], item.position[1], item.position[2] + 16.0f)
                   : 0.0f) +
            kRestHeight;
        if (item.position[2] <= ground) {
            item.position[2] = ground;
            item.velocity[2] = 0.0f;
            item.velocity[0] *= 0.6f; // ground friction per contact step
            item.velocity[1] *= 0.6f;
            if (std::hypot(item.velocity[0], item.velocity[1]) < 5.0f) {
                item.resting = true;
            }
        }
    }
    std::erase_if(items_, [](const DroppedWeapon& item) { return item.age > kLifetimeSeconds; });
}

std::optional<DroppedWeapon> DroppedWeapons::take_near_impl(const std::array<float, 3>& feet,
                                                            void* context, WantedCallback wanted) {
    auto best = items_.end();
    float best_distance = kPickupRadius;
    for (auto it = items_.begin(); it != items_.end(); ++it) {
        if (it->age < kPickupDelaySeconds || (wanted != nullptr && !wanted(context, it->weapon))) {
            continue;
        }
        const float d = std::hypot(it->position[0] - feet[0], it->position[1] - feet[1],
                                   (it->position[2] - feet[2]) * 0.5f);
        if (d <= best_distance) {
            best_distance = d;
            best = it;
        }
    }
    if (best == items_.end()) {
        return std::nullopt;
    }
    DroppedWeapon taken = *best;
    items_.erase(best);
    return taken;
}

} // namespace ose
