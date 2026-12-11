#pragma once

// Gameplay sound: owns the mixer, loads sounds and turns game events into positional audio.
// Sounds are generated at startup (engine/audio/sound_synth.h); drop assets/audio/<name>.wav
// to replace any of them.

#include "engine/audio/audio.h"
#include "engine/core/math.h"
#include "engine/weapons/weapon_def.h"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace ose::client {

class GameAudio {
  public:
    static constexpr std::uint32_t kLocalId = 0xFFFFFFFFu;
    static constexpr std::uint32_t kBotIdBase = 0x80000000u;

    void init();
    void shutdown() {
        ready_ = false;
        engine_.shutdown();
    }
    void set_volume(float master, bool muted);
    void set_listener(const Vec3& position, float yaw_degrees);

    void play(const std::string& name, float gain = 1.0f);
    // Sound at a world position; heard up to max_distance units away.
    void play_at(const std::string& name, const Vec3& position, float gain = 1.0f,
                 float max_distance = 3000.0f);

    // Plays shot_<weapon id> when that clip is loaded, otherwise the category synth.
    void shot(const WeaponDef& weapon, const Vec3& position, bool local);
    // Call every frame per moving character: footsteps when running (not walking/crouching),
    // a landing thud after a fall.
    void movement(std::uint32_t id, const Vec3& position, const Vec3& velocity, bool grounded,
                  bool ducking, float dt);
    // Remote players: a drop in the magazine of the same weapon means they fired.
    // Returns true when that drop means a shot (callers draw its flash and impact).
    bool remote_ammo(std::uint32_t id, std::uint8_t weapon, std::uint16_t ammo,
                     const Vec3& position, bool audible = true);

  private:
    struct Track {
        float stride = 0.0f;
        bool grounded = true;
        float fall_speed = 0.0f;
        int step = 0;
        std::uint8_t weapon = 0xFF;
        std::uint16_t ammo = 0;
    };

    AudioEngine engine_;
    bool ready_ = false;
    Vec3 listener_{};
    Vec3 right_{1.0f, 0.0f, 0.0f};
    std::unordered_map<std::uint32_t, Track> tracks_;
};

} // namespace ose::client
