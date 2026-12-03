#pragma once

#include <SDL3/SDL_audio.h>

#include <array>
#include <cstddef>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace ose {

// Small SDL3-backed mixer for local/UI/gameplay sounds. 3D positional routing can
// be layered on top by supplying per-voice gain/pan in a later pass.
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
    void play(const std::string& name, float gain = 1.0f);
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
        float gain = 1.0f;
        bool active = false;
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
