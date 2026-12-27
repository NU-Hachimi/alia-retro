#include "state.h"

#include <zlib.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "alia/save.h"
#include "core.h"

namespace retro {

namespace {

// file: magic, the snapshot's size (64-bit little-endian), then the zlib stream
const char kMagic[8] = {'A', 'L', 'R', 'S', 'T', 'A', 'T', '1'};
constexpr size_t kHeader = 16;

}  // namespace

void set_state_dir(const std::string &dir) {
    if (!std::getenv("ALIA_SAVE_DIR") && !dir.empty()) alia_save_set_dir(dir.c_str());
}

std::string save_state(const char *name) {
    if (!alia_save_dir()) return "no save directory";
    std::vector<uint8_t> raw = Core::get().serialize();
    if (raw.empty()) return "the game can't be saved right now";
    uLongf n = compressBound(raw.size());
    std::vector<uint8_t> out(kHeader + n);
    std::memcpy(out.data(), kMagic, sizeof kMagic);
    uint64_t size = raw.size();
    std::memcpy(out.data() + 8, &size, 8);
    if (compress2(out.data() + kHeader, &n, raw.data(), raw.size(), 1) != Z_OK) return "compression failed";
    out.resize(kHeader + n);
    int e = alia_save_write_keep(name, out.data(), out.size(), 0);
    if (e == -ENOSPC) return "no room left for this game's saves";
    if (e < 0) return std::strerror(-e);
    return "";
}

std::string load_state(const char *name) {
    if (!alia_save_dir()) return "no save directory";
    long long have = alia_save_size(name);
    if (have <= 0) return "nothing saved";
    std::vector<uint8_t> in(have);
    if (alia_save_read(name, in.data(), in.size()) != have) return "can't read it";
    if (size_t(have) < kHeader || std::memcmp(in.data(), kMagic, sizeof kMagic)) return "not a saved state";
    uint64_t size;
    std::memcpy(&size, in.data() + 8, 8);
    if (size == 0 || size > (1ull << 30)) return "damaged";
    std::vector<uint8_t> raw(size);
    uLongf n = size;
    if (uncompress(raw.data(), &n, in.data() + kHeader, in.size() - kHeader) != Z_OK || n != size) return "damaged";
    if (!Core::get().unserialize(raw)) return "the game didn't take it";
    return "";
}

bool state_exists(const char *name) { return alia_save_dir() && alia_save_size(name) > 0; }

void report_state(const char *action, const std::string &error) {
    if (error.empty()) std::fprintf(stderr, "state: %s ok\n", action);
    else std::fprintf(stderr, "state: %s failed: %s\n", action, error.c_str());
    const char *cache = std::getenv("XDG_CACHE_HOME");
    if (!cache || !*cache) return;
    std::string path = std::string(cache) + "/alia-retro-state", tmp = path + ".tmp";
    FILE *f = std::fopen(tmp.c_str(), "w");
    if (!f) return;
    std::fprintf(f, "%s %s%s%s\n", action, error.empty() ? "ok" : "failed", error.empty() ? "" : ": ",
                 error.c_str());
    std::fclose(f);
    std::rename(tmp.c_str(), path.c_str());  // whole, for whoever is waiting for it
}

}  // namespace retro
