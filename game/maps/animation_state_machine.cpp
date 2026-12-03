#include "game/maps/animation_state_machine.h"

#include <algorithm>
#include <cmath>

namespace ose::maps {
namespace {

[[nodiscard]] AnimationState choose_state(const AnimationContext& context) {
    if (context.dead) {
        return AnimationState::death;
    }
    if (context.hit) {
        return AnimationState::hit;
    }
    if (context.firing) {
        return AnimationState::fire;
    }
    if (context.reloading) {
        return AnimationState::reload;
    }
    if (context.switching) {
        return AnimationState::switching;
    }
    if (context.inspecting) {
        return AnimationState::inspect;
    }
    if (!context.grounded) {
        return context.vertical_speed > 20.0f ? AnimationState::jump : AnimationState::fall;
    }
    if (context.ducking > 0.5f) {
        return context.horizontal_speed > 10.0f ? AnimationState::crouch_walk
                                                : AnimationState::crouch_idle;
    }
    if (context.horizontal_speed > 160.0f) {
        return AnimationState::run;
    }
    if (context.horizontal_speed > 10.0f) {
        return AnimationState::walk;
    }
    return AnimationState::idle;
}

} // namespace

const char* animation_state_name(AnimationState state) {
    switch (state) {
    case AnimationState::idle:
        return "idle";
    case AnimationState::walk:
        return "walk";
    case AnimationState::run:
        return "run";
    case AnimationState::crouch_idle:
        return "crouch_idle";
    case AnimationState::crouch_walk:
        return "crouch_walk";
    case AnimationState::jump:
        return "jump";
    case AnimationState::fall:
        return "fall";
    case AnimationState::land:
        return "land";
    case AnimationState::fire:
        return "fire";
    case AnimationState::reload:
        return "reload";
    case AnimationState::switching:
        return "switching";
    case AnimationState::inspect:
        return "inspect";
    case AnimationState::death:
        return "death";
    case AnimationState::hit:
        return "hit";
    }
    return "idle";
}

AnimationStateMachine::AnimationStateMachine(float blend_seconds)
    : blend_seconds_(std::max(blend_seconds, 0.0f)) {}

void AnimationStateMachine::update(const AnimationContext& context, float dt) {
    const float step = std::max(dt, 0.0f);
    const AnimationState wanted = choose_state(context);
    if (wanted != state_) {
        transition_to(wanted);
    }
    state_time_ += step;
    previous_time_ += step;
    if (state_ == previous_state_) {
        blend_ = 1.0f;
    } else if (blend_seconds_ <= 0.0001f) {
        blend_ = 1.0f;
    } else {
        blend_ = std::min(1.0f, blend_ + step / blend_seconds_);
    }
}

void AnimationStateMachine::transition_to(AnimationState next) {
    previous_state_ = state_;
    previous_time_ = state_time_;
    state_ = next;
    state_time_ = 0.0f;
    blend_ = 0.0f;
}

} // namespace ose::maps
