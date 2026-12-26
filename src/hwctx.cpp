#include "hwctx.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>

namespace retro {

namespace {

// Everything through eglGetProcAddress: the core may have asked for desktop GL, and
// GLES's entry points from libGLESv2 aren't guaranteed to reach that context.
typedef unsigned GLenum;
typedef unsigned GLuint;
typedef int GLint;
typedef int GLsizei;
constexpr GLenum FRAMEBUFFER = 0x8D40, RENDERBUFFER = 0x8D41, TEXTURE_2D = 0x0DE1, RGBA = 0x1908,
                 UNSIGNED_BYTE = 0x1401, COLOR_ATTACHMENT0 = 0x8CE0, DEPTH24_STENCIL8 = 0x88F0,
                 DEPTH_STENCIL_ATTACHMENT = 0x821A, DEPTH_COMPONENT16 = 0x81A5, DEPTH_ATTACHMENT = 0x8D00,
                 FRAMEBUFFER_COMPLETE = 0x8CD5, TEXTURE_MIN_FILTER = 0x2801, NEAREST = 0x2600,
                 PACK_ALIGNMENT = 0x0D05;

struct Gl {
    void (*GenFramebuffers)(GLsizei, GLuint *);
    void (*BindFramebuffer)(GLenum, GLuint);
    void (*GenTextures)(GLsizei, GLuint *);
    void (*BindTexture)(GLenum, GLuint);
    void (*TexParameteri)(GLenum, GLenum, GLint);
    void (*TexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
    void (*FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
    void (*GenRenderbuffers)(GLsizei, GLuint *);
    void (*BindRenderbuffer)(GLenum, GLuint);
    void (*RenderbufferStorage)(GLenum, GLenum, GLsizei, GLsizei);
    void (*FramebufferRenderbuffer)(GLenum, GLenum, GLenum, GLuint);
    GLenum (*CheckFramebufferStatus)(GLenum);
    void (*Finish)();
    void (*PixelStorei)(GLenum, GLint);
    void (*ReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *);
} gl;

GLuint fbo;

template <typename F>
void load(F &f, const char *name) { f = reinterpret_cast<F>(eglGetProcAddress(name)); }

}  // namespace

uintptr_t HwContext::get_current_framebuffer() { return fbo; }

retro_proc_address_t HwContext::get_proc_address(const char *sym) {
    return reinterpret_cast<retro_proc_address_t>(eglGetProcAddress(sym));
}

std::string HwContext::create_headless(retro_hw_render_callback &cb, unsigned max_w, unsigned max_h) {
    auto getdisp = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
    EGLDisplay d = getdisp ? getdisp(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr) : EGL_NO_DISPLAY;
    if (d == EGL_NO_DISPLAY || !eglInitialize(d, nullptr, nullptr)) return "EGL: no surfaceless display";
    bool desktop = cb.context_type == RETRO_HW_CONTEXT_OPENGL || cb.context_type == RETRO_HW_CONTEXT_OPENGL_CORE;
    if (!eglBindAPI(desktop ? EGL_OPENGL_API : EGL_OPENGL_ES_API)) return "EGL: can't bind the API";
    EGLint cfg_attr[] = {EGL_SURFACE_TYPE, 0, EGL_RENDERABLE_TYPE, desktop ? EGL_OPENGL_BIT : EGL_OPENGL_ES3_BIT, EGL_NONE};
    EGLConfig cfg;
    EGLint n = 0;
    if (!eglChooseConfig(d, cfg_attr, &cfg, 1, &n) || n < 1) return "EGL: no config";
    std::vector<EGLint> attr;
    unsigned major = cb.version_major, minor = cb.version_minor;
    if (cb.context_type == RETRO_HW_CONTEXT_OPENGLES2) major = 2, minor = 0;
    if (cb.context_type == RETRO_HW_CONTEXT_OPENGLES3) major = 3, minor = 0;
    if (major) attr.insert(attr.end(), {EGL_CONTEXT_MAJOR_VERSION, EGLint(major), EGL_CONTEXT_MINOR_VERSION, EGLint(minor)});
    if (cb.context_type == RETRO_HW_CONTEXT_OPENGL_CORE)
        attr.insert(attr.end(), {EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT});
    attr.push_back(EGL_NONE);
    EGLContext c = eglCreateContext(d, cfg, EGL_NO_CONTEXT, attr.data());
    if (c == EGL_NO_CONTEXT) return "EGL: can't create the context the core asked for";
    if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) return "EGL: can't make it current";
    display_ = d, context_ = c;

