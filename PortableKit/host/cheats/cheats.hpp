#pragma once

// Cheats: the port's own (GameProfile::cheats, on or off in settings.ini's
// cheats.builtin) and the player's CWCheat file, PSP/Cheats/<DISCID>.ini on
// the memory stick as PPSSPP keeps it (cwcheat.hpp), read when the game
// starts. Both run as PPSSPP runs a file: every cheat that is on, from its
// first line, every 77 ms of the game's time, on the game's own clock (a
// vblank hook); the port's own first. The menu's Cheats page turns them on and
// off, and writes the file's back to the file.
//
// Recompiled code does not change when memory does, so a write into the
// game's code (its executable's code sections, or an overlay's header and
// code, overlays.hpp) is left out and the page says the cheat changes code.
// <prefix>_CHEATS="key=choice,...": the port's own that are on, as
// settings.ini's cheats.builtin. <prefix>_NO_CHEATS=1: no cheats at all. <prefix>_CHEAT_INTERVAL_MS: another
// interval. <prefix>_TRACE_CHEATS=1: each pass's cheats, with what they did.

#include "psprecomp/elf32.hpp"
#include "psprecomp/runtime.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace portablekit::cheats {

// From install_system, once the kernel is installed.
void install(psprecomp::Runtime &runtime, const psprecomp::Elf32Image &elf, const std::filesystem::path &memory_stick);

// What the menu shows.
struct CheatRow {
    std::string name;
    bool enabled{};
    bool changes_code{};   // a write of it into code was left out
    bool action_replay{};  // its codes are Action Replay ones: not run
};

// One of the port's own cheats.
struct BuiltinRow {
    std::string section;
    std::string name;
    std::string description;
    std::vector<std::string> labels;  // its choices; empty: it is a switch
    std::size_t choice{};             // 0: off; otherwise the choice's number, from 1
    bool changes_code{};
};

struct Overview {
    bool available{};  // installed, and not turned off by the variable
    std::filesystem::path file;
    bool file_found{};
    std::string problem;  // why the file could not be read or saved, if it could not
    std::size_t unreadable_lines{};
    std::vector<CheatRow> cheats;
    std::vector<BuiltinRow> builtin;
};

[[nodiscard]] Overview overview();
// Turns a cheat on or off and saves the file.
void set_enabled(std::size_t index, bool enabled);
// Sets one of the port's own: 0 off, or a choice's number from 1. Saved in
// settings.ini.
void set_builtin(std::size_t index, std::size_t choice);
// Reads the file again (after the player has changed it).
void reload();

} // namespace portablekit::cheats
