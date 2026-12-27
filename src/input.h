// The gamepad, as libretro's RetroPad. The system gives SDL the handheld's mapping
// (runtime.md §3), so SDL_Gamepad's buttons are by position: SOUTH is the bottom face
// button and so on, which is also how libretro names them (B bottom, A right, Y left,
// X top). Keyboard only outside a cart, for running on a PC.
#pragma once

#include <SDL3/SDL.h>

#include <cstdint>
#include <vector>

namespace retro {

// A part of the window (x, y, w, h as fractions of it) showing a part of the game's picture
// (fractions of the picture), turned by the game's rotation: where a touch lands in the game.
struct TouchRegion {
    float screen[4], picture[4];
    unsigned rotation = 0;
};

class Input {
public:
    void init();
    void event(const SDL_Event &e);  // gamepad added/removed, touches (and the mouse on a PC)
    void poll();                     // once per core frame (the core's input_poll)
    int16_t state(unsigned port, unsigned device, unsigned index, unsigned id) const;
    // libretro's rumble: effect 0 strong (left motor), 1 weak (right)
    bool rumble(unsigned port, unsigned effect, uint16_t strength);
    void stop_rumble();
    // Where the game's picture is in the window, for the touch screen: libretro's pointer is
    // in the picture's own coordinates. A touch outside every region is off the screen.
    void set_regions(const std::vector<TouchRegion> &r) { regions_ = r; }

private:
    SDL_Gamepad *pad_ = nullptr;
    bool keyboard_ = false;
    uint16_t buttons_ = 0;            // RETRO_DEVICE_ID_JOYPAD_* bits
    int16_t axes_[2][2] = {};         // [left, right][x, y]
    int16_t triggers_[2] = {};
    uint16_t rumble_[2] = {};

    // the touch (one finger) as the window saw it, and as the core reads it
    SDL_FingerID finger_ = 0;
    bool touching_ = false, tapped_ = false;  // tapped_: went down since the last poll
    float tx_ = 0, ty_ = 0;                   // in the window, 0..1
    std::vector<TouchRegion> regions_;
    bool pressed_ = false, offscreen_ = true;
    int16_t px_ = 0, py_ = 0;
    void touch(bool down, float x, float y);
};

}  // namespace retro
