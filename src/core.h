// A libretro core: dlopen, the environment callback, core options.
// One core per process (libretro's callbacks are plain functions, so the
// instance is a singleton).
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "libretro.h"

namespace retro {

struct Frame {               // the last picture the core gave us (software cores)
    const void *data = nullptr;
    unsigned w = 0, h = 0;
    size_t pitch = 0;
    bool dupe = false;        // the core repeated the previous frame (data == nullptr)
    bool hw = false;          // drawn into the HW render FBO (RETRO_HW_FRAME_BUFFER_VALID)
};

class Core {
public:
    static Core &get();

    // Loads the .so and calls retro_init. Returns an error message, or "".
    std::string open(const std::string &so);
    std::string load_game(const std::string &path);
    void run() { run_(); }
    // unload_game + deinit. A HW core's context_destroy comes first, as in RetroArch
    // (PPSSPP deletes what context_destroy uses when it unloads).
    void close();

    // Front-end side callbacks; a null callback drops the data.
    std::function<void(const Frame &)> on_video;
    std::function<size_t(const int16_t *, size_t frames)> on_audio;
    std::function<int16_t(unsigned port, unsigned device, unsigned index, unsigned id)> on_input;
    std::function<void()> on_poll;
    std::function<bool(unsigned port, unsigned effect, uint16_t strength)> on_rumble;

    // Option overrides (key -> value), applied over the core's defaults.
    std::map<std::string, std::string> overrides;
    std::string system_dir = ".", save_dir = ".";

    retro_system_info info{};
    retro_system_av_info av{};
    retro_pixel_format format = RETRO_PIXEL_FORMAT_0RGB1555;
    retro_hw_render_callback hw{};
    bool wants_hw = false;
    // Set before load_game: written into the core's own retro_hw_render_callback when it
    // asks for a context (the core calls them through its struct, not ours).
    retro_hw_get_current_framebuffer_t hw_framebuffer = nullptr;
    retro_hw_get_proc_address_t hw_proc_address = nullptr;
    bool allow_desktop_gl = false;   // the bench's headless EGL can; the window is GLES only
    unsigned rotation = 0;    // multiples of 90° counter-clockwise
    bool geometry_changed = false;

    void *memory(unsigned id, size_t *size);
    std::vector<uint8_t> serialize();
    bool unserialize(const std::vector<uint8_t> &);
    void reset() { reset_(); }

    const std::map<std::string, std::string> &options() const { return values_; }

private:
    Core() = default;
    bool environment(unsigned cmd, void *data);
    void set_default(const char *key, const char *value);
    static bool env_cb(unsigned cmd, void *data);
    static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch);
    static void audio_cb(int16_t l, int16_t r);
    static size_t audio_batch_cb(const int16_t *data, size_t frames);
    static void poll_cb();
    static int16_t input_cb(unsigned port, unsigned device, unsigned index, unsigned id);
    static bool rumble_cb(unsigned port, retro_rumble_effect effect, uint16_t strength);

    void *dl_ = nullptr;
    bool game_loaded_ = false;
    std::map<std::string, std::string> values_;
    bool options_dirty_ = true;
    std::string game_path_;
    // the game file mapped, not read: a 512 MB NDS game would otherwise sit in memory twice
    // (ours, and the core's own copy); pages the core never touches never load
    void *map_ = nullptr;
    size_t map_size_ = 0;

    void (*init_)() = nullptr;
    void (*deinit_)() = nullptr;
    void (*get_system_info_)(retro_system_info *) = nullptr;
    void (*get_system_av_info_)(retro_system_av_info *) = nullptr;
    void (*set_environment_)(retro_environment_t) = nullptr;
    void (*set_video_refresh_)(retro_video_refresh_t) = nullptr;
    void (*set_audio_sample_)(retro_audio_sample_t) = nullptr;
    void (*set_audio_sample_batch_)(retro_audio_sample_batch_t) = nullptr;
    void (*set_input_poll_)(retro_input_poll_t) = nullptr;
    void (*set_input_state_)(retro_input_state_t) = nullptr;
    void (*set_controller_port_device_)(unsigned, unsigned) = nullptr;
    bool (*load_game_)(const retro_game_info *) = nullptr;
    void (*unload_game_)() = nullptr;
    void (*run_)() = nullptr;
    void (*reset_)() = nullptr;
    size_t (*serialize_size_)() = nullptr;
    bool (*serialize_)(void *, size_t) = nullptr;
    bool (*unserialize_)(const void *, size_t) = nullptr;
    void *(*get_memory_data_)(unsigned) = nullptr;
    size_t (*get_memory_size_)(unsigned) = nullptr;
};

}  // namespace retro
