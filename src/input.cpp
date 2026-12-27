#include "input.h"

#include <cstdio>
#include <cstdlib>

#include "libretro.h"

namespace retro {

namespace {

struct ButtonMap {
    SDL_GamepadButton sdl;
    unsigned retro;
};

const ButtonMap kButtons[] = {
    {SDL_GAMEPAD_BUTTON_SOUTH, RETRO_DEVICE_ID_JOYPAD_B},
    {SDL_GAMEPAD_BUTTON_EAST, RETRO_DEVICE_ID_JOYPAD_A},
    {SDL_GAMEPAD_BUTTON_WEST, RETRO_DEVICE_ID_JOYPAD_Y},
    {SDL_GAMEPAD_BUTTON_NORTH, RETRO_DEVICE_ID_JOYPAD_X},
    {SDL_GAMEPAD_BUTTON_BACK, RETRO_DEVICE_ID_JOYPAD_SELECT},
    {SDL_GAMEPAD_BUTTON_START, RETRO_DEVICE_ID_JOYPAD_START},
    {SDL_GAMEPAD_BUTTON_DPAD_UP, RETRO_DEVICE_ID_JOYPAD_UP},
    {SDL_GAMEPAD_BUTTON_DPAD_DOWN, RETRO_DEVICE_ID_JOYPAD_DOWN},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, RETRO_DEVICE_ID_JOYPAD_LEFT},
    {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, RETRO_DEVICE_ID_JOYPAD_RIGHT},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, RETRO_DEVICE_ID_JOYPAD_L},
    {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, RETRO_DEVICE_ID_JOYPAD_R},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, RETRO_DEVICE_ID_JOYPAD_L3},
    {SDL_GAMEPAD_BUTTON_RIGHT_STICK, RETRO_DEVICE_ID_JOYPAD_R3},
};

struct KeyMap {
    SDL_Scancode key;
    unsigned retro;
};

// PC only: arrows, Z/X = B/A, A/S = Y/X, Q/W = L/R, Enter = Start, right Shift = Select
const KeyMap kKeys[] = {
    {SDL_SCANCODE_Z, RETRO_DEVICE_ID_JOYPAD_B},      {SDL_SCANCODE_X, RETRO_DEVICE_ID_JOYPAD_A},
    {SDL_SCANCODE_A, RETRO_DEVICE_ID_JOYPAD_Y},      {SDL_SCANCODE_S, RETRO_DEVICE_ID_JOYPAD_X},
    {SDL_SCANCODE_Q, RETRO_DEVICE_ID_JOYPAD_L},      {SDL_SCANCODE_W, RETRO_DEVICE_ID_JOYPAD_R},
    {SDL_SCANCODE_RETURN, RETRO_DEVICE_ID_JOYPAD_START}, {SDL_SCANCODE_RSHIFT, RETRO_DEVICE_ID_JOYPAD_SELECT},
    {SDL_SCANCODE_UP, RETRO_DEVICE_ID_JOYPAD_UP},    {SDL_SCANCODE_DOWN, RETRO_DEVICE_ID_JOYPAD_DOWN},
    {SDL_SCANCODE_LEFT, RETRO_DEVICE_ID_JOYPAD_LEFT}, {SDL_SCANCODE_RIGHT, RETRO_DEVICE_ID_JOYPAD_RIGHT},
};

}  // namespace

void Input::init() {
    // In a cart the system's gamepad is the input (the PC simulator turns keys into it too):
    // reading the keyboard as well would count keys twice. Same rule as alia-engine.
    keyboard_ = std::getenv("ALIA_CART_DIR") == nullptr;
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) std::fprintf(stderr, "no gamepad support: %s\n", SDL_GetError());
}

void Input::touch(bool down, float x, float y) {
    if (down && !touching_) tapped_ = true;
    touching_ = down;
    tx_ = x, ty_ = y;
}

void Input::event(const SDL_Event &e) {
    switch (e.type) {
    case SDL_EVENT_FINGER_DOWN:
        if (touching_) return;  // one finger: the first one
        finger_ = e.tfinger.fingerID;
        touch(true, e.tfinger.x, e.tfinger.y);
        return;
    case SDL_EVENT_FINGER_MOTION:
        if (touching_ && e.tfinger.fingerID == finger_) touch(true, e.tfinger.x, e.tfinger.y);
        return;
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED:
        if (touching_ && e.tfinger.fingerID == finger_) touch(false, e.tfinger.x, e.tfinger.y);
        return;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_MOTION: {
        // the mouse as a finger, on a PC (touches come as fingers already)
        if (!keyboard_ || e.button.which == SDL_TOUCH_MOUSEID) return;
        int w = 1, h = 1;
        if (SDL_Window *win = SDL_GetWindowFromID(e.button.windowID)) SDL_GetWindowSize(win, &w, &h);
        float x = (e.type == SDL_EVENT_MOUSE_MOTION ? e.motion.x : e.button.x) / w;
        float y = (e.type == SDL_EVENT_MOUSE_MOTION ? e.motion.y : e.button.y) / h;
        if (e.type == SDL_EVENT_MOUSE_MOTION) {
            if (touching_) touch(true, x, y);
            else tx_ = x, ty_ = y;
        } else if (e.button.button == SDL_BUTTON_LEFT) {
            touch(e.type == SDL_EVENT_MOUSE_BUTTON_DOWN, x, y);
        }
        return;
    }
    default:
        break;
    }
    if (e.type == SDL_EVENT_GAMEPAD_ADDED && !pad_) {
        pad_ = SDL_OpenGamepad(e.gdevice.which);
        if (pad_) std::fprintf(stderr, "gamepad: %s\n", SDL_GetGamepadName(pad_));
    } else if (e.type == SDL_EVENT_GAMEPAD_REMOVED && pad_ && SDL_GetGamepadID(pad_) == e.gdevice.which) {
        SDL_CloseGamepad(pad_);
        pad_ = nullptr;
    }
}

