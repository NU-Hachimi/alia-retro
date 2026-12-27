#include "core.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace retro {

namespace {

void log_cb(retro_log_level level, const char *fmt, ...) {
    static const char *names[] = {"debug", "info", "warn", "error"};
    if (level < RETRO_LOG_INFO && !getenv("ALIA_RETRO_DEBUG")) return;
    std::fprintf(stderr, "core %s: ", names[level < 4 ? level : 3]);
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(stderr, fmt, ap);
    va_end(ap);
}

// "Description; first|second|third" -> "first"
std::string first_value(const char *spec) {
    const char *semi = std::strchr(spec, ';');
    if (!semi) return "";
    semi++;
    while (*semi == ' ') semi++;
    const char *bar = std::strchr(semi, '|');
    return bar ? std::string(semi, bar) : std::string(semi);
}

}  // namespace

Core &Core::get() {
    static Core core;
    return core;
}

template <typename F>
static bool sym(void *dl, const char *name, F &out) {
    out = reinterpret_cast<F>(dlsym(dl, name));
    return out != nullptr;
}

std::string Core::open(const std::string &so) {
    dl_ = dlopen(so.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!dl_) return std::string("dlopen: ") + dlerror();
    bool ok = sym(dl_, "retro_init", init_) && sym(dl_, "retro_deinit", deinit_) &&
              sym(dl_, "retro_get_system_info", get_system_info_) &&
              sym(dl_, "retro_get_system_av_info", get_system_av_info_) &&
              sym(dl_, "retro_set_environment", set_environment_) &&
              sym(dl_, "retro_set_video_refresh", set_video_refresh_) &&
              sym(dl_, "retro_set_audio_sample", set_audio_sample_) &&
              sym(dl_, "retro_set_audio_sample_batch", set_audio_sample_batch_) &&
              sym(dl_, "retro_set_input_poll", set_input_poll_) &&
              sym(dl_, "retro_set_input_state", set_input_state_) &&
              sym(dl_, "retro_set_controller_port_device", set_controller_port_device_) &&
              sym(dl_, "retro_load_game", load_game_) && sym(dl_, "retro_unload_game", unload_game_) &&
              sym(dl_, "retro_run", run_) && sym(dl_, "retro_reset", reset_) &&
              sym(dl_, "retro_serialize_size", serialize_size_) && sym(dl_, "retro_serialize", serialize_) &&
              sym(dl_, "retro_unserialize", unserialize_) &&
              sym(dl_, "retro_get_memory_data", get_memory_data_) &&
              sym(dl_, "retro_get_memory_size", get_memory_size_);
    if (!ok) return "not a libretro core (missing symbols)";
    set_environment_(env_cb);
    get_system_info_(&info);
    init_();
    set_video_refresh_(video_cb);
    set_audio_sample_(audio_cb);
    set_audio_sample_batch_(audio_batch_cb);
    set_input_poll_(poll_cb);
    set_input_state_(input_cb);
    return "";
}

std::string Core::load_game(const std::string &path) {
    game_path_ = path;
    retro_game_info gi{};
    gi.path = game_path_.c_str();
    if (!info.need_fullpath) {
        int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) return "cannot read " + path + ": " + std::strerror(errno);
        struct stat st {};
        fstat(fd, &st);
        map_size_ = st.st_size;
        if (map_size_) {
            map_ = mmap(nullptr, map_size_, PROT_READ, MAP_PRIVATE, fd, 0);
            if (map_ == MAP_FAILED) map_ = nullptr;
        }
        ::close(fd);
        if (map_size_ && !map_) return "cannot map " + path + ": " + std::strerror(errno);
        gi.data = map_;
        gi.size = map_size_;
    }
    if (!load_game_(&gi)) return "the core refused the game";
    game_loaded_ = true;
    get_system_av_info_(&av);
    set_controller_port_device_(0, RETRO_DEVICE_JOYPAD);
    return "";
}

void Core::close() {
    if (!dl_) return;
    if (game_loaded_) unload_game_();
    game_loaded_ = false;
    deinit_();
    if (map_) munmap(map_, map_size_);
    map_ = nullptr;
    // Cores keep static state that doesn't survive a dlclose/dlopen cycle: leave it mapped.
}

void *Core::memory(unsigned id, size_t *size) {
    *size = get_memory_size_(id);
    return *size ? get_memory_data_(id) : nullptr;
}

std::vector<uint8_t> Core::serialize() {
    std::vector<uint8_t> out(serialize_size_());
    if (out.empty() || !serialize_(out.data(), out.size())) out.clear();
    return out;
}

bool Core::unserialize(const std::vector<uint8_t> &d) { return unserialize_(d.data(), d.size()); }

void Core::set_default(const char *key, const char *value) {
    auto o = overrides.find(key);
    values_[key] = o != overrides.end() ? o->second : value;
    options_dirty_ = true;
}

