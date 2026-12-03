#include "engine/audio/audio.h"

#include <SDL3/SDL.h>

#include "engine/core/log.h"

#include <algorithm>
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
    spec.channels = 1;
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
    log::info("Audio: SDL3 mixer ready at 48 kHz mono");
    return true;
}

void AudioEngine::shutdown() {
    if (stream_ != nullptr) {
        SDL_DestroyAudioStream(stream_);
        stream_ = nullptr;
    }
    if (sdl_audio_initialized_) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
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

void AudioEngine::play(const std::string& name, float gain) {
    if (stream_ == nullptr) {
        return;
    }
    std::lock_guard lock(mutex_);
    const auto it = clips_.find(name);
    if (it == clips_.end() || it->second.samples.empty()) {
        return;
    }
    Voice* voice = nullptr;
    for (Voice& candidate : voices_) {
        if (!candidate.active) {
            voice = &candidate;
            break;
        }
    }
    if (voice == nullptr) {
        voice = &voices_.front();
    }
    voice->clip = &it->second;
    voice->cursor = 0;
    voice->gain = std::clamp(gain, 0.0f, 4.0f);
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
    const int frames = additional_amount / static_cast<int>(sizeof(float));
    std::vector<float> output(static_cast<std::size_t>(frames), 0.0f);
    engine->mix(output.data(), frames);
    SDL_PutAudioStreamData(stream, output.data(), additional_amount);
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
            output[frame] += samples[voice.cursor++] * voice.gain * master_volume_;
        }
    }
    for (int frame = 0; frame < frames; ++frame) {
        output[frame] = std::clamp(output[frame], -1.0f, 1.0f);
    }
}

} // namespace ose
