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
    // Upper-body action layer (weapon actions never lock the legs).
    const AnimationState action = context.dead        ? AnimationState::idle
                                  : context.firing    ? AnimationState::fire
                                  : context.reloading ? AnimationState::reload
                                  : context.switching ? AnimationState::switching
                                                      : AnimationState::idle;
    if (action != AnimationState::idle && action != upper_state_) {
        upper_state_ = action;
        upper_time_ = 0.0f;
    }
    upper_time_ += step;
    const float fade = blend_seconds_ > 0.0001f ? step / blend_seconds_ : 1.0f;
    upper_weight_ = action != AnimationState::idle ? std::min(1.0f, upper_weight_ + fade)
                                                   : std::max(0.0f, upper_weight_ - fade);
    if (upper_weight_ <= 0.0f) {
        upper_state_ = AnimationState::idle;
    }

    // Movement direction, smoothed along the shortest arc (keeps its last value when stopping).
    if (context.horizontal_speed > 10.0f) {
        const float delta = std::remainder(context.move_angle_degrees - move_angle_, 360.0f);
        move_angle_ = std::remainder(move_angle_ + delta * std::min(1.0f, step * 12.0f), 360.0f);
    }
    flinch_ = std::max(0.0f, flinch_ - step * 4.0f);
    if (last_health_ >= 0.0f && context.health < last_health_ - 0.5f && !context.dead) {
        flinch_ = 1.0f;
    }
    last_health_ = context.health;
    // Body yaw: lags the aim (see turning()).
    if (!facing_known_) {
        body_yaw_ = context.facing_yaw_degrees;
        facing_known_ = true;
    }
    float twist = std::remainder(context.facing_yaw_degrees - body_yaw_, 360.0f);
    const bool moving = context.horizontal_speed > 10.0f || !context.grounded;
    if (context.dead) {
        turning_ = 0;
    } else if (moving) {
        turning_ = 0;
        body_yaw_ += twist * std::min(1.0f, step * 10.0f);
    } else {
        if (turning_ == 0 && std::abs(twist) > kTurnStartDegrees) {
            turning_ = twist > 0.0f ? 1 : -1;
        }
        if (turning_ != 0) {
            const float turn = std::min(std::abs(twist), 360.0f * step); // 360 deg/s shuffle
            body_yaw_ += twist > 0.0f ? turn : -turn;
            if (std::abs(twist) - turn < 2.0f) {
                turning_ = 0;
            }
        }
    }
    body_yaw_ = std::remainder(body_yaw_, 360.0f);
    twist = std::remainder(context.facing_yaw_degrees - body_yaw_, 360.0f);
    aim_twist_ = context.dead ? 0.0f : std::clamp(twist, -90.0f, 90.0f);
    // Lean into strafes, scaled by speed (up to 7 degrees at full run).
    const float strafe = context.grounded && !context.dead
                             ? std::sin(context.move_angle_degrees * 0.0174532925f) *
                                   std::min(1.0f, context.horizontal_speed / 250.0f) * 7.0f
                             : 0.0f;
    lean_ += (strafe - lean_) * std::min(1.0f, step * 8.0f);
    aim_pitch_ = context.dead ? 0.0f : std::clamp(context.aim_pitch_degrees, -89.0f, 89.0f);

    const AnimationState wanted = choose_state(context);
    if (wanted != state_) {
        transition_to(wanted);
    }
    const bool locomotion = state_ == AnimationState::walk || state_ == AnimationState::run ||
                            state_ == AnimationState::crouch_walk;
    state_time_ += locomotion ? step * std::clamp(context.locomotion_rate, 0.25f, 2.5f) : step;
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
