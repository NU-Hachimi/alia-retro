// The sound, and the clock the game runs by: the core's samples go into an SDL audio
// stream (48 kHz stereo out, SDL resamples from the core's rate). The front end runs a
// core frame whenever less than the target is queued, and nudges the playback rate by up
// to ±0.5% to hold the queue there, so the game runs at its own speed (60, 59.73, 50 Hz…)
// whatever the screen's refresh rate (66 Hz on the handheld).
#pragma once

#include <SDL3/SDL.h>

#include <atomic>
#include <cstdint>
#include <mutex>

namespace retro {

class Audio {
public:
    // Opens the default output on a thread of its own (it can block on a PC with no sound
    // card); until it is open, ready() is false and the front end times frames itself.
    void open(double core_rate);
    void set_rate(double core_rate);
    void close();

    bool ready() const { return ready_.load(); }
    size_t push(const int16_t *frames, size_t n);  // stereo frames from the core
    double queued_ms();
    void steer(double target_ms);  // nudge the playback rate toward target_ms queued
    void clear();

private:
    static void open_thread(Audio *self);
    std::mutex lock_;
    SDL_AudioStream *stream_ = nullptr;
    std::atomic<bool> ready_{false};
    double rate_ = 48000;
};

}  // namespace retro
