// Snapshots of the whole game (libretro's serialize), in the save directory next to the
// game's own saves: "state" is the one the player saves and loads from the system's quick
// menu, "resume" is where they left off, written on the way out and loaded when the game
// starts again. Compressed (zlib, fast) and with no old versions kept: a PSP snapshot is
// tens of MB.
#pragma once

#include <string>

namespace retro {

// --save-dir outside a cart (in one, $ALIA_SAVE_DIR wins). alia/save.h keeps its directory
// per source file, so this one needs telling too.
void set_state_dir(const std::string &dir);

// "" when done, else why not, in words for the log and the system's notice
std::string save_state(const char *name);
std::string load_state(const char *name);
bool state_exists(const char *name);

// How a save or load asked for by the system went: one line in
// $XDG_CACHE_HOME/alia-retro-state ("save ok", "load failed: why"), which alia-session
// waits for. Outside a cart (no XDG_CACHE_HOME) only the log has it.
void report_state(const char *action, const std::string &error);

}  // namespace retro
