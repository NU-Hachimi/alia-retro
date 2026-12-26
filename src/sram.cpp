#include "sram.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "alia/save.h"
#include "core.h"

namespace retro {

void Sram::load(const std::string &dir) {
    if (!std::getenv("ALIA_SAVE_DIR") && !dir.empty()) alia_save_set_dir(dir.c_str());
    if (!alia_save_dir()) {
        std::fprintf(stderr, "saves: no save directory, the game's saves won't be kept\n");
        return;
    }
    auto &core = Core::get();
    static const struct { unsigned id; const char *name; } kinds[] = {
        {RETRO_MEMORY_SAVE_RAM, "sram"}, {RETRO_MEMORY_RTC, "rtc"}};
    for (auto &k : kinds) {
        size_t size = 0;
        auto *mem = static_cast<uint8_t *>(core.memory(k.id, &size));
        if (!mem || !size) continue;
        Region r{k.id, k.name, {}};
        long long have = alia_save_size(k.name);
        if (have > 0) {
            std::vector<uint8_t> buf(have);
            long long n = alia_save_read(k.name, buf.data(), buf.size());
            if (n > 0) {
                std::memcpy(mem, buf.data(), std::min<size_t>(n, size));
                std::fprintf(stderr, "saves: %s loaded (%lld bytes)\n", k.name, n);
            }
        }
        r.saved.assign(mem, mem + size);
        regions_.push_back(std::move(r));
    }
}

bool Sram::flush() {
    bool ok = true;
    auto &core = Core::get();
    for (auto &r : regions_) {
        size_t size = 0;
        auto *mem = static_cast<uint8_t *>(core.memory(r.id, &size));
        if (!mem || !size) continue;
        if (size == r.saved.size() && std::memcmp(mem, r.saved.data(), size) == 0) continue;
        int e = alia_save_write(r.name, mem, size);
        if (e < 0) {
            std::fprintf(stderr, "saves: writing %s failed: %s\n", r.name, std::strerror(-e));
            ok = false;
            continue;
        }
        r.saved.assign(mem, mem + size);
    }
    return ok;
}

}  // namespace retro