void Input::poll() {
    uint16_t b = 0;
    if (pad_) {
        for (auto &m : kButtons)
            if (SDL_GetGamepadButton(pad_, m.sdl)) b |= 1u << m.retro;
        axes_[0][0] = SDL_GetGamepadAxis(pad_, SDL_GAMEPAD_AXIS_LEFTX);
        axes_[0][1] = SDL_GetGamepadAxis(pad_, SDL_GAMEPAD_AXIS_LEFTY);
        axes_[1][0] = SDL_GetGamepadAxis(pad_, SDL_GAMEPAD_AXIS_RIGHTX);
        axes_[1][1] = SDL_GetGamepadAxis(pad_, SDL_GAMEPAD_AXIS_RIGHTY);
        triggers_[0] = SDL_GetGamepadAxis(pad_, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
        triggers_[1] = SDL_GetGamepadAxis(pad_, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
        // LT/RT are digital on the handheld (0 or full): half way counts as pressed
        if (triggers_[0] > 16384) b |= 1u << RETRO_DEVICE_ID_JOYPAD_L2;
        if (triggers_[1] > 16384) b |= 1u << RETRO_DEVICE_ID_JOYPAD_R2;
    } else {
        axes_[0][0] = axes_[0][1] = axes_[1][0] = axes_[1][1] = 0;
        triggers_[0] = triggers_[1] = 0;
    }
    if (keyboard_) {
        const bool *keys = SDL_GetKeyboardState(nullptr);
        for (auto &k : kKeys)
            if (keys[k.key]) b |= 1u << k.retro;
    }
    buttons_ = b;

    // The touch in the picture's coordinates (-0x7fff..0x7fff), the turn undone: libretro
    // turns a picture counter-clockwise, (cx, cy) in the game lands at (cy, 1 - cx) for 90.
    offscreen_ = true;
    float cx = 0, cy = 0;
    for (auto &r : regions_) {
        if (r.screen[2] <= 0 || r.screen[3] <= 0) continue;
        float u = (tx_ - r.screen[0]) / r.screen[2], v = (ty_ - r.screen[1]) / r.screen[3];
        if (u < 0 || u > 1 || v < 0 || v > 1) continue;
        float a = u, b = v;
        switch (r.rotation & 3) {
        case 1: a = 1 - v, b = u; break;
        case 2: a = 1 - u, b = 1 - v; break;
        case 3: a = v, b = 1 - u; break;
        }
        cx = r.picture[0] + a * r.picture[2], cy = r.picture[1] + b * r.picture[3];
        offscreen_ = false;
        break;
    }
    auto coord = [](float f) {
        f = f < 0 ? 0 : f > 1 ? 1 : f;
        return int16_t(f * 0xfffe - 0x7fff + (f >= 0.5f ? 0.5f : -0.5f));
    };
    px_ = coord(cx), py_ = coord(cy);
    // a tap that came and went between two polls still counts, for this one
    pressed_ = (touching_ || tapped_) && !offscreen_;
    tapped_ = false;
}

int16_t Input::state(unsigned port, unsigned device, unsigned index, unsigned id) const {
    if (port != 0) return 0;
    switch (device & RETRO_DEVICE_MASK) {
    case RETRO_DEVICE_JOYPAD:
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return int16_t(buttons_);
        return id < 16 ? (buttons_ >> id) & 1 : 0;
    case RETRO_DEVICE_ANALOG:
        if (index == RETRO_DEVICE_INDEX_ANALOG_BUTTON) {
            if (id == RETRO_DEVICE_ID_JOYPAD_L2) return triggers_[0];
            if (id == RETRO_DEVICE_ID_JOYPAD_R2) return triggers_[1];
            return id < 16 && ((buttons_ >> id) & 1) ? 0x7fff : 0;
        }
        if (index <= RETRO_DEVICE_INDEX_ANALOG_RIGHT && id <= RETRO_DEVICE_ID_ANALOG_Y) return axes_[index][id];
        return 0;
    case RETRO_DEVICE_POINTER:
        if (index != 0) return 0;
        switch (id) {
        case RETRO_DEVICE_ID_POINTER_X: return offscreen_ ? -0x8000 : px_;
        case RETRO_DEVICE_ID_POINTER_Y: return offscreen_ ? -0x8000 : py_;
        case RETRO_DEVICE_ID_POINTER_PRESSED: return pressed_;
        case RETRO_DEVICE_ID_POINTER_COUNT: return pressed_ ? 1 : 0;
        case RETRO_DEVICE_ID_POINTER_IS_OFFSCREEN: return offscreen_;
        default: return 0;
        }
    default:
        return 0;
    }
}

bool Input::rumble(unsigned port, unsigned effect, uint16_t strength) {
    if (port != 0 || effect > 1 || !pad_) return false;
    if (rumble_[effect] == strength) return true;  // cores call this every frame
    rumble_[effect] = strength;
    // The system keeps a rumble going for as long as asked and cuts it when the game
    // leaves the foreground (runtime.md §3), so ask for the longest and stop with 0, 0.
    return SDL_RumbleGamepad(pad_, rumble_[0], rumble_[1], rumble_[0] || rumble_[1] ? 0xffff : 0);
}

void Input::stop_rumble() {
    rumble_[0] = rumble_[1] = 0;
    if (pad_) SDL_RumbleGamepad(pad_, 0, 0, 0);
}

}  // namespace retro
