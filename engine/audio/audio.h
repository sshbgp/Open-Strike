#pragma once

#include <SDL3/SDL_audio.h>

#include <array>
#include <cstddef>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace ose {

// Small SDL3-backed stereo mixer. Positional sound: compute gain/pan with
// spatialize() (engine/audio/spatial.h) and pass them to play().
class AudioEngine {
  public:
    AudioEngine() = default;
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    [[nodiscard]] bool init(std::string& error);
    void shutdown();
    [[nodiscard]] bool valid() const {
        return stream_ != nullptr;
    }

    [[nodiscard]] bool load_clip(const std::string& name, const std::string& path,
                                 std::string& error);
    // Adds or replaces a clip from 48 kHz mono float samples (e.g. synthesized sounds).
    void add_clip(const std::string& name, std::vector<float> samples);
    [[nodiscard]] bool has_clip(const std::string& name);
    // pan: -1 = left, 0 = centre, 1 = right (constant-power).
    // lowpass_hz: one-pole filter on this voice (distance / behind-the-listener muffling);
    // 0 = unfiltered.
    void play(const std::string& name, float gain = 1.0f, float pan = 0.0f,
              float lowpass_hz = 0.0f);
    void set_master_volume(float volume);
    void set_muted(bool muted);

  private:
    static constexpr std::size_t kMaxVoices = 32;
    struct Clip {
        std::vector<float> samples;
    };
    struct Voice {
        const Clip* clip = nullptr;
        std::size_t cursor = 0;
        float gain_left = 1.0f;
        float gain_right = 1.0f;
        bool active = false;
        float filter_a = 1.0f; // one-pole coefficient, 1 = unfiltered
        float filter_y = 0.0f;
    };

    static void SDLCALL audio_callback(void* userdata, SDL_AudioStream* stream,
                                       int additional_amount, int total_amount);
    void mix(float* output, int frames);

    SDL_AudioStream* stream_ = nullptr;
    bool sdl_audio_initialized_ = false;
    std::unordered_map<std::string, Clip> clips_;
    std::array<Voice, kMaxVoices> voices_{};
    std::mutex mutex_;
    float master_volume_ = 1.0f;
    bool muted_ = false;
};

} // namespace ose
