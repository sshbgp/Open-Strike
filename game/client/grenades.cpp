#include "game/client/grenades.h"

#include "game/client/effects.h"
#include "game/client/game_audio.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace ose::client {
namespace {

constexpr float kStep = 1.0f / 128.0f;

// Fixed pseudo-random offsets so each smoke puff stays in place (no flicker).
float hash01(int i, int salt) {
    std::uint32_t x =
        static_cast<std::uint32_t>(i) * 747796405u + static_cast<std::uint32_t>(salt) * 2891336453u;
    x ^= x >> 16u;
    x *= 2246822519u;
    x ^= x >> 13u;
    return static_cast<float>(x & 0xFFFFu) / 65535.0f;
}

} // namespace

void GrenadeSystem::press_slot() {
    if (!equipped) {
        equipped = true;
        return;
    }
    selected = static_cast<GrenadeType>((static_cast<int>(selected) + 1) %
                                        static_cast<int>(GrenadeType::count));
}

bool GrenadeSystem::try_throw(double now, const Vec3& eye, const Vec3& forward,
                              const Vec3& velocity, GameAudio& audio) {
    if (!equipped || now < next_throw_) {
        return false;
    }
    next_throw_ = now + kThrowCooldownSeconds;
    flying_.push_back(throw_grenade(selected, eye, forward, velocity));
    audio.play("grenade_throw", 0.5f);
    return true;
}

bool GrenadeSystem::start_network_throw(double now, GameAudio& audio) {
    if (!equipped || now < next_throw_) {
        return false;
    }
    next_throw_ = now + kThrowCooldownSeconds;
    next_attack_ = now + kThrowRecoverySeconds;
    audio.play("grenade_throw", 0.5f);
    return true;
}

void GrenadeSystem::sync_network(const std::vector<net::GrenadeSnapshot>& snapshot,
                                 GameAudio& audio,
                                 const std::vector<net::SmokeHoleSnapshot>& holes) {
    networked_ = true;
    holes_ = holes;
    const auto listed = [&snapshot](uint16_t id) {
        return std::ranges::any_of(snapshot,
                                   [id](const net::GrenadeSnapshot& g) { return g.id == id; });
    };
    flying_.clear();
    std::erase_if(clouds_, [&listed](const Cloud& c) { return !listed(c.id); });
    std::erase_if(announced_, [&listed](uint16_t id) { return !listed(id); });
    for (const net::GrenadeSnapshot& g : snapshot) {
        const auto type = static_cast<GrenadeType>(g.type);
        if (g.state == net::GrenadeState::flying || g.state == net::GrenadeState::burning ||
            g.state == net::GrenadeState::decoying) {
            Grenade shown;
            shown.type = type;
            shown.position = g.position;
            flying_.push_back(shown);
            if (g.state == net::GrenadeState::flying) {
                continue;
            }
        }
        if (std::ranges::find(announced_, g.id) != announced_.end()) {
            continue;
        }
        announced_.push_back(g.id);
        switch (type) {
        case GrenadeType::he:
            audio.play_at("he_explode", g.position, 1.0f, 5000.0f);
            blasts_.push_back({g.position});
            break;
        case GrenadeType::flash:
            audio.play_at("flash_bang", g.position, 1.0f, 4000.0f);
            break;
        case GrenadeType::smoke:
            audio.play_at("smoke_pop", g.position, 0.8f, 2500.0f);
            clouds_.push_back({g.position + Vec3{0.0f, 0.0f, 40.0f}, 0.0f, g.id});
            break;
        case GrenadeType::molotov:
        case GrenadeType::incendiary:
            audio.play_at("he_explode", g.position, 0.7f, 2500.0f);
            break;
        case GrenadeType::decoy:
            audio.play_at("shot_pistol", g.position, 0.5f, 1800.0f);
            break;
        case GrenadeType::count:
            break;
        }
    }
}

std::vector<Detonation> GrenadeSystem::update(float dt, const CollisionWorld& world,
                                              GameAudio& audio) {
    std::vector<Detonation> detonations;
    for (Grenade& grenade : networked_ ? std::span<Grenade>{} : std::span<Grenade>{flying_}) {
        // Fixed sub-steps keep bounces identical at any frame rate.
        for (float left = dt; left > 0.0f; left -= kStep) {
            const bool popped = step_grenade(grenade, std::min(left, kStep), world);
            if (grenade.bounces > 0 && length(grenade.velocity) > 60.0f) {
                audio.play_at("grenade_bounce", grenade.position, 0.6f, 1500.0f);
            }
            if (popped) {
                detonations.push_back({grenade.type, grenade.position});
                switch (grenade.type) {
                case GrenadeType::he:
                    audio.play_at("he_explode", grenade.position, 1.0f, 5000.0f);
                    blasts_.push_back({grenade.position});
                    break;
                case GrenadeType::flash:
                    audio.play_at("flash_bang", grenade.position, 1.0f, 4000.0f);
                    break;
                case GrenadeType::smoke:
                    audio.play_at("smoke_pop", grenade.position, 0.8f, 2500.0f);
                    clouds_.push_back({grenade.position + Vec3{0.0f, 0.0f, 40.0f}});
                    break;
                case GrenadeType::molotov:
                case GrenadeType::incendiary:
                    audio.play_at("he_explode", grenade.position, 0.7f, 2500.0f);
                    break;
                case GrenadeType::decoy:
                    audio.play_at("shot_pistol", grenade.position, 0.5f, 1800.0f);
                    break;
                case GrenadeType::count:
                    break;
                }
                break;
            }
        }
    }
    std::erase_if(flying_, [](const Grenade& g) { return g.detonated; });
    for (Cloud& cloud : clouds_) {
        cloud.age += dt;
    }
    std::erase_if(clouds_, [](const Cloud& c) { return c.age > kSmokeDuration; });
    for (Blast& blast : blasts_) {
        blast.age += dt;
    }
    std::erase_if(blasts_, [](const Blast& b) { return b.age > 0.6f; });
    if (flash_hold_ > 0.0f) {
        flash_hold_ -= dt;
    } else {
        flash = std::max(0.0f, flash - dt * 0.45f);
    }
    return detonations;
}

