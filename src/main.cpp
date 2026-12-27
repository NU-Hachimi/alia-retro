// alia-retro: runs one game with one libretro core, full screen.
//   alia-retro --core X_libretro.so [--system-dir DIR] [--save-dir DIR] [--opt key=value]...
//              [--scale fit|integer] [--layout normal|ds-hybrid] [--no-resume] [--windowed] GAME
// In a cart (the handheld, or alia-runtime on a PC) everything else comes from the
// platform: the window, the gamepad and its mapping, the sound, $ALIA_SAVE_DIR, and the
// system's pause (SIGSTOP/SIGCONT) and exit (SIGTERM → SDL_EVENT_QUIT) (runtime.md).
#include <SDL3/SDL.h>
#include <GLES3/gl3.h>

#include <signal.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "audio.h"
#include "core.h"
#include "input.h"
#include "sram.h"
#include "state.h"
#include "video.h"

namespace {

// The system's "exit" is SIGTERM, then SIGKILL 3 s later (runtime.md §7): stop the loop and
// write the saves. Our own handler: SDL only turns it into SDL_EVENT_QUIT in some setups.
std::atomic<bool> quit_signal{false};
void on_signal(int) { quit_signal = true; }

// The system's quick menu: SIGRTMIN+1 saves a snapshot of the game, SIGRTMIN+2 loads it back
// (alia-session's SaveState/LoadState). Done between two frames, the answer in a file.
std::atomic<bool> save_request{false}, load_request{false};
void on_state_signal(int sig) { (sig == SIGRTMIN + 1 ? save_request : load_request) = true; }

int fail(const std::string &what) {
    std::fprintf(stderr, "alia-retro: %s\n", what.c_str());
    return 1;
}

}  // namespace

