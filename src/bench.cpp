// alia-retro-bench: how fast a core runs a game on this machine, with no picture, no
// sound device and no frame limit. Prints one line of key=value per run.
//   alia-retro-bench --core X_libretro.so [--frames N] [--warmup N (paced)] [--opt k=v]...
//                    [--tap BUTTON@FRAME]... [--dump FILE.ppm] GAME
#include <sys/resource.h>
#include <time.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <chrono>
#include <thread>
#include <vector>

#include "core.h"
#include "hwctx.h"

static double now_ms() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static double cpu_ms() {  // all threads of this process
    rusage r;
    getrusage(RUSAGE_SELF, &r);
    return (r.ru_utime.tv_sec + r.ru_stime.tv_sec) * 1e3 + (r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e3;
}

static const char *button_names[] = {"b", "y", "select", "start", "up", "down", "left", "right",
                                     "a", "x", "l", "r", "l2", "r2", "l3", "r3"};

int main(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);  // the result line survives a crash at exit
    std::string so, game, dump;
    bool list_options = false;
    int frames = 1800, warmup = 120;
    std::vector<std::pair<int, int>> taps;  // (frame, button id)
    auto &core = retro::Core::get();
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) { std::fprintf(stderr, "%s needs a value\n", a.c_str()); std::exit(2); }
            return argv[++i];
        };
        if (a == "--core") so = next();
        else if (a == "--frames") frames = std::atoi(next().c_str());
        else if (a == "--warmup") warmup = std::atoi(next().c_str());
        else if (a == "--dump") dump = next();
        else if (a == "--options") list_options = true;
        else if (a == "--system-dir") core.system_dir = next();
        else if (a == "--save-dir") core.save_dir = next();
        else if (a == "--opt") {
            std::string kv = next();
            auto eq = kv.find('=');
            if (eq == std::string::npos) { std::fprintf(stderr, "--opt key=value\n"); return 2; }
            core.overrides[kv.substr(0, eq)] = kv.substr(eq + 1);
        } else if (a == "--tap") {
            std::string t = next();
            auto at = t.find('@');
            int id = -1;
            for (int b = 0; b < 16; b++)
                if (t.substr(0, at) == button_names[b]) id = b;
            if (id < 0 || at == std::string::npos) { std::fprintf(stderr, "--tap BUTTON@FRAME\n"); return 2; }
            taps.push_back({std::atoi(t.c_str() + at + 1), id});
        } else if (!a.empty() && a[0] != '-') game = a;
        else { std::fprintf(stderr, "unknown option %s\n", a.c_str()); return 2; }
    }
    if (so.empty() || game.empty()) {
        std::fprintf(stderr, "usage: %s --core X_libretro.so [--frames N] GAME\n", argv[0]);
        return 2;
    }

    core.hw_framebuffer = retro::HwContext::get_current_framebuffer;
    core.hw_proc_address = retro::HwContext::get_proc_address;
    core.allow_desktop_gl = true;
    std::string err = core.open(so);
    if (err.empty()) err = core.load_game(game);
    if (!err.empty()) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    if (list_options)
        for (auto &[k, v] : core.options()) std::fprintf(stderr, "option %s=%s\n", k.c_str(), v.c_str());
    retro::HwContext hw;
    if (core.wants_hw) {
        std::fprintf(stderr, "hw: context_type=%d version=%u.%u depth=%d stencil=%d bottom_left=%d\n", core.hw.context_type,
                     core.hw.version_major, core.hw.version_minor, core.hw.depth, core.hw.stencil, core.hw.bottom_left_origin);
        err = hw.create_headless(core.hw, core.av.geometry.max_width, core.av.geometry.max_height);
        if (!err.empty()) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        hw.context_reset(core.hw);
    }

    int frame = 0;
    long video = 0, dupes = 0, samples = 0;
    unsigned w = 0, h = 0;
    std::vector<uint8_t> sink(1024 * 1024 * 4);
    retro::Frame last;
    core.on_video = [&](const retro::Frame &f) {
        video++;
        if (f.dupe) { dupes++; return; }
        w = f.w, h = f.h;
        if (f.hw) return;
        last = f;
        // what a front end does anyway: copy the picture out (to a texture upload buffer)
        size_t row = f.w * (core.format == RETRO_PIXEL_FORMAT_XRGB8888 ? 4 : 2);
        for (unsigned y = 0; y < f.h && (y + 1) * row <= sink.size(); y++)
            std::memcpy(sink.data() + y * row, static_cast<const uint8_t *>(f.data) + y * f.pitch, row);
    };
    core.on_audio = [&](const int16_t *, size_t n) { samples += n; return n; };
    core.on_input = [&](unsigned port, unsigned device, unsigned, unsigned id) -> int16_t {
        if (port || device != RETRO_DEVICE_JOYPAD) return 0;
        int16_t mask = 0;
        for (auto &t : taps)
            if (frame >= t.first && frame < t.first + 6) mask |= 1 << t.second;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return mask;
        return (mask >> id) & 1;
    };

    // Warm-up at the game's own pace: PPSSPP boots on a thread, in wall time, and a
    // game's intro waits for it; unpaced, the measured frames could all be before boot.
    for (double next = now_ms(); frame < warmup; frame++) {
        core.run();
        next += 1000.0 / core.av.timing.fps;
        double wait = next - now_ms();
        if (wait > 0) std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(wait));
    }
    video = dupes = samples = 0;
    std::vector<double> t(frames);
    double start = now_ms(), cpu_start = cpu_ms();
    for (int i = 0; i < frames; i++, frame++) {
        double a = now_ms();
        core.run();
        if (core.wants_hw) hw.finish();  // the GPU's time counts too
        t[i] = now_ms() - a;
    }
    double total = now_ms() - start, cpu = cpu_ms() - cpu_start;
    std::vector<double> s = t;
    std::sort(s.begin(), s.end());
    double fps = core.av.timing.fps;
    double avg = total / frames;
    std::printf("core=%s version=%s game=%s frames=%d size=%ux%u fps_target=%.3f rate=%.0f "
                "ms_avg=%.3f ms_p50=%.3f ms_p95=%.3f ms_p99=%.3f ms_max=%.3f speed=%.2fx "
                "budget=%.0f%% cpu_ms=%.3f video=%ld dupes=%ld audio_per_frame=%.1f\n",
                core.info.library_name, core.info.library_version, game.substr(game.rfind('/') + 1).c_str(),
                frames, w, h, fps, core.av.timing.sample_rate, avg, s[frames / 2], s[frames * 95 / 100],
                s[frames * 99 / 100], s.back(), (1000.0 / fps) / avg, avg / (1000.0 / fps) * 100, cpu / frames, video, dupes,
                double(samples) / frames);
    if (!dump.empty() && w && h) {
        std::vector<uint8_t> rgba;
        if (core.wants_hw) rgba = hw.read(w, h, core.hw.bottom_left_origin);
        else if (last.data) {
            rgba.resize(size_t(w) * h * 4);
            for (unsigned y = 0; y < h; y++)
                for (unsigned x = 0; x < w; x++) {
                    const uint8_t *row = static_cast<const uint8_t *>(last.data) + y * last.pitch;
                    uint8_t *o = &rgba[(size_t(y) * w + x) * 4];
                    if (core.format == RETRO_PIXEL_FORMAT_XRGB8888) {
                        uint32_t p = reinterpret_cast<const uint32_t *>(row)[x];
                        o[0] = p >> 16, o[1] = p >> 8, o[2] = p;
                    } else {
                        uint16_t p = reinterpret_cast<const uint16_t *>(row)[x];
                        if (core.format == RETRO_PIXEL_FORMAT_RGB565)
                            o[0] = (p >> 11) << 3, o[1] = ((p >> 5) & 63) << 2, o[2] = (p & 31) << 3;
                        else
                            o[0] = ((p >> 10) & 31) << 3, o[1] = ((p >> 5) & 31) << 3, o[2] = (p & 31) << 3;
                    }
                }
        }
        if (FILE *f = std::fopen(dump.c_str(), "wb")) {
            std::fprintf(f, "P6\n%u %u\n255\n", w, h);
            for (size_t i = 0; i < rgba.size(); i += 4) std::fwrite(&rgba[i], 1, 3, f);
            std::fclose(f);
        }
    }
    if (core.wants_hw) hw.destroy(core.hw);
    core.close();
    return 0;
}
