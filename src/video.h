// The picture: uploads a software core's frames, or gives a GPU core an FBO, and draws
// the result on the window, scaled by whole numbers when it fits (sharp bilinear when it
// doesn't), in the game's aspect ratio.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core.h"
#include "input.h"

namespace retro {

class Video {
public:
    // In the window's current GLES context.
    std::string init();
    // A GPU core: an FBO big enough for the core's largest picture; call before the
    // core's context_reset.
    std::string init_hw(const retro_hw_render_callback &cb, unsigned max_w, unsigned max_h);

    void frame(const Frame &f, retro_pixel_format format);  // from the core's video callback
    // Draws the last picture into the window's w x h default framebuffer.
    void present(int w, int h, float aspect, unsigned rotation, bool integer = false);

    // Debugging (ALIA_RETRO_DUMP=FRAME:FILE): a GPU core's last picture as a PPM.
    bool dump_hw(const char *path);
    static uintptr_t hw_framebuffer();
    static retro_proc_address_t hw_proc_address(const char *sym);

    bool has_picture() const { return pic_w_ > 0; }
    // where the last present put the picture: x, y, w, h as fractions of the window
    const float *view() const { return view_; }
    // How touches reach the game: parts of the window (fractions of it) showing parts of the
    // picture (fractions of it), turned by the game's rotation.
    using Region = TouchRegion;
    const std::vector<Region> &regions() const { return regions_; }
    // ds-hybrid: a picture of two DS screens stacked shown as a large top screen and both
    // small on the right (melonDS DS's hybrid layout, drawn by the GPU)
    enum class Layout { Normal, DsHybrid };
    void set_layout(Layout l) { layout_ = l; }

private:
    struct Rect {
        float x, y, w, h;
    };
    void draw(int w, int h, float aspect, unsigned rotation, bool integer);
    void quad(int w, int h, Rect dst, Rect src, unsigned rotation);
    Layout layout_ = Layout::Normal;
    std::vector<Region> regions_;
    void ensure_texture(unsigned w, unsigned h, retro_pixel_format format);

    unsigned prog_ = 0, vao_ = 0, vbo_ = 0, tex_ = 0;
    int u_tex_ = -1, u_size_ = -1, u_scale_ = -1;
    unsigned tex_w_ = 0, tex_h_ = 0;
    retro_pixel_format tex_format_ = RETRO_PIXEL_FORMAT_UNKNOWN;
    float view_[4] = {0, 0, 1, 1};
    unsigned pic_w_ = 0, pic_h_ = 0;    // the picture's size in the texture
    bool hw_ = false, bottom_left_ = false;
    std::vector<uint16_t> convert_;     // 0RGB1555 -> RGB565
};

}  // namespace retro
