#include "game/client/game_audio.h"

#include "engine/audio/sound_synth.h"
#include "engine/audio/spatial.h"
#include "engine/core/log.h"
#include "engine/weapons/weapon_catalog.h"

#include <cmath>
#include <filesystem>

namespace ose::client {
namespace {

constexpr float kStepStride = 78.0f;      // units between footsteps while running
constexpr float kSilentSpeed = 140.0f;    // walking (Shift) and crouching are silent
constexpr float kFootstepRange = 1100.0f; // how far enemy footsteps carry
constexpr float kGunshotRange = 4500.0f;

} // namespace

void GameAudio::init() {
    std::string error;
    if (!engine_.init(error)) {
        log::warn("Audio disabled: {}", error);
        return;
    }
    int overrides = 0;
    for (audio::SynthClip& clip : audio::synthesize_default_sounds()) {
        const std::string wav = "assets/audio/" + clip.name + ".wav";
        std::error_code ec;
        if (std::filesystem::exists(wav, ec) && engine_.load_clip(clip.name, wav, error)) {
            ++overrides;
            continue;
        }
        engine_.add_clip(clip.name, std::move(clip.samples));
    }
    for (const WeaponDef& weapon : weapon_catalog()) {
        if (weapon.melee) {
            continue;
        }
        const std::string name = "shot_" + weapon.id;
        const std::string wav = "assets/audio/" + name + ".wav";
        std::error_code ec;
        if (std::filesystem::exists(wav, ec) && engine_.load_clip(name, wav, error)) {
            ++overrides;
            continue;
        }
        engine_.add_clip(name, audio::synthesize_weapon_shot(weapon.id));
    }
    ready_ = true;
    log::info("Audio: sounds ready ({} from assets/audio)", overrides);
}

void GameAudio::set_volume(float master, bool muted) {
    engine_.set_master_volume(master);
    engine_.set_muted(muted);
}

void GameAudio::set_listener(const Vec3& position, float yaw_degrees) {
    listener_ = position;
    const float yaw = yaw_degrees * 0.0174532925f;
    // Forward is (cos, sin); right-hand side in a Z-up world is (sin, -cos).
    right_ = {std::sin(yaw), -std::cos(yaw), 0.0f};
}

void GameAudio::play(const std::string& name, float gain) {
    if (ready_) {
        engine_.play(name, gain);
    }
}

void GameAudio::play_at(const std::string& name, const Vec3& position, float gain,
                        float max_distance) {
    if (!ready_) {
        return;
    }
    const audio::Spatial s = audio::spatialize(listener_, right_, position, 120.0f, max_distance);
    if (s.gain * gain > 0.002f) {
        engine_.play(name, s.gain * gain, s.pan, s.lowpass_hz);
    }
}

void GameAudio::shot(const WeaponDef& weapon, const Vec3& position, bool local) {
    if (weapon.melee) {
        return;
    }
    std::string name = "shot_" + weapon.id;
    if (!engine_.has_clip(name)) {
        switch (weapon.category) {
        case WeaponCategory::pistol:
            name = "shot_pistol";
            break;
        case WeaponCategory::smg:
            name = "shot_smg";
            break;
        case WeaponCategory::shotgun:
            name = "shot_shotgun";
            break;
        case WeaponCategory::heavy:
            name = "shot_heavy";
            break;
        case WeaponCategory::sniper:
            name = "shot_sniper";
            break;
        case WeaponCategory::equipment:
            name = "shot_pistol";
            break;
        case WeaponCategory::rifle:
        case WeaponCategory::melee:
        case WeaponCategory::count:
            name = "shot_rifle";
            break;
        }
    }
    if (local) {
        play(name, 0.55f);
    } else {
        play_at(name, position, 0.9f, kGunshotRange);
    }
}

void GameAudio::movement(std::uint32_t id, const Vec3& position, const Vec3& velocity,
                         bool grounded, bool ducking, float dt) {
    Track& track = tracks_[id];
    const bool local = id == kLocalId;
    const float gain = local ? 0.30f : 0.85f;
    if (grounded && !track.grounded && track.fall_speed > 350.0f) {
        const float impact = std::min(1.0f, track.fall_speed / 700.0f);
        local ? play("land", gain * impact * 1.6f)
              : play_at("land", position, gain * impact, kFootstepRange);
        track.stride = 0.0f;
    }
    track.grounded = grounded;
    track.fall_speed = grounded ? 0.0f : std::max(0.0f, -velocity.z);
    const float speed = std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y);
    if (!grounded || ducking || speed < kSilentSpeed) {
        return;
    }
    // Movement is reported per frame; integrate distance travelled.
    track.stride += speed * dt;
    if (track.stride < kStepStride) {
        return;
    }
    track.stride = 0.0f;
    track.step = (track.step + 1) % 4;
    const std::string name = "footstep_" + std::to_string(track.step + 1);
    local ? play(name, gain) : play_at(name, position, gain, kFootstepRange);
}

bool GameAudio::remote_ammo(std::uint32_t id, std::uint8_t weapon, std::uint16_t ammo,
                            const Vec3& position) {
    Track& track = tracks_[id];
    const bool fired = weapon == track.weapon && ammo < track.ammo && is_valid_weapon(weapon);
    if (fired) {
        shot(weapon_def(weapon), position, false);
    }
    track.weapon = weapon;
    track.ammo = ammo;
    return fired;
}

} // namespace ose::client
