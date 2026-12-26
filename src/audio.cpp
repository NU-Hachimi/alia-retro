#include "audio.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <thread>

namespace retro {

void Audio::open(double core_rate) {
    rate_ = core_rate > 0 ? core_rate : 48000;
    // The platform's asks (runtime.md §6): 512-frame buffers, the "Game" role.
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "512");
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_STREAM_ROLE, "Game");
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "no sound: %s\n", SDL_GetError());
        return;
    }
    std::thread(open_thread, this).detach();
}

void Audio::open_thread(Audio *self) {
    SDL_AudioSpec src{SDL_AUDIO_S16, 2, int(std::lround(self->rate_))};
    SDL_AudioStream *s = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &src, nullptr, nullptr);
    if (!s) {
        std::fprintf(stderr, "no sound: %s\n", SDL_GetError());
        return;
    }
    {
        std::lock_guard<std::mutex> g(self->lock_);
        self->stream_ = s;
    }
    SDL_ResumeAudioStreamDevice(s);
    self->ready_ = true;
}

void Audio::set_rate(double core_rate) {
    std::lock_guard<std::mutex> g(lock_);
    if (core_rate <= 0 || core_rate == rate_) return;
    rate_ = core_rate;
    if (!stream_) return;
    SDL_AudioSpec src{SDL_AUDIO_S16, 2, int(std::lround(rate_))};
    SDL_SetAudioStreamFormat(stream_, &src, nullptr);
}

size_t Audio::push(const int16_t *frames, size_t n) {
    if (!ready_) return n;
    SDL_PutAudioStreamData(stream_, frames, int(n * 4));
    return n;
}

double Audio::queued_ms() {
    if (!ready_) return 0;
    // bytes still in the stream, in the core's format (S16 stereo: 4 bytes a frame)
    return SDL_GetAudioStreamQueued(stream_) / 4.0 / rate_ * 1000.0;
}

void Audio::steer(double target_ms) {
    if (!ready_) return;
    double err = (queued_ms() - target_ms) / target_ms;  // > 0: too much queued, play a bit faster
    SDL_SetAudioStreamFrequencyRatio(stream_, float(1.0 + 0.005 * std::clamp(err, -1.0, 1.0)));
}

void Audio::clear() {
    if (ready_) SDL_ClearAudioStream(stream_);
}

void Audio::close() {
    std::lock_guard<std::mutex> g(lock_);
    if (stream_) SDL_DestroyAudioStream(stream_);
    stream_ = nullptr;
    ready_ = false;
}

}  // namespace retro
