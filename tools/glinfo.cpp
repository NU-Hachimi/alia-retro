// glinfo: the highest GLES and desktop GL versions this machine's driver gives (EGL, headless).
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdio>
#include <initializer_list>

typedef const unsigned char *(*GetString)(unsigned);

static void try_ctx(EGLDisplay d, EGLenum api, EGLint bit, int major, int minor, bool core) {
    eglBindAPI(api);
    EGLint ca[] = {EGL_SURFACE_TYPE, 0, EGL_RENDERABLE_TYPE, bit, EGL_NONE};
    EGLConfig cfg; EGLint n;
    if (!eglChooseConfig(d, ca, &cfg, 1, &n) || !n) return;
    EGLint at[] = {EGL_CONTEXT_MAJOR_VERSION, major, EGL_CONTEXT_MINOR_VERSION, minor,
                   core ? EGL_CONTEXT_OPENGL_PROFILE_MASK : EGL_NONE, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    EGLContext c = eglCreateContext(d, cfg, EGL_NO_CONTEXT, at);
    if (c == EGL_NO_CONTEXT) { std::printf("%-16s %d.%d: no\n", api == EGL_OPENGL_ES_API ? "GLES" : core ? "GL core" : "GL compat", major, minor); return; }
    eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
    auto gs = reinterpret_cast<GetString>(eglGetProcAddress("glGetString"));
    std::printf("%-16s %d.%d: yes  %s | GLSL %s | %s\n", api == EGL_OPENGL_ES_API ? "GLES" : core ? "GL core" : "GL compat", major, minor,
                gs(0x1F02), gs(0x8B8C), gs(0x1F01));
    eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(d, c);
}

int main() {
    auto gp = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
    EGLDisplay d = gp(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    EGLint ma, mi;
    eglInitialize(d, &ma, &mi);
    std::printf("EGL %d.%d %s\n", ma, mi, eglQueryString(d, EGL_VERSION));
    for (int m : {0, 1, 2}) try_ctx(d, EGL_OPENGL_ES_API, EGL_OPENGL_ES3_BIT, 3, m, false);
    for (int m : {1, 2, 3}) try_ctx(d, EGL_OPENGL_API, EGL_OPENGL_BIT, 3, m, true);
    try_ctx(d, EGL_OPENGL_API, EGL_OPENGL_BIT, 4, 0, true);
    try_ctx(d, EGL_OPENGL_API, EGL_OPENGL_BIT, 3, 0, false);
}
