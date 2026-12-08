// Downloadable content: what the game will find, said once at start.
//
// The game reads DLC from ms0:/PSP/GAME/<disc id>/<name hash>.edat (main
// 0x088626AC; docs/research/character-assets.md section 7) and nothing else,
// the disc id being the one its data names: ULUS10566, or ULES01505 on the
// European disc (docs/port/regions.md):
// music packs, costumes and the Aerith key, each file looked up by the hash of
// its name when the game wants it. The port only reports here, so that a
// player who added DLC can see in the log whether it is where the game looks:
//
//   [dlc] 222 files in <ms0>/PSP/GAME/ULUS10566
//   [dlc] none in <ms0>/PSP/GAME/ULUS10566
//
// Only that folder is looked at: the others in PSP/GAME are not the game's.
// Files still in PSP's EDATA form (they start "\0PSPEDAT") are
// counted apart: PortableKit's sceNpDrmEdataSetupKey does not decrypt, and
// the port has been tried with decrypted DLC only (31 October 2026: the USA
// DLC's 13 music packs and 43 costumes).
//
// The memory stick is <prefix>_MEMORY_STICK_DIR when set (run_d012.py,
// play_d012.ps1 and the packaged and installer builds set it,
// d012_portable.cpp), else <data dir>/ms0 as PortableKit's main uses.
//
// MIT licence; see port-src/LICENSE.

#include "d012_dlc.hpp"

#include "install/user_data.hpp"
#include "profile.hpp"

#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

namespace d012::dlc {
namespace {

std::string utf8(const std::filesystem::path &path) { return portablekit::install::path_to_utf8(path); }

std::string lower(std::string text) {
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

std::filesystem::path memory_stick() {
    if (const char *dir = portablekit::env("MEMORY_STICK_DIR"); dir != nullptr && *dir != '\0')
        return portablekit::install::path_from_utf8(dir);
    try {
        return portablekit::install::user_data_directory() / "ms0";
    } catch (const std::exception &) {
        return {};
    }
}

struct Count {
    int files = 0;
    int encrypted = 0;  // still PSP EDATA ("\0PSPEDAT")
};

Count count_edat(const std::filesystem::path &folder) {
    Count count;
    std::error_code ec;
    for (const auto &entry : std::filesystem::directory_iterator(folder, ec)) {
        if (!entry.is_regular_file(ec) || lower(utf8(entry.path().extension())) != ".edat") continue;
        ++count.files;
        std::array<char, 8> head{};
        std::ifstream in(entry.path(), std::ios::binary);
        if (in.read(head.data(), head.size()) && std::string(head.data(), head.size()) == std::string("\0PSPEDAT", 8))
            ++count.encrypted;
    }
    return count;
}

void report() {
    const std::filesystem::path ms0 = memory_stick();
    if (ms0.empty()) return;
    const std::filesystem::path games = ms0 / "PSP" / "GAME";
    const std::string disc_id = portablekit::active_disc_id();
    const std::filesystem::path ours = games / disc_id;
    std::error_code ec;
    const Count found = std::filesystem::is_directory(ours, ec) ? count_edat(ours) : Count{};
    if (found.files == 0) std::cout << "[dlc] none in " << utf8(ours) << "\n";
    else std::cout << "[dlc] " << found.files << " files in " << utf8(ours) << "\n";
    if (found.encrypted != 0)
        std::cout << "[dlc] " << found.encrypted << (found.encrypted == 1 ? " of them is" : " of them are")
                  << " still encrypted, as a PSP keeps them; the port has "
                  << "been tried with decrypted DLC only and may not read these\n";
}

} // namespace

void install(portablekit::HleRegistrar &) {
    static bool installed = false;
    if (installed) return;
    installed = true;
#if defined(__vita__)
    // Off the start-up path: it opens every DLC file (some 12 ms each on the
    // memory card, 2.5 s for 210 of them) only to print the lines above.
    std::thread(report).detach();
#else
    report();
#endif
}

} // namespace d012::dlc
