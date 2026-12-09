#include "engine/audio/audio.h"

#include <SDL3/SDL.h>

#include "engine/core/log.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ose {

AudioEngine::~AudioEngine() {
    shutdown();
}

bool AudioEngine::init(std::string& error) {
    shutdown();
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        error = std::string{"SDL audio init failed: "} + SDL_GetError();
        return false;
    }
    sdl_audio_initialized_ = true;

    SDL_AudioSpec spec{};
    spec.format = SDL_AUDIO_F32;
    spec.channels = 2;
    spec.freq = 48000;
    stream_ =
        SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, audio_callback, this);
    if (stream_ == nullptr) {
        error = std::string{"SDL audio stream failed: "} + SDL_GetError();
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        sdl_audio_initialized_ = false;
        return false;
    }
    if (!SDL_ResumeAudioStreamDevice(stream_)) {
        error = std::string{"SDL audio resume failed: "} + SDL_GetError();
        SDL_DestroyAudioStream(stream_);
        stream_ = nullptr;
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        sdl_audio_initialized_ = false;
        return false;
    }
    log::info("Audio: SDL3 mixer ready at 48 kHz stereo");
    return true;
}

void AudioEngine::shutdown() {
    const bool sdl_audio_alive = (SDL_WasInit(SDL_INIT_AUDIO) != 0);
    if (stream_ != nullptr) {
        if (sdl_audio_alive) {
            SDL_DestroyAudioStream(stream_);
        }
        stream_ = nullptr;
    }
    if (sdl_audio_initialized_) {
        if (sdl_audio_alive) {
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
        }
        sdl_audio_initialized_ = false;
    }
    std::lock_guard lock(mutex_);
    voices_ = {};
    clips_.clear();
}

bool AudioEngine::load_clip(const std::string& name, const std::string& path, std::string& error) {
    SDL_AudioSpec source_spec{};
    Uint8* source_data = nullptr;
    Uint32 source_length = 0;
    if (!SDL_LoadWAV(path.c_str(), &source_spec, &source_data, &source_length)) {
        error = std::string{"cannot load audio "} + path + ": " + SDL_GetError();
        return false;
    }

    SDL_AudioSpec target_spec{};
    target_spec.format = SDL_AUDIO_F32;
    target_spec.channels = 1;
    target_spec.freq = 48000;
    Uint8* converted = nullptr;
    int converted_length = 0;
    const bool converted_ok =
        SDL_ConvertAudioSamples(&source_spec, source_data, static_cast<int>(source_length),
                                &target_spec, &converted, &converted_length);
    SDL_free(source_data);
    if (!converted_ok || converted == nullptr || converted_length <= 0) {
        error = std::string{"cannot convert audio "} + path + ": " + SDL_GetError();
        SDL_free(converted);
        return false;
    }

    Clip clip;
    const auto* floats = reinterpret_cast<const float*>(converted);
    clip.samples.assign(floats, floats + converted_length / static_cast<int>(sizeof(float)));
    SDL_free(converted);

    std::lock_guard lock(mutex_);
    clips_[name] = std::move(clip);
    return true;
}

void AudioEngine::add_clip(const std::string& name, std::vector<float> samples) {
    std::lock_guard lock(mutex_);
    for (Voice& voice : voices_) {
        if (voice.active && voice.clip == &clips_[name]) {
            voice.active = false; // the clip's samples are about to be replaced
        }
    }
    clips_[name].samples = std::move(samples);
}

bool AudioEngine::has_clip(const std::string& name) {
    std::lock_guard lock(mutex_);
    return clips_.contains(name);
}

void AudioEngine::play(const std::string& name, float gain, float pan, float lowpass_hz) {
    if (stream_ == nullptr) {
        return;
    }
    std::lock_guard lock(mutex_);
    const auto it = clips_.find(name);
    if (it == clips_.end() || it->second.samples.empty()) {
        return;
    }
    // Free voice, else steal the one closest to finishing.
    Voice* voice = &voices_.front();
    std::size_t best_left = static_cast<std::size_t>(-1);
    for (Voice& candidate : voices_) {
        if (!candidate.active) {
            voice = &candidate;
            break;
        }
        const std::size_t left = candidate.clip->samples.size() - candidate.cursor;
        if (left < best_left) {
            best_left = left;
            voice = &candidate;
        }
    }
    voice->clip = &it->second;
    voice->cursor = 0;
    const float g = std::clamp(gain, 0.0f, 4.0f);
    const float angle = (std::clamp(pan, -1.0f, 1.0f) + 1.0f) * 0.785398f; // 0..pi/2
    voice->gain_left = g * std::cos(angle);
    voice->gain_right = g * std::sin(angle);
    voice->filter_a =
        lowpass_hz > 0.0f ? 1.0f - std::exp(-6.2831853f * lowpass_hz / 48000.0f) : 1.0f;
    voice->filter_y = 0.0f;
    voice->active = true;
}

void AudioEngine::set_master_volume(float volume) {
    std::lock_guard lock(mutex_);
    master_volume_ = std::clamp(volume, 0.0f, 4.0f);
}

void AudioEngine::set_muted(bool muted) {
    std::lock_guard lock(mutex_);
    muted_ = muted;
}

void SDLCALL AudioEngine::audio_callback(void* userdata, SDL_AudioStream* stream,
                                         int additional_amount, int) {
    if (userdata == nullptr || stream == nullptr || additional_amount <= 0) {
        return;
    }
    auto* engine = static_cast<AudioEngine*>(userdata);
    const int frames = additional_amount / static_cast<int>(2 * sizeof(float));
    if (frames <= 0) {
        return;
    }
    std::vector<float> output(static_cast<std::size_t>(frames) * 2, 0.0f);
    engine->mix(output.data(), frames);
    SDL_PutAudioStreamData(stream, output.data(), frames * static_cast<int>(2 * sizeof(float)));
}

void AudioEngine::mix(float* output, int frames) {
    std::lock_guard lock(mutex_);
    if (muted_ || master_volume_ <= 0.0f) {
        return;
    }
    for (Voice& voice : voices_) {
        if (!voice.active || voice.clip == nullptr) {
            continue;
        }
        const auto& samples = voice.clip->samples;
        for (int frame = 0; frame < frames; ++frame) {
            if (voice.cursor >= samples.size()) {
                voice.active = false;
                break;
            }
            voice.filter_y += voice.filter_a * (samples[voice.cursor++] - voice.filter_y);
            const float sample = voice.filter_y * master_volume_;
            output[frame * 2] += sample * voice.gain_left;
            output[frame * 2 + 1] += sample * voice.gain_right;
        }
    }
    // Soft clip: many simultaneous gunshots saturate smoothly instead of crackling.
    for (int i = 0; i < frames * 2; ++i) {
        output[i] = std::tanh(output[i]);
    }
}

} // namespace ose
