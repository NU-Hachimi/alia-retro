#include "video.h"

#include <GLES3/gl3.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace retro {

namespace {

GLuint hw_fbo;

// A GPU core's GL state, kept across our draw on its context. Some cores cache what they last
// set and never look again (GLideN64: its last framebuffer still "bound", its picture went to
// the window and our clear wiped it). RetroArch leaves the core's FBO bound; here everything
// our draw touches goes back as it was, so the core sees its context untouched.
struct GlState {
    GLint draw_fb, read_fb, program, vao, array_buffer, active_tex, tex0, sampler0, viewport[4];
    GLboolean color_mask[4], caps[5];
    static constexpr GLenum cap_ids[5] = {GL_DEPTH_TEST, GL_STENCIL_TEST, GL_BLEND, GL_SCISSOR_TEST, GL_CULL_FACE};
    void save() {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_fb);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_fb);
        glGetIntegerv(GL_CURRENT_PROGRAM, &program);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &array_buffer);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &active_tex);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex0);
        glGetIntegerv(GL_SAMPLER_BINDING, &sampler0);
        glGetIntegerv(GL_VIEWPORT, viewport);
        glGetBooleanv(GL_COLOR_WRITEMASK, color_mask);
        for (int i = 0; i < 5; i++) caps[i] = glIsEnabled(cap_ids[i]);
        glGetFloatv(GL_COLOR_CLEAR_VALUE, clear_f);
    }
    void restore() {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, draw_fb);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, read_fb);
        glUseProgram(program);
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, array_buffer);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex0);
        glBindSampler(0, sampler0);
        glActiveTexture(active_tex);
        glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        glClearColor(clear_f[0], clear_f[1], clear_f[2], clear_f[3]);
        glColorMask(color_mask[0], color_mask[1], color_mask[2], color_mask[3]);
        for (int i = 0; i < 5; i++) (caps[i] ? glEnable : glDisable)(cap_ids[i]);
    }
    GLfloat clear_f[4];
};

const char *kVertex = R"(#version 300 es
layout(location = 0) in vec2 pos;
layout(location = 1) in vec2 uv;
out vec2 v_uv;
void main() { v_uv = uv; gl_Position = vec4(pos, 0.0, 1.0); }
)";

// Sharp bilinear: nearest inside each source pixel, a one-pixel-wide blend at the edges.
// At a whole-number scale it is plain nearest.
const char *kFragment = R"(#version 300 es
precision highp float;
uniform sampler2D tex;
uniform vec2 size;     // texture size in texels
uniform vec2 scale;    // screen pixels per source pixel, per axis
in vec2 v_uv;
out vec4 color;
void main() {
    vec2 texel = v_uv * size;
    vec2 f = fract(texel) - 0.5;
    vec2 r = 0.5 - 0.5 / max(scale, vec2(1.0));
    f = (f - clamp(f, -r, r)) * scale + 0.5;
    color = vec4(texture(tex, (floor(texel) + f) / size).rgb, 1.0);
}
)";

GLuint compile(GLenum type, const char *src, std::string &err) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        err = log;
    }
    return s;
}

}  // namespace

uintptr_t Video::hw_framebuffer() { return hw_fbo; }

bool Video::dump_hw(const char *path) {
    if (!hw_ || !pic_w_) return false;
    GlState st;
    st.save();
    std::vector<uint8_t> px(size_t(pic_w_) * pic_h_ * 4);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, hw_fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, pic_w_, pic_h_, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    st.restore();
    FILE *f = std::fopen(path, "wb");
    if (!f) return false;
    std::fprintf(f, "P6\n%u %u\n255\n", pic_w_, pic_h_);
    for (unsigned y = 0; y < pic_h_; y++) {
        unsigned row = bottom_left_ ? pic_h_ - 1 - y : y;
        for (unsigned x = 0; x < pic_w_; x++) std::fwrite(&px[(size_t(row) * pic_w_ + x) * 4], 1, 3, f);
    }
    std::fclose(f);
    return true;
}

retro_proc_address_t Video::hw_proc_address(const char *sym) {
    return reinterpret_cast<retro_proc_address_t>(SDL_GL_GetProcAddress(sym));
}

