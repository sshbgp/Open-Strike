#include "engine/audio/sound_synth.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string_view>

namespace ose::audio {
namespace {

constexpr float kTau = 2.0f * std::numbers::pi_v<float>;

struct Rng {
    std::uint32_t state;
    float next() { // -1..1
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(state >> 8u) / 8388608.0f - 1.0f;
    }
};

std::vector<float> buffer(float seconds) {
    return std::vector<float>(static_cast<std::size_t>(seconds * kSampleRate), 0.0f);
}

// One-pole low-pass in place; cutoff in Hz.
void low_pass(std::vector<float>& s, float cutoff) {
    const float a = 1.0f - std::exp(-kTau * cutoff / kSampleRate);
    float y = 0.0f;
    for (float& x : s) {
        y += a * (x - y);
        x = y;
    }
}

void high_pass(std::vector<float>& s, float cutoff) {
    std::vector<float> low = s;
    low_pass(low, cutoff);
    for (std::size_t i = 0; i < s.size(); ++i) {
        s[i] -= low[i];
    }
}

void normalize(std::vector<float>& s, float peak) {
    float max = 0.0f;
    for (float x : s) {
        max = std::max(max, std::abs(x));
    }
    if (max > 0.0f) {
        for (float& x : s) {
            x *= peak / max;
        }
    }
}

// Small Schroeder reverb (4 parallel combs into 2 all-passes) mixed in at `wet`; gives sounds a
// room/space tail instead of a dry click.
void reverb(std::vector<float>& s, float wet, float room) {
    const std::array<float, 4> comb_ms{29.7f, 37.1f, 41.1f, 43.7f};
    std::vector<float> out(s.size(), 0.0f);
    for (float ms : comb_ms) {
        const auto delay = static_cast<std::size_t>(ms * room * kSampleRate / 1000.0f);
        std::vector<float> line(s.size(), 0.0f);
        for (std::size_t i = 0; i < s.size(); ++i) {
            line[i] = s[i] + (i >= delay ? line[i - delay] * 0.78f : 0.0f);
            out[i] += line[i] * 0.25f;
        }
    }
    for (float ms : {5.0f, 1.7f}) {
        const auto delay = static_cast<std::size_t>(ms * kSampleRate / 1000.0f);
        std::vector<float> in = out;
        for (std::size_t i = 0; i < out.size(); ++i) {
            const float delayed = i >= delay ? out[i - delay] : 0.0f;
            const float x = i >= delay ? in[i - delay] : 0.0f;
            out[i] = -0.7f * in[i] + x + 0.7f * delayed;
        }
    }
    low_pass(out, 5000.0f);
    for (std::size_t i = 0; i < s.size(); ++i) {
        s[i] += out[i] * wet;
    }
}

// Gunshot: sharp crack (bright noise), body thump (pitched-down sine), noisy tail and a
// short slap-back echo for the "outdoor" feel.
std::vector<float> gunshot(std::uint32_t seed, float length, float body_hz, float crack_cut,
                           float tail_cut, float tail_decay) {
    std::vector<float> s = buffer(length);
    Rng rng{seed};
    std::vector<float> crack = buffer(length);
    std::vector<float> tail = buffer(length);
    for (std::size_t i = 0; i < s.size(); ++i) {
        const float t = static_cast<float>(i) / kSampleRate;
        crack[i] = rng.next() * std::exp(-t * 90.0f);
        tail[i] = rng.next() * std::exp(-t * tail_decay);
        const float freq = body_hz * (1.0f + 2.5f * std::exp(-t * 60.0f));
        s[i] = std::sin(kTau * freq * t) * std::exp(-t * 28.0f) * 0.9f;
    }
    high_pass(crack, 900.0f);
    low_pass(crack, crack_cut);
    low_pass(tail, tail_cut);
    for (std::size_t i = 0; i < s.size(); ++i) {
        const float t = static_cast<float>(i) / kSampleRate;
        // Sub thump (felt more than heard) and the action's metallic clack ~28 ms later.
        const float sub = std::sin(kTau * body_hz * 0.5f * t) * std::exp(-t * 18.0f) * 0.5f;
        const float ct = t - 0.028f;
        const float clack =
            ct > 0.0f
                ? (std::sin(kTau * 2900.0f * ct) * 0.5f + std::sin(kTau * 4700.0f * ct) * 0.3f) *
                      std::exp(-ct * 160.0f) * 0.35f
                : 0.0f;
        s[i] += crack[i] * 1.4f + tail[i] * 0.6f + sub + clack;
    }
    reverb(s, 0.35f, 1.0f);
    const std::size_t echo = static_cast<std::size_t>(0.085f * kSampleRate);
    for (std::size_t i = s.size(); i-- > echo;) {
        s[i] += s[i - echo] * 0.22f;
    }
    // Hard attack then soft saturation gives punch without clipping.
    for (float& x : s) {
        x = std::tanh(x * 2.2f);
    }
    normalize(s, 0.95f);
    return s;
}

std::vector<float> footstep(std::uint32_t seed) {
    std::vector<float> s = buffer(0.16f);
    Rng rng{seed};
    const float pitch = 70.0f + (rng.next() + 1.0f) * 18.0f;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const float t = static_cast<float>(i) / kSampleRate;
        // Heel then toe: two scuffs 35 ms apart.
        const float heel = std::exp(-t * 55.0f);
        const float toe_t = std::max(0.0f, t - 0.035f);
        const float toe = t > 0.035f ? std::exp(-toe_t * 70.0f) * 0.6f : 0.0f;
        // Grit (sparse crackle under the sole) and a faint kit rattle a beat after the step.
        const float grit = rng.next() > 0.93f ? rng.next() * heel * 0.9f : 0.0f;
        const float rt = t - 0.05f;
        const float rattle =
            rt > 0.0f ? std::sin(kTau * 3300.0f * rt) * rng.next() * std::exp(-rt * 60.0f) * 0.12f
                      : 0.0f;
        s[i] = rng.next() * (heel + toe) * 0.7f + std::sin(kTau * pitch * t) * heel * 0.8f + grit +
               rattle;
    }
    low_pass(s, 2200.0f);
    high_pass(s, 50.0f);
    normalize(s, 0.8f);
    return s;
}

std::vector<float> click(std::uint32_t seed, float length, float freq, float noise, float decay) {
    std::vector<float> s = buffer(length);
    Rng rng{seed};
    for (std::size_t i = 0; i < s.size(); ++i) {
        const float t = static_cast<float>(i) / kSampleRate;
        s[i] = (std::sin(kTau * freq * t) + rng.next() * noise) * std::exp(-t * decay);
    }
    high_pass(s, 300.0f);
    normalize(s, 0.7f);
    return s;
}

std::vector<float> tone(float length, float freq, float decay, float peak, float harmonic = 0.0f) {
    std::vector<float> s = buffer(length);
    for (std::size_t i = 0; i < s.size(); ++i) {
        const float t = static_cast<float>(i) / kSampleRate;
        const float attack = std::min(1.0f, t * 400.0f);
        s[i] = (std::sin(kTau * freq * t) + harmonic * std::sin(kTau * freq * 2.0f * t)) * attack *
               std::exp(-t * decay);
    }
    normalize(s, peak);
    return s;
}

std::vector<float> concat(std::vector<float> a, const std::vector<float>& b, float gap) {
    a.resize(a.size() + static_cast<std::size_t>(gap * kSampleRate), 0.0f);
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

} // namespace

std::vector<float> synthesize_weapon_shot(std::string_view weapon_id) {
    std::uint32_t seed = 2166136261u;
    for (const unsigned char c : weapon_id) {
        seed = (seed ^ c) * 16777619u;
    }
    const float length = 0.40f + static_cast<float>(seed % 40u) / 100.0f;
    const float body = 55.0f + static_cast<float>(seed % 90u);
    const float crack = 5000.0f + static_cast<float>(seed % 4000u);
    return gunshot(seed, length, body, crack, 1400.0f, 8.0f);
}

std::vector<SynthClip> synthesize_default_sounds() {
    std::vector<SynthClip> clips;
    clips.push_back({"shot_pistol", gunshot(11u, 0.45f, 120.0f, 7000.0f, 2500.0f, 14.0f)});
    clips.push_back({"shot_smg", gunshot(17u, 0.38f, 140.0f, 8500.0f, 2800.0f, 16.0f)});
    clips.push_back({"shot_rifle", gunshot(23u, 0.60f, 85.0f, 8000.0f, 1800.0f, 9.0f)});
    clips.push_back({"shot_heavy", gunshot(29u, 0.70f, 65.0f, 6500.0f, 1400.0f, 6.0f)});
    clips.push_back({"shot_sniper", gunshot(37u, 1.10f, 60.0f, 9000.0f, 1200.0f, 4.5f)});
    clips.push_back({"shot_shotgun", gunshot(41u, 0.80f, 55.0f, 6000.0f, 1500.0f, 7.0f)});
    for (int i = 0; i < 4; ++i) {
        clips.push_back({"footstep_" + std::to_string(i + 1),
                         footstep(100u + static_cast<std::uint32_t>(i) * 17u)});
    }
    std::vector<float> land = footstep(311u);
    for (float& x : land) {
        x *= 1.2f;
    }
    low_pass(land, 900.0f);
    normalize(land, 0.9f);
    clips.push_back({"land", std::move(land)});
    clips.push_back({"reload_out", concat(click(5u, 0.06f, 1800.0f, 0.8f, 90.0f),
                                          click(6u, 0.08f, 900.0f, 0.6f, 60.0f), 0.05f)});
    clips.push_back({"reload_in", concat(click(7u, 0.05f, 1300.0f, 0.7f, 100.0f),
                                         click(8u, 0.10f, 700.0f, 0.9f, 45.0f), 0.08f)});
    clips.push_back({"dry_fire", click(9u, 0.05f, 2600.0f, 0.4f, 140.0f)});
    clips.push_back({"hit_body", click(13u, 0.09f, 220.0f, 0.5f, 45.0f)});
    clips.push_back({"hit_head", concat(tone(0.05f, 2400.0f, 60.0f, 0.6f),
                                        tone(0.08f, 3200.0f, 50.0f, 0.45f), 0.0f)});
    clips.push_back({"kill", concat(tone(0.06f, 880.0f, 30.0f, 0.5f, 0.3f),
                                    tone(0.14f, 1320.0f, 22.0f, 0.5f, 0.3f), 0.01f)});
    clips.push_back({"bomb_beep", tone(0.12f, 1950.0f, 18.0f, 0.55f, 0.15f)});
    clips.push_back({"round_start", concat(tone(0.18f, 660.0f, 10.0f, 0.4f, 0.2f),
                                           tone(0.35f, 990.0f, 7.0f, 0.4f, 0.2f), 0.04f)});
    clips.push_back({"he_explode", gunshot(53u, 1.6f, 42.0f, 4000.0f, 700.0f, 2.8f)});
    {
        // Flashbang: a sharp bang plus a high ringing tone.
        std::vector<float> bang = gunshot(59u, 0.9f, 70.0f, 10000.0f, 3000.0f, 6.0f);
        const std::vector<float> ring = tone(0.9f, 3100.0f, 2.5f, 0.25f);
        for (std::size_t i = 0; i < bang.size() && i < ring.size(); ++i) {
            bang[i] = std::tanh(bang[i] + ring[i]);
        }
        clips.push_back({"flash_bang", std::move(bang)});
    }
    {
        // Smoke: a pop followed by a long hiss.
        std::vector<float> hiss = buffer(1.6f);
        Rng rng{61u};
        for (std::size_t i = 0; i < hiss.size(); ++i) {
            const float t = static_cast<float>(i) / kSampleRate;
            hiss[i] = rng.next() * std::min(1.0f, t * 8.0f) * std::exp(-t * 1.6f) * 0.5f;
        }
        high_pass(hiss, 1500.0f);
        clips.push_back({"smoke_pop", concat(click(63u, 0.06f, 400.0f, 1.0f, 60.0f), hiss, 0.0f)});
    }
    // Bullet hitting a hard surface: a sharp crack with a short gritty tail.
    clips.push_back({"impact", concat(click(81u, 0.025f, 3200.0f, 1.0f, 220.0f),
                                      click(83u, 0.07f, 900.0f, 0.8f, 70.0f), 0.0f)});
    clips.push_back({"grenade_bounce", click(67u, 0.07f, 1100.0f, 0.5f, 70.0f)});
    clips.push_back({"grenade_throw", click(71u, 0.12f, 300.0f, 1.0f, 30.0f)});
    clips.push_back({"ui_click", click(21u, 0.035f, 3000.0f, 0.15f, 160.0f)});
    clips.push_back({"ui_hover", tone(0.03f, 1800.0f, 120.0f, 0.18f)});
    return clips;
}

} // namespace ose::audio