int main(int argc, char **argv) {
    std::string so, game, save_dir;
    bool ds_hybrid = false;  // --layout ds-hybrid: two stacked DS screens, the top one large
    bool integer = false;  // --scale integer: whole-number scale instead of filling the screen
    bool windowed = std::getenv("ALIA_CART_DIR") == nullptr;
    bool resume = true;  // --no-resume: start from the beginning, not where the player left off
    auto &core = retro::Core::get();
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) { std::fprintf(stderr, "%s needs a value\n", a.c_str()); std::exit(2); }
            return argv[++i];
        };
        if (a == "--core") so = next();
        else if (a == "--system-dir") core.system_dir = next();
        else if (a == "--save-dir") save_dir = next();
        else if (a == "--windowed") windowed = true;
        else if (a == "--no-resume") resume = false;
        else if (a == "--fullscreen") windowed = false;
        else if (a == "--scale") {
            std::string v = next();
            if (v != "fit" && v != "integer") return fail("--scale fit|integer");
            integer = v == "integer";
        }
        else if (a == "--layout") {
            std::string v = next();
            if (v != "normal" && v != "ds-hybrid") return fail("--layout normal|ds-hybrid");
            ds_hybrid = v == "ds-hybrid";
        }
        else if (a == "--opt") {
            std::string kv = next();
            auto eq = kv.find('=');
            if (eq == std::string::npos) return fail("--opt key=value");
            core.overrides[kv.substr(0, eq)] = kv.substr(eq + 1);
        } else if (!a.empty() && a[0] != '-') game = a;
        else return fail("unknown option " + a);
    }
    if (so.empty() || game.empty()) return fail("usage: alia-retro --core X_libretro.so GAME");
    if (const char *d = std::getenv("ALIA_SAVE_DIR")) save_dir = d;
    core.save_dir = save_dir.empty() ? "." : save_dir;

    struct sigaction sa {};
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);
    struct sigaction sr {};
    sr.sa_handler = on_state_signal;
    sr.sa_flags = SA_RESTART;
    sigaction(SIGRTMIN + 1, &sr, nullptr);
    sigaction(SIGRTMIN + 2, &sr, nullptr);
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");

    const char *cart = std::getenv("ALIA_CART_ID");
    SDL_SetHint(SDL_HINT_APP_ID, cart ? cart : "alia-retro");  // before the video subsystem starts
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) return fail(std::string("SDL video: ") + SDL_GetError());
    // GLES 3.0 asked, Mesa gives its highest (3.1 on the handheld): GPU cores ask for GLES 2 or 3
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_Window *win = SDL_CreateWindow("alia-retro", 1280, 720,
                                       SDL_WINDOW_OPENGL | (windowed ? SDL_WINDOW_RESIZABLE : SDL_WINDOW_FULLSCREEN));
    if (!win) return fail(std::string("SDL window: ") + SDL_GetError());
    SDL_GLContext gl = SDL_GL_CreateContext(win);
    if (!gl) return fail(std::string("GL context: ") + SDL_GetError());
    SDL_GL_SetSwapInterval(1);
    std::fprintf(stderr, "GL: %s | %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));

    retro::Video video;
    std::string err = video.init();
    if (!err.empty()) return fail(err);
    if (ds_hybrid) video.set_layout(retro::Video::Layout::DsHybrid);

    core.hw_framebuffer = retro::Video::hw_framebuffer;
    core.hw_proc_address = retro::Video::hw_proc_address;
    err = core.open(so);
    if (err.empty()) err = core.load_game(game);
    if (!err.empty()) return fail(err);
    std::fprintf(stderr, "core: %s %s, %ux%u (max %ux%u), %.3f fps, %.0f Hz%s\n", core.info.library_name,
                 core.info.library_version, core.av.geometry.base_width, core.av.geometry.base_height,
                 core.av.geometry.max_width, core.av.geometry.max_height, core.av.timing.fps,
                 core.av.timing.sample_rate, core.wants_hw ? ", GPU" : "");
    if (core.wants_hw) {
        err = video.init_hw(core.hw, core.av.geometry.max_width, core.av.geometry.max_height);
        if (!err.empty()) return fail(err);
        if (core.hw.context_reset) core.hw.context_reset();
    }

    retro::Input input;
    input.init();
    retro::Sram sram;
    sram.load(save_dir);
    retro::set_state_dir(save_dir);
    retro::Audio audio;
    audio.open(core.av.timing.sample_rate);

    core.on_video = [&](const retro::Frame &f) { video.frame(f, core.format); };
    core.on_audio = [&](const int16_t *d, size_t n) { return audio.push(d, n); };
    core.on_poll = [&] { input.poll(); };
    core.on_input = [&](unsigned p, unsigned d, unsigned i, unsigned id) { return input.state(p, d, i, id); };
    core.on_rumble = [&](unsigned p, unsigned e, uint16_t s) { return input.rumble(p, e, s); };

    double fps = core.av.timing.fps > 0 ? core.av.timing.fps : 60;
    uint64_t dump_at = 0;
    std::string dump_path;
    if (const char *d = std::getenv("ALIA_RETRO_DUMP"); d && std::strchr(d, ':')) {
        dump_at = std::strtoull(d, nullptr, 10);
        dump_path = std::strchr(d, ':') + 1;
    }
    uint64_t last = SDL_GetTicksNS(), last_flush = last;
    double behind_ns = 0;
    bool running = true;
    uint64_t frames = 0, presents = 0, start = last;
    // every 10 s, a line in the cart's log: how the game is really doing
    struct {
        uint64_t since, frames, presents, underruns;
        double core_ms, core_max, q_min = 1e9;
    } st{last, 0, 0, 0, 0, 0};
    bool filled = false;  // the sound queue reached its target once, or 3 s went by
    bool dry = false;     // the queue ran empty (an underrun: counted once per gap)
    double core_ema = 0;  // ms per core frame, smoothed
    // Where the player left off: some cores only take a snapshot once they've run a frame or
    // a few (PPSSPP, mupen64plus), so try again after each frame for a couple of seconds.
    bool resume_pending = resume && retro::state_exists("resume");
    if (resume_pending) std::fprintf(stderr, "state: resuming where the player left off\n");
    while (running && !quit_signal) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT) running = false;
            input.event(e);
        }
        if (core.geometry_changed) {
            core.geometry_changed = false;
            audio.set_rate(core.av.timing.sample_rate);
            if (core.av.timing.fps > 0) fps = core.av.timing.fps;
        }

        // How many core frames this screen refresh: by the sound's queue once the output is
        // open (the game keeps its own speed on a 66 Hz screen), by the clock until then.
        int runs = 0;
        uint64_t now = SDL_GetTicksNS();
        if (audio.ready()) {
            double target = std::max(32.0, 2.5 * 1000 / fps);
            double q = audio.queued_ms();
            if (q >= target || now - start > 3'000'000'000ull) filled = true;
            if (filled) {
                st.q_min = std::min(st.q_min, q);
                if (q < 1 && !dry) st.underruns++;
                dry = q < 1;
            }
            // Two frames to catch up only when the core has the time for them: a core that
            // can't keep up anyway would just halve the screen's refresh.
            bool spare = core_ema < 0.4 * 1000 / fps;
            runs = q < target / 2 && spare ? 2 : q < target ? 1 : 0;
            audio.steer(target);
        } else {
            // after a pause (SIGSTOP) the gap is huge: don't try to catch up
            behind_ns = std::min(behind_ns + double(now - last), 1e8);
            while (behind_ns >= 1e9 / fps && runs < 3) behind_ns -= 1e9 / fps, runs++;
        }
        last = now;
        for (int i = 0; i < runs; i++) {
            uint64_t t0 = SDL_GetTicksNS();
            core.run();
            double ms = (SDL_GetTicksNS() - t0) / 1e6;
            st.core_ms += ms;
            st.core_max = std::max(st.core_max, ms);
            core_ema = core_ema ? 0.9 * core_ema + 0.1 * ms : ms;
        }
        frames += runs;
        if (resume_pending && runs) {
            std::string why = retro::load_state("resume");
            if (why.empty() || frames >= 120) {
                resume_pending = false;
                std::fprintf(stderr, "state: resume %s%s\n", why.empty() ? "ok" : "failed: ", why.c_str());
            }
        }
        if (save_request.exchange(false))
            retro::report_state("save", frames ? retro::save_state("state") : "the game hasn't started yet");
        if (load_request.exchange(false)) {
            resume_pending = false;  // the player's own snapshot wins
            retro::report_state("load", retro::load_state("state"));
        }
        if (dump_at && frames >= dump_at) {
            std::fprintf(stderr, "dump: frame %llu to %s: %s\n", (unsigned long long)frames, dump_path.c_str(),
                         video.dump_hw(dump_path.c_str()) ? "ok" : "failed");
            dump_at = 0;
        }
        st.frames += runs;

        // Nothing to run and a swap that doesn't wait (no vsync: a hidden window, some
        // compositors): don't spin a core at 100%.
        if (runs == 0 && SDL_GetTicksNS() - now < 1'000'000) SDL_DelayNS(1'000'000);

        int w, h;
        SDL_GetWindowSizeInPixels(win, &w, &h);
        video.present(w, h, core.av.geometry.aspect_ratio, core.rotation, integer);
        input.set_regions(video.regions());
        SDL_GL_SwapWindow(win);
        presents++;
        st.presents++;
        if (now - st.since >= 10'000'000'000ull) {
            double secs = (now - st.since) / 1e9;
            std::fprintf(stderr, "stats: %.2f fps (game %.2f), core %.2f ms avg %.2f max, screen %.1f Hz, "
                         "sound queue min %.0f ms, %llu underruns\n",
                         st.frames / secs, fps, st.frames ? st.core_ms / st.frames : 0.0, st.core_max,
                         st.presents / secs, st.q_min < 1e9 ? st.q_min : 0.0, (unsigned long long)st.underruns);
            st = {now, 0, 0, 0, 0, 0};
        }

        if (now - last_flush > 5'000'000'000ull) {
            sram.flush();
            last_flush = now;
        }
    }

    double secs = (SDL_GetTicksNS() - start) / 1e9;
    std::fprintf(stderr, "alia-retro: %llu frames in %.1f s (%.2f fps, game %.2f), %llu screen refreshes (%.2f Hz)\n",
                 (unsigned long long)frames, secs, frames / secs, fps, (unsigned long long)presents, presents / secs);
    sram.flush();
    // Where the player left off. Not when the old one never loaded: that would lose it.
    if (resume && frames && !resume_pending) {
        uint64_t t0 = SDL_GetTicksNS();
        std::string why = retro::save_state("resume");
        std::fprintf(stderr, "state: resume saved %s%s (%.0f ms)\n", why.empty() ? "ok" : "failed: ", why.c_str(),
                     (SDL_GetTicksNS() - t0) / 1e6);
    }
    input.stop_rumble();
    audio.close();
    if (core.wants_hw && core.hw.context_destroy) core.hw.context_destroy();
    core.close();
    SDL_GL_DestroyContext(gl);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