std::string Video::init() {
    std::string err;
    GLuint vs = compile(GL_VERTEX_SHADER, kVertex, err);
    GLuint fs = compile(GL_FRAGMENT_SHADER, kFragment, err);
    if (!err.empty()) return "shader: " + err;
    prog_ = glCreateProgram();
    glAttachShader(prog_, vs);
    glAttachShader(prog_, fs);
    glLinkProgram(prog_);
    GLint ok = 0;
    glGetProgramiv(prog_, GL_LINK_STATUS, &ok);
    if (!ok) return "shader: link failed";
    u_tex_ = glGetUniformLocation(prog_, "tex");
    u_size_ = glGetUniformLocation(prog_, "size");
    u_scale_ = glGetUniformLocation(prog_, "scale");
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, 16 * sizeof(float), nullptr, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void *>(2 * sizeof(float)));
    glBindVertexArray(0);
    glGenTextures(1, &tex_);
    return "";
}

std::string Video::init_hw(const retro_hw_render_callback &cb, unsigned max_w, unsigned max_h) {
    hw_ = true;
    bottom_left_ = cb.bottom_left_origin;
    glBindTexture(GL_TEXTURE_2D, tex_);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, max_w, max_h);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    tex_w_ = max_w, tex_h_ = max_h;
    glGenFramebuffers(1, &hw_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, hw_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex_, 0);
    if (cb.depth) {
        GLuint rb;
        glGenRenderbuffers(1, &rb);
        glBindRenderbuffer(GL_RENDERBUFFER, rb);
        glRenderbufferStorage(GL_RENDERBUFFER, cb.stencil ? GL_DEPTH24_STENCIL8 : GL_DEPTH_COMPONENT24, max_w, max_h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, cb.stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT,
                                  GL_RENDERBUFFER, rb);
    }
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    // The core starts on a context in GL's default state, as if it were its own: some take
    // that for granted and only call GL when what they track changes (glsm in Mupen64Plus:
    // our VBO still bound took its client-side vertex arrays, and the picture was black).
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glUseProgram(0);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    return st == GL_FRAMEBUFFER_COMPLETE ? "" : "GL: the core's FBO is incomplete";
}

void Video::ensure_texture(unsigned w, unsigned h, retro_pixel_format format) {
    if (w <= tex_w_ && h <= tex_h_ && format == tex_format_) return;
    // a new texture object: glTexStorage2D's are immutable
    glDeleteTextures(1, &tex_);
    glGenTextures(1, &tex_);
    tex_w_ = std::max(w, tex_w_), tex_h_ = std::max(h, tex_h_);
    tex_format_ = format;
    glBindTexture(GL_TEXTURE_2D, tex_);
    glTexStorage2D(GL_TEXTURE_2D, 1, format == RETRO_PIXEL_FORMAT_XRGB8888 ? GL_RGBA8 : GL_RGB565, tex_w_, tex_h_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (format == RETRO_PIXEL_FORMAT_XRGB8888) {  // 0xXXRRGGBB in memory is B, G, R, X
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
    }
}

void Video::frame(const Frame &f, retro_pixel_format format) {
    if (f.dupe) return;
    pic_w_ = f.w, pic_h_ = f.h;
    if (f.hw) return;
    ensure_texture(f.w, f.h, format == RETRO_PIXEL_FORMAT_0RGB1555 ? RETRO_PIXEL_FORMAT_RGB565 : format);
    glBindTexture(GL_TEXTURE_2D, tex_);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    if (format == RETRO_PIXEL_FORMAT_XRGB8888) {
        glPixelStorei(GL_UNPACK_ROW_LENGTH, f.pitch / 4);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, f.w, f.h, GL_RGBA, GL_UNSIGNED_BYTE, f.data);
    } else if (format == RETRO_PIXEL_FORMAT_RGB565) {
        glPixelStorei(GL_UNPACK_ROW_LENGTH, f.pitch / 2);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, f.w, f.h, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, f.data);
    } else {
        convert_.resize(size_t(f.w) * f.h);
        for (unsigned y = 0; y < f.h; y++) {
            auto *row = reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(f.data) + y * f.pitch);
            for (unsigned x = 0; x < f.w; x++) {
                uint16_t p = row[x];
                convert_[y * f.w + x] = ((p & 0x7c00) << 1) | ((p & 0x03e0) << 1) | (p & 0x001f);
            }
        }
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, f.w, f.h, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, convert_.data());
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

void Video::present(int w, int h, float aspect, unsigned rotation, bool integer) {
    GlState core_state;
    if (hw_) core_state.save();
    draw(w, h, aspect, rotation, integer);
    if (hw_) core_state.restore();
}