bool Core::environment(unsigned cmd, void *data) {
    switch (cmd & ~RETRO_ENVIRONMENT_EXPERIMENTAL) {
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        static_cast<retro_log_callback *>(data)->log = log_cb;
        return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
        auto f = *static_cast<const retro_pixel_format *>(data);
        if (f > RETRO_PIXEL_FORMAT_RGB565) return false;
        format = f;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        *static_cast<const char **>(data) = system_dir.c_str();
        return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *static_cast<const char **>(data) = save_dir.c_str();
        return true;
    case RETRO_ENVIRONMENT_GET_CAN_DUPE:
        *static_cast<bool *>(data) = true;
        return true;
    case RETRO_ENVIRONMENT_SET_ROTATION:
        rotation = *static_cast<const unsigned *>(data) & 3;
        return true;
    case RETRO_ENVIRONMENT_SET_GEOMETRY:
        av.geometry = *static_cast<const retro_game_geometry *>(data);
        geometry_changed = true;
        return true;
    case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
        av = *static_cast<const retro_system_av_info *>(data);
        geometry_changed = true;
        return true;
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
        return true;
    case RETRO_ENVIRONMENT_GET_LANGUAGE:
        *static_cast<unsigned *>(data) = RETRO_LANGUAGE_ENGLISH;
        return true;
    case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
    case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
    case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
    case RETRO_ENVIRONMENT_SET_SUBSYSTEM_INFO:
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK:
    case RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS:
    case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
    case RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS:
    case RETRO_ENVIRONMENT_SET_CONTENT_INFO_OVERRIDE:
        return true;
    case RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE:
        static_cast<retro_rumble_interface *>(data)->set_rumble_state = rumble_cb;
        return true;
    case RETRO_ENVIRONMENT_GET_INPUT_DEVICE_CAPABILITIES:
        *static_cast<uint64_t *>(data) = (1 << RETRO_DEVICE_JOYPAD) | (1 << RETRO_DEVICE_ANALOG) | (1 << RETRO_DEVICE_POINTER);
        return true;
    case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
        *static_cast<int *>(data) = 3;  // video and audio both wanted
        return true;
    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
        *static_cast<unsigned *>(data) = 2;
        return true;
    case RETRO_ENVIRONMENT_SET_VARIABLES:
        for (auto *v = static_cast<const retro_variable *>(data); v && v->key; v++)
            set_default(v->key, first_value(v->value).c_str());
        return true;
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS:
        for (auto *d = static_cast<const retro_core_option_definition *>(data); d && d->key; d++)
            set_default(d->key, d->default_value ? d->default_value : d->values[0].value);
        return true;
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL: {
        auto *intl = static_cast<const retro_core_options_intl *>(data);
        return environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS, intl->us);
    }
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2: {
        auto *o = static_cast<const retro_core_options_v2 *>(data);
        if (o)
            for (auto *d = o->definitions; d && d->key; d++)
                set_default(d->key, d->default_value ? d->default_value : d->values[0].value);
        return true;
    }
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL: {
        auto *intl = static_cast<const retro_core_options_v2_intl *>(data);
        return environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2, intl->us);
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        auto *v = static_cast<retro_variable *>(data);
        auto it = values_.find(v->key);
        if (it == values_.end()) {
            auto o = overrides.find(v->key);
            if (o == overrides.end()) { v->value = nullptr; return false; }
            v->value = o->second.c_str();
            return true;
        }
        v->value = it->second.c_str();
        return true;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: {
        *static_cast<bool *>(data) = options_dirty_;
        options_dirty_ = false;
        return true;
    }
    case RETRO_ENVIRONMENT_SET_HW_RENDER: {
        auto *cb = static_cast<retro_hw_render_callback *>(data);
        switch (cb->context_type) {
        case RETRO_HW_CONTEXT_OPENGLES2: case RETRO_HW_CONTEXT_OPENGLES3: case RETRO_HW_CONTEXT_OPENGLES_VERSION:
            break;
        case RETRO_HW_CONTEXT_OPENGL: case RETRO_HW_CONTEXT_OPENGL_CORE:
            if (!allow_desktop_gl) return false;
            break;
        default:
            return false;  // Vulkan, D3D: not here
        }
        if (!hw_framebuffer || !hw_proc_address) return false;
        cb->get_current_framebuffer = hw_framebuffer;
        cb->get_proc_address = hw_proc_address;
        hw = *cb;  // context_reset/destroy, depth, origin: the front end reads them from here
        wants_hw = true;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
        *static_cast<unsigned *>(data) = RETRO_HW_CONTEXT_OPENGLES3;
        return true;
    default:
        if (getenv("ALIA_RETRO_DEBUG")) std::fprintf(stderr, "env %u: unsupported\n", cmd);
        return false;
    }
}

bool Core::env_cb(unsigned cmd, void *data) { return get().environment(cmd, data); }

void Core::video_cb(const void *data, unsigned w, unsigned h, size_t pitch) {
    auto &c = get();
    if (!c.on_video) return;
    bool hw = data == RETRO_HW_FRAME_BUFFER_VALID;
    Frame f{hw ? nullptr : data, w, h, pitch, data == nullptr, hw};
    c.on_video(f);
}

void Core::audio_cb(int16_t l, int16_t r) {
    int16_t s[2] = {l, r};
    audio_batch_cb(s, 1);
}

size_t Core::audio_batch_cb(const int16_t *data, size_t frames) {
    auto &c = get();
    return c.on_audio ? c.on_audio(data, frames) : frames;
}

void Core::poll_cb() {
    auto &c = get();
    if (c.on_poll) c.on_poll();
}

bool Core::rumble_cb(unsigned port, retro_rumble_effect effect, uint16_t strength) {
    auto &c = get();
    return c.on_rumble ? c.on_rumble(port, effect, strength) : false;
}

int16_t Core::input_cb(unsigned port, unsigned device, unsigned index, unsigned id) {
    auto &c = get();
    return c.on_input ? c.on_input(port, device, index, id) : 0;
}

}  // namespace retro
