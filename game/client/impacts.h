#pragma once
// Bullet impact presentation: where a shot meets the world, the bullet-hole decals it leaves and
// short-lived muzzle flashes. Pure data (no renderer), so it is unit-tested; effects.cpp turns it
// into geometry. Gameplay never reads any of it.

#include "engine/collision/collision.h"
#include "engine/core/math.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ose::client {

struct SurfaceHit {
    bool hit = false;
    float distance = 0.0f;
    Vec3 position{};
    Vec3 normal{0.0f, 0.0f, 1.0f};
};

// Nearest world surface along a normalized ray: boxes, slopes, convex brushes and the ground.
[[nodiscard]] SurfaceHit trace_surface(const CollisionWorld& world, const Vec3& origin,
                                       const Vec3& direction, float max_distance);

struct BulletDecal {
    Vec3 position{};
    Vec3 normal{0.0f, 0.0f, 1.0f};
    float radius = 1.5f;
    float spin = 0.0f; // radians, so holes do not all look the same
    double time = 0.0;
};

// Fixed-size ring of bullet holes (r_decals): the oldest is replaced when full. A hole within a
// quarter radius of an existing one replaces it instead of stacking (no z-fighting piles).
class DecalBuffer {
  public:
    void set_capacity(std::size_t capacity);
    [[nodiscard]] std::size_t capacity() const {
        return capacity_;
    }
    void add(const SurfaceHit& surface, float radius, double now);
    void clear() {
        decals_.clear();
        next_ = 0;
    }
    [[nodiscard]] const std::vector<BulletDecal>& decals() const {
        return decals_;
    }

  private:
    std::vector<BulletDecal> decals_;
    std::size_t capacity_ = 256;
    std::size_t next_ = 0;
};

// Hole size by weapon damage: pistols small, snipers big.
[[nodiscard]] float decal_radius_for_damage(int damage);

struct MuzzleFlash {
    Vec3 position{};
    Vec3 forward{1.0f, 0.0f, 0.0f};
    float size = 6.0f;
    float spin = 0.0f;
    double time = 0.0;
    bool first_person = false;
};

inline constexpr double kMuzzleFlashSeconds = 0.05;

// Muzzle point for a first-person shot: ahead of the eye, right and below like a held gun.
[[nodiscard]] Vec3 first_person_muzzle(const Vec3& eye, const Vec3& forward, const Vec3& right,
                                       const Vec3& up);

} // namespace ose::client
