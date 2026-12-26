// The game's own save memory (battery-backed SRAM, the PS1 memory card, the RTC), kept
// with the SDK's save files (alia/save.h: atomic writes, the two previous versions kept,
// the cart's quota). Written when it changed: every few seconds, and at exit.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace retro {

class Sram {
public:
    // dir: where saves go when not in a cart ($ALIA_SAVE_DIR wins); after load_game.
    void load(const std::string &dir);
    // Writes what changed since the last write; returns false if a write failed.
    bool flush();

private:
    struct Region {
        unsigned id;
        const char *name;
        std::vector<uint8_t> saved;   // what the file holds
    };
    std::vector<Region> regions_;
};

}  // namespace retro
