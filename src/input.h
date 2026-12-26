// The gamepad, as libretro's RetroPad. The system gives SDL the handheld's mapping
// (runtime.md §3), so SDL_Gamepad's buttons are by position: SOUTH is the bottom face
// button and so on, which is also how libretro names them (B bottom, A right, Y left,
// X top). Keyboard only outside a cart, for running on a PC.
#pragma once

#include <SDL3/SDL.h>

#include <cstdint>

namespace retro {

class Input {
public:
    void init();
    void event(const SDL_Event &e);  // gamepad added/removed
    void poll();                     // once per core frame (the core's input_poll)
    int16_t state(unsigned port, unsigned device, unsigned index, unsigned id) const;
    // libretro's rumble: effect 0 strong (left motor), 1 weak (right)
    bool rumble(unsigned port, unsigned effect, uint16_t strength);
    void stop_rumble();

private:
    SDL_Gamepad *pad_ = nullptr;
    bool keyboard_ = false;
    uint16_t buttons_ = 0;            // RETRO_DEVICE_ID_JOYPAD_* bits
    int16_t axes_[2][2] = {};         // [left, right][x, y]
    int16_t triggers_[2] = {};
    uint16_t rumble_[2] = {};
};

}  // namespace retro
