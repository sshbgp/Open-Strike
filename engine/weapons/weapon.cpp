#include "engine/weapons/weapon.h"

#include "engine/core/random.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ose {
namespace {

// Standing accuracy holds up to this fraction of the weapon's max speed. Moving inaccuracy then
// rises and is full at kFullInaccuracySpeedFraction. Running (above walking pace) uses a harsh
// curve, so a run is inaccurate almost at once; walking keeps the gentle linear rise (CS feel).
constexpr float kAccurateSpeedFraction = 0.34f;
constexpr float kFullInaccuracySpeedFraction = 0.95f;
constexpr float kWalkSpeedFraction = 0.52f * 1.05f; // the server has no walk button, so infer it
constexpr float kRunningCurveExponent = 0.25f;

[[nodiscard]] float move_toward_zero(float value, float amount) {
    if (std::abs(value) <= amount) {
        return 0.0f;
    }
    return value - (value > 0.0f ? amount : -amount);
}

} // namespace

float movement_inaccuracy_fraction(float speed_ratio) {
    const float linear = std::clamp((speed_ratio - kAccurateSpeedFraction) /
                                        (kFullInaccuracySpeedFraction - kAccurateSpeedFraction),
                                    0.0f, 1.0f);
    return speed_ratio <= kWalkSpeedFraction ? linear : std::pow(linear, kRunningCurveExponent);
}

Vec3 rotate_direction(const Vec3& direction, float yaw_degrees, float pitch_degrees) {
    const Vec3 dir = normalized(direction);
    if (length_squared(dir) < kEpsilon) {
        return dir;
    }

    const float yaw = yaw_degrees * (kPi / 180.0f);
    const float cy = std::cos(yaw);
    const float sy = std::sin(yaw);
    const Vec3 yawed{dir.x * cy - dir.y * sy, dir.x * sy + dir.y * cy, dir.z};

    // Horizontal right axis for the yawed direction.
    Vec3 right = normalized_2d({yawed.y, -yawed.x, 0.0f});
    if (length_squared_2d(right) < kEpsilon) {
        right = {0.0f, 1.0f, 0.0f};
    }

    Vec3 up = cross(right, yawed);
    up = normalized(up);
    if (length_squared(up) < kEpsilon) {
        up = {0.0f, 0.0f, 1.0f};
    }

    const float pitch = pitch_degrees * (kPi / 180.0f);
    const float cp = std::cos(pitch);
    const float sp = std::sin(pitch);

    return normalized(yawed * cp + up * sp);
}

Weapon::Weapon(WeaponDef def) : def_(std::move(def)) {}

void Weapon::reset(WeaponState& state) const {
    state = WeaponState{};
    state.ammo_in_mag = def_.magazine;
    state.reserve_ammo = def_.reserve;
}

void Weapon::tick(WeaponState& state, double now_seconds) {
    double dt = now_seconds - state.last_tick_time;
    if (dt < 0.0) {
        dt = 0.0;
    }
    const double previous_tick = state.last_tick_time;
    state.last_tick_time = now_seconds;
    const float fdt = static_cast<float>(dt);

    if (state.reloading && now_seconds >= state.reload_end_time) {
        const int needed = def_.magazine - state.ammo_in_mag;
        const int taken = std::min(needed, state.reserve_ammo);
        state.ammo_in_mag += taken;
        state.reserve_ammo -= taken;
        state.reloading = false;
    }

    state.current_spread =
        std::max(0.0f, state.current_spread - def_.spread_recovery_per_second * fdt);

    // Aim only settles once firing stops: recovery starts one fire interval after the last shot.
    const double settle_from = std::max(previous_tick, state.last_shot_time + fire_interval());
    const float recoil_recovery = def_.recoil_recovery_per_second *
                                  static_cast<float>(std::max(0.0, now_seconds - settle_from));
    const float kick_before = std::abs(state.recoil_yaw) + std::abs(state.recoil_pitch);
    state.recoil_yaw = move_toward_zero(state.recoil_yaw, recoil_recovery);
    state.recoil_pitch = move_toward_zero(state.recoil_pitch, recoil_recovery);
    // The pattern position recovers with the aim: half-recovered aim resumes mid-pattern.
    const float kick_after = std::abs(state.recoil_yaw) + std::abs(state.recoil_pitch);
    if (kick_after < kick_before && state.shot_in_burst > 0) {
        // The small bias stops float error rounding an unchanged index up by one.
        state.shot_in_burst = static_cast<int>(std::ceil(
            static_cast<float>(state.shot_in_burst) * (kick_after / kick_before) - 1.0e-4f));
    }
    // Settled aim (or a zero first kick) and a 0.25 s pause: the next shot is a first shot.
    // Backstop for weapons that never recover (recovery 0): a 1 s pause also restarts it.
    const double since_shot = now_seconds - state.last_shot_time;
    if ((kick_after == 0.0f && since_shot > fire_interval() + 0.25) ||
        since_shot > fire_interval() + 1.0) {
        state.shot_in_burst = 0;
    }
}

void Weapon::deploy(WeaponState& state, double now_seconds) const {
    state.reloading = false;
    state.next_fire_time =
        std::max(state.next_fire_time, now_seconds + static_cast<double>(def_.deploy_seconds));
}

