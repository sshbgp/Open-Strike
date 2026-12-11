#pragma once

// First-person viewmodel animation controller. Purely visual: it is told what gameplay already
// decided (weapon drawn, shot fired, reload started) and never gates gameplay itself. Reload
// clips are stretched to the weapon's gameplay reload time so the animation matches the server.

#include "game/maps/skinned_gltf.h"

#include <array>
#include <cstddef>
#include <vector>

namespace ose::maps {

enum class ViewmodelAction : std::size_t {
    idle = 0,
    draw,
    fire,
    reload,
    reload_empty,
    inspect,
    // Optional extras (no warning when missing):
    idle_variation, // played now and then after a long idle
    equip,          // first draw of a newly acquired weapon (falls back to draw)
    dry_fire,       // trigger pulled on an empty magazine
    holster,        // put away before the next weapon is drawn
    lower,          // weapon lowered (menus open); holds its last frame
    raise,          // back up from lowered
    count
};
inline constexpr std::size_t kCoreViewmodelActions = 6; // idle..inspect are validated

// Clip names an animated viewmodel GLB provides (only "idle" is required). A clip may also be
// named "<weapon id>_<name>", e.g. "galil_reload".
inline constexpr std::array<const char*, static_cast<std::size_t>(ViewmodelAction::count)>
    kViewmodelClipNames{"idle",           "draw",  "fire",     "reload",  "reload_empty", "inspect",
                        "idle_variation", "equip", "dry_fire", "holster", "lower",        "raise"};

struct ViewmodelClips {
    std::array<int, static_cast<std::size_t>(ViewmodelAction::count)> index = [] {
        std::array<int, static_cast<std::size_t>(ViewmodelAction::count)> a{};
        a.fill(-1);
        return a;
    }();
    [[nodiscard]] int operator[](ViewmodelAction action) const {
        return index[static_cast<std::size_t>(action)];
    }
};

[[nodiscard]] ViewmodelClips find_viewmodel_clips(const SkinnedModel& model,
                                                  std::string_view weapon_id = {});

class ViewmodelAnimator {
  public:
    explicit ViewmodelAnimator(float blend_seconds = 0.06f) : blend_seconds_(blend_seconds) {}

    // Starts an action. `seconds` > 0 stretches the clip to that length (e.g. reload time).
    // Unknown clips are ignored, except reload_empty which falls back to reload.
    void play(ViewmodelAction action, const ViewmodelClips& clips, const SkinnedModel& model,
              float seconds = 0.0f);
    // Advances time; one-shot actions return to idle when their clip ends.
    void update(float dt, const ViewmodelClips& clips, const SkinnedModel& model);

    [[nodiscard]] ViewmodelAction action() const {
        return action_;
    }
    [[nodiscard]] int clip() const {
        return clip_;
    }
    [[nodiscard]] float time() const {
        return time_;
    }
    [[nodiscard]] int previous_clip() const {
        return previous_clip_;
    }
    [[nodiscard]] float previous_time() const {
        return previous_time_;
    }
    [[nodiscard]] ClipPlayback previous_playback() const {
        return previous_playback_;
    }
    // 0 = previous clip only, 1 = current clip only.
    [[nodiscard]] float blend() const {
        return blend_;
    }

  private:
    void start(ViewmodelAction action, int clip, float rate);

    float blend_seconds_;
    ViewmodelAction action_ = ViewmodelAction::idle;
    int clip_ = -1;
    float time_ = 0.0f;
    float rate_ = 1.0f;
    int previous_clip_ = -1;
    float previous_time_ = 0.0f;
    float previous_rate_ = 1.0f;
    ClipPlayback previous_playback_ = ClipPlayback::loop;
    float blend_ = 1.0f;
};

// Loader space (right, forward, up; metres) -> first-person view space (right, up, -forward;
// inches): what the game feeds the renderer's viewmodel pass. Shared with Wrench so its
// first-person preview matches the game exactly.
void to_first_person_view(std::vector<std::array<float, 16>>& palette);

} // namespace ose::maps
