// A GL context for cores that render with the GPU (SET_HW_RENDER), and the FBO they
// draw into. Headless (EGL surfaceless) for the bench; the front end makes the same
// FBO inside its window's context.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "libretro.h"

namespace retro {

class HwContext {
public:
    // Creates the context the core asked for (GLES 2/3 or desktop GL) and an FBO of
    // max_w x max_h, fills in the core's callbacks. Returns an error or "".
    std::string create_headless(retro_hw_render_callback &cb, unsigned max_w, unsigned max_h);
    void context_reset(retro_hw_render_callback &cb) { if (cb.context_reset) cb.context_reset(); }
    void finish();
    // The w x h picture the core drew last, top row first, RGBA.
    std::vector<uint8_t> read(unsigned w, unsigned h, bool bottom_left);
    void destroy(retro_hw_render_callback &cb);

    static uintptr_t get_current_framebuffer();
    static retro_proc_address_t get_proc_address(const char *sym);

private:
    void *display_ = nullptr, *context_ = nullptr;
};

}  // namespace retro