bool Weapon::start_reload(WeaponState& state, double now_seconds) {
    if (def_.melee || state.reloading || state.ammo_in_mag >= def_.magazine ||
        state.reserve_ammo <= 0) {
        return false;
    }
    state.reloading = true;
    state.reload_end_time = now_seconds + static_cast<double>(def_.reload_seconds);
    return true;
}

constexpr float kUnscopedInaccuracyDegrees = 4.0f;

bool Weapon::try_fire(WeaponState& state, double now_seconds, const FireContext& context,
                      ShotEvent& event) {
    if (!def_.automatic && !context.trigger_pressed) {
        return false;
    }
    if (now_seconds + 1.0e-9 < state.next_fire_time) {
        return false;
    }
    if (!def_.melee && (state.reloading || state.ammo_in_mag <= 0)) {
        return false;
    }

    const float max_speed = std::max(def_.move_speed, 1.0f);
    const float speed_ratio = std::clamp(context.horizontal_speed / max_speed, 0.0f, 1.0f);
    const float speed_fraction = movement_inaccuracy_fraction(speed_ratio);
    float spread =
        def_.first_shot_spread + state.current_spread + def_.moving_inaccuracy * speed_fraction;
    if (!context.grounded) {
        spread += def_.jumping_inaccuracy;
    } else if (context.seconds_since_land >= 0.0f &&
               context.seconds_since_land < kLandingPenaltySeconds) {
        // Touchdown is as inaccurate as being in the air, then it fades. It does not stack
        // on the airborne penalty, and there is no ladder to add a second one.
        const float remain = 1.0f - context.seconds_since_land / kLandingPenaltySeconds;
        spread += def_.jumping_inaccuracy * remain;
    }
    if (context.crouched) {
        spread *= def_.crouch_accuracy_multiplier;
    }
    spread = std::min(spread, def_.max_spread + def_.jumping_inaccuracy);
    if (def_.zoom_fov > 0.0f && !context.scoped) {
        spread +=
            kUnscopedInaccuracyDegrees; // no-scope shots: snipers are only precise in the scope
    }

    RecoilSample recoil{};
    if (!def_.recoil_pattern.empty()) {
        // Past the end of the pattern the last kick repeats; it never restarts at shot 1.
        const auto index =
            std::min(static_cast<std::size_t>(state.shot_in_burst), def_.recoil_pattern.size() - 1);
        recoil = def_.recoil_pattern[index];
    }
    state.recoil_yaw += recoil.yaw_degrees;
    state.recoil_pitch += recoil.pitch_degrees;

    const uint64_t seed =
        context.rng_seed ^ (state.shots_fired * 0x9E3779B97F4A7C15ULL) ^ 0xD1B54A32D192ED03ULL;
    Rng rng{seed};
    const float angle = rng.next_float() * 2.0f * kPi;
    const float radius = std::sqrt(rng.next_float()) * spread;
    const float spread_yaw = radius * std::cos(angle);
    const float spread_pitch = radius * std::sin(angle);

    const float yaw_offset = state.recoil_yaw + spread_yaw;
    const float pitch_offset = state.recoil_pitch + spread_pitch;

    event = ShotEvent{};
    event.shot_index = state.shots_fired;
    event.time = now_seconds;
    event.origin = context.origin;
    event.direction = rotate_direction(context.direction, yaw_offset, pitch_offset);
    event.spread_degrees = spread;
    event.recoil_yaw_degrees = state.recoil_yaw;
    event.recoil_pitch_degrees = state.recoil_pitch;
    event.seed = seed;

    if (!def_.melee) {
        --state.ammo_in_mag;
    }
    event.ammo_after = state.ammo_in_mag;
    ++state.shots_fired;
    ++state.shot_in_burst;
    state.current_spread = std::min(state.current_spread + def_.spread_per_shot, def_.max_spread);
    state.next_fire_time = now_seconds + fire_interval();
    state.last_shot_time = now_seconds;
    return true;
}

std::vector<Vec3> Weapon::pellet_directions(const ShotEvent& event) const {
    const int pellets = std::max(def_.pellets, 1);
    std::vector<Vec3> directions;
    directions.reserve(static_cast<std::size_t>(pellets));
    for_each_pellet_direction(event, &directions, [](void* context, const Vec3& direction) {
        static_cast<std::vector<Vec3>*>(context)->push_back(direction);
    });
    return directions;
}

void Weapon::for_each_pellet_direction(const ShotEvent& event, void* context,
                                       PelletDirectionVisitor visitor) const {
    if (visitor == nullptr) {
        return;
    }
    const int pellets = std::max(def_.pellets, 1);
    visitor(context, event.direction);
    // Extra pellets scatter uniformly within the shot's spread cone, seeded from the
    // shot so client and server agree on the pattern.
    Rng rng{event.seed ^ 0xA0761D6478BD642FULL};
    const float cone = std::max(event.spread_degrees, 0.5f);
    for (int i = 1; i < pellets; ++i) {
        const float angle = rng.next_float() * 2.0f * kPi;
        const float radius = std::sqrt(rng.next_float()) * cone;
        visitor(context, rotate_direction(event.direction, radius * std::cos(angle),
                                          radius * std::sin(angle)));
    }
}

} // namespace ose