    load(gl.GenFramebuffers, "glGenFramebuffers");
    load(gl.BindFramebuffer, "glBindFramebuffer");
    load(gl.GenTextures, "glGenTextures");
    load(gl.BindTexture, "glBindTexture");
    load(gl.TexParameteri, "glTexParameteri");
    load(gl.TexImage2D, "glTexImage2D");
    load(gl.FramebufferTexture2D, "glFramebufferTexture2D");
    load(gl.GenRenderbuffers, "glGenRenderbuffers");
    load(gl.BindRenderbuffer, "glBindRenderbuffer");
    load(gl.RenderbufferStorage, "glRenderbufferStorage");
    load(gl.FramebufferRenderbuffer, "glFramebufferRenderbuffer");
    load(gl.CheckFramebufferStatus, "glCheckFramebufferStatus");
    load(gl.Finish, "glFinish");
    load(gl.PixelStorei, "glPixelStorei");
    load(gl.ReadPixels, "glReadPixels");

    GLuint tex, rb = 0;
    gl.GenFramebuffers(1, &fbo);
    gl.BindFramebuffer(FRAMEBUFFER, fbo);
    gl.GenTextures(1, &tex);
    gl.BindTexture(TEXTURE_2D, tex);
    gl.TexParameteri(TEXTURE_2D, TEXTURE_MIN_FILTER, NEAREST);
    gl.TexImage2D(TEXTURE_2D, 0, RGBA, max_w, max_h, 0, RGBA, UNSIGNED_BYTE, nullptr);
    gl.FramebufferTexture2D(FRAMEBUFFER, COLOR_ATTACHMENT0, TEXTURE_2D, tex, 0);
    if (cb.depth) {
        gl.GenRenderbuffers(1, &rb);
        gl.BindRenderbuffer(RENDERBUFFER, rb);
        gl.RenderbufferStorage(RENDERBUFFER, cb.stencil ? DEPTH24_STENCIL8 : DEPTH_COMPONENT16, max_w, max_h);
        gl.FramebufferRenderbuffer(FRAMEBUFFER, cb.stencil ? DEPTH_STENCIL_ATTACHMENT : DEPTH_ATTACHMENT, RENDERBUFFER, rb);
    }
    if (gl.CheckFramebufferStatus(FRAMEBUFFER) != FRAMEBUFFER_COMPLETE) return "GL: the FBO is incomplete";

    return "";
}

void HwContext::finish() { gl.Finish(); }

std::vector<uint8_t> HwContext::read(unsigned w, unsigned h, bool bottom_left) {
    std::vector<uint8_t> px(size_t(w) * h * 4), out(px.size());
    gl.BindFramebuffer(FRAMEBUFFER, fbo);
    gl.PixelStorei(PACK_ALIGNMENT, 1);
    gl.ReadPixels(0, 0, w, h, RGBA, UNSIGNED_BYTE, px.data());
    for (unsigned y = 0; y < h; y++) {
        unsigned src = bottom_left ? h - 1 - y : y;
        std::copy(px.begin() + size_t(src) * w * 4, px.begin() + size_t(src + 1) * w * 4, out.begin() + size_t(y) * w * 4);
    }
    return out;
}

void HwContext::destroy(retro_hw_render_callback &cb) {
    if (cb.context_destroy) cb.context_destroy();
    if (display_) {
        eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(display_, context_);
        eglTerminate(display_);
    }
}

}  // namespace retro
