#pragma once

// CWCheat files and codes, read and run as PPSSPP reads and runs them, so a
// player's PPSSPP cheat file gives the same results here. Only the format and
// its meaning follow PPSSPP; the code is this project's own.
//
// A file (memory stick PSP/Cheats/<DISCID>.ini) is text: "_S ULUS-10566" names
// the game, "_G" its title, "_C1 name" starts a cheat that is on ("_C0": off;
// any digit but 0 is on), and "_L 0x20123456 0x00000063" is one line of a
// cheat's code. "#" and "//" start comments. "_M" lines are Action Replay
// codes, which are read but not run.
//
// Every cheat that is on runs from its first line each pass; a pass is every
// 77 ms of the game's time (cheats.cpp). An address in a code is an offset from
// 0x08800000, the start of the game's memory; pointers read from memory are
// used as they are.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace portablekit::cheats {

struct CodeLine {
    std::uint32_t a{};
    std::uint32_t b{};
};

struct Cheat {
    std::string name;
    bool enabled{};
    std::size_t header_line{};  // the "_C" line's index in CheatFile::text
    std::vector<CodeLine> lines;
    bool action_replay{};  // it has "_M" lines: not run
};

struct CheatFile {
    std::vector<std::string> text;  // the file's lines, without their line endings
    std::vector<Cheat> cheats;      // for this game, in the file's order
    std::size_t problems{};         // lines that could not be read (skipped, as PPSSPP does)
    bool byte_order_mark{};
    bool crlf{};
};

// Reads a file's text for the game `disc_id` ("ULUS10566"; dashes and case do
// not matter). A file with one "_S" or none is all this game's, whatever it
// names; with several, only the sections naming this game are.
[[nodiscard]] CheatFile parse(std::string_view text, std::string_view disc_id);
// Turns a cheat on or off in the file's text (its "_C" line), as PPSSPP's
// cheat screen writes it: "_C1" or "_C0".
void set_enabled(CheatFile &file, std::size_t index, bool enabled);
// The file's text again, with its byte order mark and line endings.
[[nodiscard]] std::string text_of(const CheatFile &file);
// The cheats of `packed` whose names are neither in `card` nor in `before` (an older `packed`), off, as text to put after `card`'s.
[[nodiscard]] std::string missing_from(std::string_view card, std::string_view before, std::string_view packed);

// The memory cheats run against: the game's addresses, as a PSP sees them.
class Memory {
public:
    virtual ~Memory() = default;
    // The whole range is memory a cheat may read and write.
    [[nodiscard]] virtual bool valid(std::uint32_t address, std::uint32_t size) const = 0;
    [[nodiscard]] virtual std::uint8_t read8(std::uint32_t address) const = 0;
    virtual void write8(std::uint32_t address, std::uint8_t value) = 0;
    // The range holds recompiled code, which a write cannot change here: the
    // write is left out and the cheat counts as changing code.
    [[nodiscard]] virtual bool code(std::uint32_t address, std::uint32_t size) const = 0;
};

struct RunResult {
    bool wrote_code{};  // a write into code was left out
    bool invalid{};     // a line it cannot run ended this pass early
    // What the pass did, briefly: pointers read (p<where>=<value>), tests
    // (t<where>=<value>:yes/no), writes (w<where>, :bad when not memory).
    // For the log when a cheat seems to do nothing.
    std::string trail;
};

// One pass of a cheat. `buttons` are the PSP's pad buttons held now
// (sceCtrl's bits), for the codes that test them.
RunResult run(const Cheat &cheat, Memory &memory, std::uint32_t buttons);

} // namespace portablekit::cheats
