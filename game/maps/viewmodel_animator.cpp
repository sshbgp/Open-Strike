#include "game/maps/viewmodel_animator.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

namespace ose::maps {

ViewmodelClips find_viewmodel_clips(const SkinnedModel& model, std::string_view weapon_id) {
    ViewmodelClips clips;
    for (std::size_t action = 0; action < kViewmodelClipNames.size(); ++action) {
        const std::string_view name = kViewmodelClipNames[action];
        const std::string prefixed = std::string{weapon_id} + "_" + std::string{name};
        for (std::size_t i = 0; i < model.clips.size(); ++i) {
            if (model.clips[i].name == name ||
                (!weapon_id.empty() && model.clips[i].name == prefixed)) {
                clips.index[action] = static_cast<int>(i);
                break;
            }
        }
    }
    return clips;
}

void ViewmodelAnimator::start(ViewmodelAction action, int clip, float rate) {
    previous_clip_ = clip_;
    previous_time_ = time_;
    previous_rate_ = rate_;
    previous_playback_ =
        action_ == ViewmodelAction::idle ? ClipPlayback::loop : ClipPlayback::clamp;
    blend_ = previous_clip_ < 0 || blend_seconds_ <= 0.0f ? 1.0f : 0.0f;
    action_ = action;
    clip_ = clip;
    time_ = 0.0f;
    rate_ = rate;
}

void ViewmodelAnimator::play(ViewmodelAction action, const ViewmodelClips& clips,
                             const SkinnedModel& model, float seconds) {
    int clip = clips[action];
    if (clip < 0 && action == ViewmodelAction::reload_empty) {
        clip = clips[ViewmodelAction::reload];
    }
    if (clip < 0 && action == ViewmodelAction::equip) {
        clip = clips[ViewmodelAction::draw];
        action = ViewmodelAction::draw;
    }
    if (clip < 0 || clip >= static_cast<int>(model.clips.size())) {
        return;
    }
    const float duration = model.clips[static_cast<std::size_t>(clip)].duration;
    const float rate = seconds > 0.0f && duration > 0.0f ? duration / seconds : 1.0f;
    start(action, clip, rate);
}

void ViewmodelAnimator::update(float dt, const ViewmodelClips& clips, const SkinnedModel& model) {
    if (clip_ < 0) {
        const int idle = clips[ViewmodelAction::idle];
        if (idle >= 0) {
            start(ViewmodelAction::idle, idle, 1.0f);
            blend_ = 1.0f;
        }
        return;
    }
    time_ += dt * rate_;
    previous_time_ += dt * previous_rate_;
    if (blend_ < 1.0f) {
        blend_ = std::min(1.0f, blend_ + dt / blend_seconds_);
    }
    const float duration = model.clips[static_cast<std::size_t>(clip_)].duration;
    if (action_ == ViewmodelAction::idle) {
        if (duration > 0.0f) {
            time_ = std::fmod(time_, duration);
        }
    } else if (time_ >= duration &&
               (action_ == ViewmodelAction::lower || action_ == ViewmodelAction::holster)) {
        time_ = duration; // stays down until raised / the next weapon is drawn
    } else if (time_ >= duration) {
        const int idle = clips[ViewmodelAction::idle];
        if (idle >= 0) {
            time_ = duration;
            start(ViewmodelAction::idle, idle, 1.0f);
        } else {
            time_ = duration; // hold the last frame
        }
    }
}

void to_first_person_view(std::vector<std::array<float, 16>>& palette) {
    constexpr float k = 39.37f;
    // Column-major; columns: x -> +x*k (right stays right), y -> -z*k, z -> +y*k. A proper
    // rotation, so triangle winding is unchanged.
    constexpr std::array<float, 16> view{k, 0, 0, 0, 0, 0, -k, 0, 0, k, 0, 0, 0, 0, 0, 1};
    for (std::array<float, 16>& joint : palette) {
        std::array<float, 16> out{};
        for (std::size_t c = 0; c < 4; ++c) {
            for (std::size_t r = 0; r < 4; ++r) {
                float sum = 0.0f;
                for (std::size_t i = 0; i < 4; ++i) {
                    sum += view[i * 4 + r] * joint[c * 4 + i];
                }
                out[c * 4 + r] = sum;
            }
        }
        joint = out;
    }
}

} // namespace ose::maps
