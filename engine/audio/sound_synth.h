#pragma once

// Procedurally generated placeholder sounds (original, no licensing). Each is replaced by
// assets/audio/<name>.wav when that file exists.

#include <string>
#include <string_view>
#include <vector>

namespace ose::audio {

inline constexpr int kSampleRate = 48000;

struct SynthClip {
    std::string name;
    std::vector<float> samples; // mono, 48 kHz, -1..1
};

// A synthesized shot named shot_<weapon id>. Different ids do not share a waveform.
// shot_pistol, shot_smg, shot_rifle, shot_heavy, shot_sniper, shot_shotgun are the category
// fallbacks.
[[nodiscard]] std::vector<float> synthesize_weapon_shot(std::string_view weapon_id);

// shot_pistol, shot_rifle, shot_sniper, shot_shotgun, footstep_1..4, land, reload_out,
// reload_in, dry_fire, hit_body, hit_head, kill, bomb_beep, round_start, ui_click, ui_hover.
[[nodiscard]] std::vector<SynthClip> synthesize_default_sounds();

} // namespace ose::audio
