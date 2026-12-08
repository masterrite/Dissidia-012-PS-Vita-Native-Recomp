// PS Vita: the settings on the in-game Settings page (hold SELECT), kept in
// a file on the card and applied at start. A toggle is registered by the code
// it belongs to (the renderer's in vita_platform.cpp, a port's own from its
// files, at static initialisation if it likes) and the page lists them in the
// order they were added. Only built for the Vita (__vita__).
#pragma once

#if defined(__vita__)

#include <functional>
#include <string>
#include <vector>

namespace portablekit::vita::settings {

struct Toggle {
    std::string key;    // its name in the file: letters, digits, dots and underscores
    std::string label;  // on the page
    std::string help;   // one short line under it
    std::function<bool()> get;
    std::function<void(bool)> set;
    bool saved = true;  // false: a debugging switch, back to its default at every start
    std::string parent{};  // key of the toggle it is an option of (listed indented under it)
};

// Adds a toggle (a second one with the same key replaces the first). Safe
// before main(); once load() has run, its stored value is applied at once.
void add(Toggle toggle);

// Reads the file and applies each stored value. A toggle the file does not
// name keeps what its own code set up (the old switch files, defaults).
void load(const std::string &path);

// Writes every saved toggle's current value to the file load() read.
void save();

// The toggles, in the order they were added.
[[nodiscard]] std::vector<Toggle> toggles();

// Sets the toggle with `key` and saves; false if there is none.
bool set(const std::string &key, bool on);

// A text value kept in the same file (`key = text`), for the few things that
// are not a switch: which built-in cheats are on. Empty when not there;
// setting one saves, and an empty text takes the line out.
[[nodiscard]] std::string text(const std::string &key);
void set_text(const std::string &key, const std::string &value);

} // namespace portablekit::vita::settings

#endif
