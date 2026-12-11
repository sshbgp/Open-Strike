#pragma once

#include <cstdint>

namespace ose::maps {

enum class AnimationState {
    idle = 0,
    walk,
    run,
    crouch_idle,
    crouch_walk,
    jump,
    fall,
    land,
    fire,
    reload,
    switching,
    inspect,
    death,
    hit,
};

[[nodiscard]] const char* animation_state_name(AnimationState state);

struct AnimationContext {
    float horizontal_speed = 0.0f;
    float vertical_speed = 0.0f;
    float ducking = 0.0f;
    bool grounded = true;
    bool firing = false;
    bool reloading = false;
    bool switching = false;
    bool inspecting = false;
    bool dead = false;
    bool hit = false;
    float move_angle_degrees = 0.0f; // movement direction relative to facing (+ = to the left)
    float locomotion_rate = 1.0f;   // walk/run/crouch_walk playback speed (matches stride to speed)
    float aim_pitch_degrees = 0.0f; // look pitch, + = up
    float facing_yaw_degrees = 0.0f; // look yaw (world); the body follows it with lag
    float health = 100.0f;           // a drop triggers a hit flinch
};

// Engine-agnostic animation selector. Full-body state comes from movement (and death/hit);
// weapon actions (fire, reload, switching) play on an upper-body layer over it, so legs keep
// walking while the arms fire or reload. It chooses a state and tracks a pure
// crossfade value; asset sampling stays in the renderer/client so the
// authoritative simulation never depends on animation.
class AnimationStateMachine {
  public:
    explicit AnimationStateMachine(float blend_seconds = 0.12f);

    void update(const AnimationContext& context, float dt);

    [[nodiscard]] AnimationState state() const {
        return state_;
    }
    [[nodiscard]] AnimationState previous_state() const {
        return previous_state_;
    }
    [[nodiscard]] float blend() const {
        return blend_;
    }
    [[nodiscard]] float state_time() const {
        return state_time_;
    }
    [[nodiscard]] float previous_time() const {
        return previous_time_;
    }
    // Upper-body layer: the action (idle when none), its time, and its fade weight 0..1.
    [[nodiscard]] AnimationState upper_state() const {
        return upper_state_;
    }
    [[nodiscard]] float upper_time() const {
        return upper_time_;
    }
    [[nodiscard]] float upper_weight() const {
        return upper_weight_;
    }
    // Smoothed movement direction relative to facing, degrees (+ = left, 180 = backwards); the
    // client blends the forward/left/back/right locomotion clips by it.
    [[nodiscard]] float move_angle() const {
        return move_angle_;
    }
    // Turn in place: standing still, the feet stay planted and the spine twists toward the aim
    // until the twist passes kTurnStartDegrees; then the body shuffles round to the aim. Moving,
    // the body follows the aim closely. Render the character at body_yaw() and twist the spine
    // by aim_twist() (= aim - body, degrees, + = left).
    static constexpr float kTurnStartDegrees = 55.0f;
    [[nodiscard]] float body_yaw() const {
        return body_yaw_;
    }
    [[nodiscard]] float aim_twist() const {
        return aim_twist_;
    }
    // +1 shuffling left, -1 right, 0 not turning.
    [[nodiscard]] int turning() const {
        return turning_;
    }
    // Strafe lean (degrees, + = toward the character's left), smoothed.
    [[nodiscard]] float lean() const {
        return lean_;
    }
    // Hit flinch, 1 right after taking damage decaying to 0 in ~0.25 s (additive, upper body).
    [[nodiscard]] float flinch() const {
        return flinch_;
    }
    [[nodiscard]] float aim_pitch() const {
        return aim_pitch_;
    }

  private:
    void transition_to(AnimationState next);

    float blend_seconds_;
    AnimationState state_ = AnimationState::idle;
    AnimationState previous_state_ = AnimationState::idle;
    float state_time_ = 0.0f;
    float previous_time_ = 0.0f;
    float blend_ = 1.0f;
    AnimationState upper_state_ = AnimationState::idle;
    float upper_time_ = 0.0f;
    float upper_weight_ = 0.0f;
    float move_angle_ = 0.0f;
    float body_yaw_ = 0.0f;
    float aim_twist_ = 0.0f;
    float lean_ = 0.0f;
    int turning_ = 0;
    float flinch_ = 0.0f;
    float last_health_ = -1.0f;
    bool facing_known_ = false;
    float aim_pitch_ = 0.0f;
};

// Infers another player's weapon actions from snapshots (which carry no fire events): a magazine
// count that drops on the same weapon is a shot, a new active weapon is a switch.
class RemoteWeaponActivity {
  public:
    void observe(std::uint8_t weapon, std::uint16_t ammo, double now) {
        if (seen_ && weapon != weapon_) {
            switch_until_ = now + 0.4;
        } else if (seen_ && ammo < ammo_) {
            fire_until_ = now + 0.2;
        }
        seen_ = true;
        weapon_ = weapon;
        ammo_ = ammo;
    }
    [[nodiscard]] bool firing(double now) const {
        return now < fire_until_;
    }
    [[nodiscard]] bool switching(double now) const {
        return now < switch_until_;
    }

  private:
    bool seen_ = false;
    std::uint8_t weapon_ = 0;
    std::uint16_t ammo_ = 0;
    double fire_until_ = -1.0;
    double switch_until_ = -1.0;
};

} // namespace ose::maps
