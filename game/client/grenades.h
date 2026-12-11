#pragma once

// Client-side grenades (local play): equip/cycle, throw, flight, smoke clouds, explosions
// and the flash white-out. Gameplay effects of a detonation (damage, blinding bots) are
// applied by main(), which owns the players and bots.

#include "engine/networking/protocol.h"
#include "engine/renderer/renderer.h"
#include "engine/weapons/grenade.h"

#include <vector>

namespace ose::client {

class GameAudio;

struct Detonation {
    GrenadeType type;
    Vec3 position;
};

class GrenadeSystem {
  public:
    bool equipped = false;
    GrenadeType selected = GrenadeType::he;
    float flash = 0.0f; // 0..1 current white-out for the local player

    // Key 4: first press equips, further presses cycle HE -> Flash -> Smoke.
    void press_slot();
    // Returns true if a grenade was thrown (respects a short re-throw delay).
    bool try_throw(double now, const Vec3& eye, const Vec3& forward, const Vec3& velocity,
                   GameAudio& audio);
    // Moves grenades, ages clouds/effects, plays sounds; returns this frame's detonations.
    std::vector<Detonation> update(float dt, const CollisionWorld& world, GameAudio& audio);
    // Online: the server simulates grenades. Mirrors its latest list (positions, explosions,
    // smoke clouds) and plays the sounds; nothing is simulated locally.
    void sync_network(const std::vector<net::GrenadeSnapshot>& snapshot, GameAudio& audio,
                      const std::vector<net::SmokeHoleSnapshot>& holes = {});
    // Online throw: plays the throw and starts the local cooldowns; the server decides the rest.
    bool start_network_throw(double now, GameAudio& audio);
    // False shortly after a throw (the server rejects gun fire then too).
    [[nodiscard]] bool attack_ready(double now) const {
        return now >= next_attack_;
    }
    void blind(float strength); // adds a white-out (0..1)
    void clear();

    [[nodiscard]] std::vector<Vec3> smoke_centres() const;
    void append_render(RenderMesh& mesh, const Vec3& camera_right, const Vec3& camera_up) const;

  private:
    struct Cloud {
        Vec3 position;
        float age = 0.0f;
        uint16_t id = 0; // server grenade id (online)
    };
    struct Blast {
        Vec3 position;
        float age = 0.0f;
    };
    std::vector<Grenade> flying_;
    std::vector<Cloud> clouds_;
    std::vector<net::SmokeHoleSnapshot> holes_; // gaps cut out of the drawn smoke
    std::vector<Blast> blasts_;
    double next_throw_ = 0.0;
    double next_attack_ = 0.0;
    bool networked_ = false;
    std::vector<uint16_t> announced_; // server grenades whose detonation was already shown
    float flash_hold_ = 0.0f;         // seconds of full white before fading
};

} // namespace ose::client
