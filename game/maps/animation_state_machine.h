#pragma once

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
};

// Engine-agnostic animation selector. It chooses a state and tracks a pure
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

  private:
    void transition_to(AnimationState next);

    float blend_seconds_;
    AnimationState state_ = AnimationState::idle;
    AnimationState previous_state_ = AnimationState::idle;
    float state_time_ = 0.0f;
    float previous_time_ = 0.0f;
    float blend_ = 1.0f;
};

} // namespace ose::maps