void Video::draw(int w, int h, float aspect, unsigned rotation, bool integer) {
    // A GPU core may have left any state behind: set everything this draw depends on.
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, w, h);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    regions_.clear();
    if (!pic_w_) return;

    glUseProgram(prog_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_);
    glBindSampler(0, 0);
    glUniform1i(u_tex_, 0);
    glUniform2f(u_size_, tex_w_, tex_h_);

    float pw = pic_w_, ph = pic_h_;
    if (layout_ == Layout::DsHybrid && pic_w_ * 3 == pic_h_ * 2) {
        // Two DS screens stacked (the core's top-bottom layout, no gap): the top one large on
        // the left, both small on the right, 1024x576 together (16:9). The core composing this
        // itself costs ~4 ms a frame on the CPU; here it's three quads.
        float ch = std::round(std::min<float>(h, w * 9.0f / 16)), cw = std::round(ch * 16 / 9);
        float cx = std::round((w - cw) / 2), cy = std::round((h - ch) / 2);
        float big = std::round(cw * 0.75f), small_h = std::round(ch / 3);
        Rect top{0, 0, pw, ph / 2}, bottom{0, ph / 2, pw, ph / 2};
        quad(w, h, {cx, cy, big, ch}, top, 0);
        quad(w, h, {cx + big, cy, cw - big, small_h}, top, 0);
        Rect touch{cx + big, cy + ch - small_h, cw - big, small_h};
        quad(w, h, touch, bottom, 0);
        regions_.push_back({{touch.x / w, touch.y / h, touch.w / w, touch.h / h}, {0, 0.5f, 1, 0.5f}});
        view_[0] = cx / w, view_[1] = cy / h, view_[2] = cw / w, view_[3] = ch / h;
    } else {
        // the picture's shape on screen: the core's aspect ratio, turned if the game is rotated
        bool turned = rotation & 1;
        float src_h = turned ? pw : ph;
        float a = aspect > 0 ? aspect : pw / ph;
        if (turned) a = 1 / a;
        // As large as the screen allows at the game's aspect ratio (sharp bilinear keeps the
        // pixels crisp at any scale); or, asked for, the largest whole-number scale of the height.
        float dh = std::min<float>(h, w / a);
        if (integer && std::floor(dh / src_h) >= 1) dh = std::floor(dh / src_h) * src_h;
        float dw = std::round(dh * a);
        dh = std::round(dh);
        Rect dst{(w - dw) / 2, (h - dh) / 2, dw, dh};
        quad(w, h, dst, {0, 0, pw, ph}, rotation);
        view_[0] = dst.x / w, view_[1] = dst.y / h, view_[2] = dw / w, view_[3] = dh / h;
        regions_.push_back({{view_[0], view_[1], view_[2], view_[3]}, {0, 0, 1, 1}, rotation & 3});
    }
    glBindVertexArray(0);
}

void Video::quad(int w, int h, Rect dst, Rect src, unsigned rotation) {
    bool turned = rotation & 1;
    float x0 = dst.x / w * 2 - 1, x1 = (dst.x + dst.w) / w * 2 - 1;
    float y1 = 1 - dst.y / h * 2, y0 = 1 - (dst.y + dst.h) / h * 2;  // GL's y goes up
    float u0 = src.x / tex_w_, u1 = (src.x + src.w) / tex_w_;
    float vt = src.y / tex_h_, vb = (src.y + src.h) / tex_h_;  // texture v at the picture's top and bottom
    if (hw_ && bottom_left_) {  // a GPU core's picture is upside down, from the FBO's bottom
        vt = (pic_h_ - src.y) / tex_h_, vb = (pic_h_ - src.y - src.h) / tex_h_;
    }
    // corners: bottom-left, bottom-right, top-left, top-right (triangle strip)
    float uv[4][2] = {{u0, vb}, {u1, vb}, {u0, vt}, {u1, vt}};
    // libretro's rotation is counter-clockwise: rotate which texture corner lands where
    static const int order[4][4] = {{0, 1, 2, 3}, {2, 0, 3, 1}, {3, 2, 1, 0}, {1, 3, 0, 2}};
    const int *o = order[rotation & 3];
    float pos[4][2] = {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y1}};
    float v[16];
    for (int i = 0; i < 4; i++) {
        v[i * 4 + 0] = pos[i][0], v[i * 4 + 1] = pos[i][1];
        v[i * 4 + 2] = uv[o[i]][0], v[i * 4 + 3] = uv[o[i]][1];
    }
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof v, v);
    // screen pixels per picture pixel; texture x lands on the screen's y when the game is turned
    glUniform2f(u_scale_, (turned ? dst.h : dst.w) / src.w, (turned ? dst.w : dst.h) / src.h);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

}  // namespace retro