void GrenadeSystem::blind(float strength) {
    if (strength <= 0.02f) {
        return;
    }
    flash = std::max(flash, strength);
    flash_hold_ = std::max(flash_hold_, strength * 1.8f); // full flash ~2 s, then ~2 s fade
}

void GrenadeSystem::clear() {
    flying_.clear();
    clouds_.clear();
    blasts_.clear();
    flash = 0.0f;
    flash_hold_ = 0.0f;
    equipped = false;
    networked_ = false;
    announced_.clear();
}

std::vector<Vec3> GrenadeSystem::smoke_centres() const {
    std::vector<Vec3> centres;
    for (const Cloud& cloud : clouds_) {
        // Still blooming or dissipating clouds do not fully block sight yet/any more.
        if (cloud.age > kSmokeBloomSeconds && cloud.age < kSmokeDuration - kSmokeFadeSeconds) {
            centres.push_back(cloud.position);
        }
    }
    return centres;
}

void GrenadeSystem::append_render(RenderMesh& mesh, const Vec3& right, const Vec3& up) const {
    for (const Grenade& grenade : flying_) {
        const bool fire_grenade =
            grenade.type == GrenadeType::molotov || grenade.type == GrenadeType::incendiary;
        const Vec3 color = grenade.type == GrenadeType::he      ? Vec3{0.22f, 0.30f, 0.16f}
                           : grenade.type == GrenadeType::flash ? Vec3{0.55f, 0.58f, 0.62f}
                           : fire_grenade                       ? Vec3{0.85f, 0.28f, 0.08f}
                           : grenade.type == GrenadeType::decoy ? Vec3{0.75f, 0.65f, 0.15f}
                                                                : Vec3{0.30f, 0.34f, 0.40f};
        append_effect_quad(mesh, grenade.position, right, up, color, 2.6f);
    }
    // Smoke: a dense ball of camera-facing puffs. It blooms in ~0.8 s, holds, then thins out.
    constexpr int kPuffs = 56;
    for (std::size_t c = 0; c < clouds_.size(); ++c) {
        const Cloud& cloud = clouds_[c];
        const float bloom = std::min(1.0f, cloud.age / 0.8f);
        const float fade = std::clamp((kSmokeDuration - cloud.age) / 2.0f, 0.0f, 1.0f);
        const float radius = kSmokeRadius * (0.35f + 0.65f * bloom);
        for (int i = 0; i < kPuffs; ++i) {
            const int salt = static_cast<int>(c) * 131;
            const float theta = hash01(i, salt + 1) * 6.2831853f;
            const float z = hash01(i, salt + 2) * 1.6f - 0.7f; // flatter on top, sits on the floor
            const float r = std::sqrt(hash01(i, salt + 3)) * radius * 0.85f;
            const float swirl = cloud.age * 0.08f * (hash01(i, salt + 4) - 0.5f);
            const Vec3 offset{std::cos(theta + swirl) * r, std::sin(theta + swirl) * r,
                              z * radius * 0.55f};
            // Lower puffs slightly darker: reads as volume. Values are before lighting.
            const float shade =
                (0.30f + hash01(i, salt + 5) * 0.06f) * (0.85f + 0.15f * (z + 0.7f) / 1.6f);
            const float size = (38.0f + hash01(i, salt + 6) * 26.0f) * (0.4f + 0.6f * bloom) * fade;
            const Vec3 puff = cloud.position + offset;
            const bool cut =
                std::ranges::any_of(holes_, [&puff](const net::SmokeHoleSnapshot& hole) {
                    return length(puff - hole.position) < hole.radius;
                });
            if (size > 1.0f && !cut) {
                append_effect_puff(mesh, cloud.position + offset, right, up,
                                   Vec3{shade, shade, shade * 1.03f}, size);
            }
        }
    }
    for (const Blast& blast : blasts_) {
        const float t = blast.age / 0.6f;
        const float glow = (1.0f - t) * (1.0f - t);
        append_effect_quad(mesh, blast.position + Vec3{0.0f, 0.0f, 20.0f}, right, up,
                           Vec3{4.0f, 2.2f, 0.7f} * glow, 30.0f + 90.0f * t);
        append_effect_quad(mesh, blast.position + Vec3{0.0f, 0.0f, 40.0f + 60.0f * t}, right, up,
                           Vec3{0.18f, 0.17f, 0.16f} * (1.0f - t), 50.0f + 80.0f * t);
    }
}

} // namespace ose::client
