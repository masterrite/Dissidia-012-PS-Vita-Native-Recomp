// IoFileMgrForUser and sceUmdUser: UMD access straight from the disc image
// (including raw "sce_lbn" sector files) and a host directory for ms0:.
#include "../profile.hpp"
#include "hle_common.hpp"

#include "crypto/pgd.hpp"
#include "install/user_data.hpp"
#include "kernel/fast_loading.hpp"
#include "kernel/load_trace.hpp"
#include "kernel/iso_image.hpp"

#include "psprecomp/common.hpp"
#include "portablekit/hle_extension.hpp"

#include <unordered_set>
#include <unordered_map>
#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <thread>
#include <vector>
#if defined(__vita__)
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <pthread.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/io/dirent.h>
#include <psp2/io/stat.h>
#endif

namespace portablekit {
namespace {

namespace io_error {
constexpr std::uint32_t kFileNotFound = 0x80010002u;
constexpr std::uint32_t kBadFileDescriptor = 0x80010009u;
constexpr std::uint32_t kDeviceNotFound = 0x80010013u;
constexpr std::uint32_t kInvalidArgument = 0x80010016u;
constexpr std::uint32_t kReadOnly = 0x8001001Eu;
} // namespace io_error

// The two UMD device commands that start and finish a read-ahead. What they
// mean was taken from the caller in one game's executable, which is the only
// description of them this project has:
//
//   start: input is four words, {0, first sector, 0, sector count}; the
//          four-byte output is left for the driver to fill. The game keeps
//          that word and passes it, and nothing else, to the wait below, so
//          it is the identity of the request. The game treats a negative
//          result as failure and retries; it never inspects the word itself.
//   wait:  input is that word alone, and there is no output. The game tests
//          the result with "greater than zero" and, while it is positive,
//          asks again the next frame; at zero or below it considers the
//          request finished and stops. So a positive result means "still
//          outstanding", and zero means "nothing left to do". Here the
//          image is a host file and the range was there before it was
//          asked for, so the answer is always zero.
//
// Neither command names a destination for the data, and no read of the
// sectors follows in the game that issues them, which is what a read-ahead
// into the drive's own cache looks like rather than a transfer. **This is
// not what blocks that game**: the framework answered zero to everything
// before these were implemented, which the game already read as "finished",
// and it goes to exactly the same place either way.
constexpr std::uint32_t kDiscReadAheadStart = 0x01F300A5u;
constexpr std::uint32_t kDiscReadAheadWait = 0x01F300A7u;

constexpr std::uint32_t kOpenRead = 0x0001u;
constexpr std::uint32_t kOpenWrite = 0x0002u;
constexpr std::uint32_t kOpenAppend = 0x0100u;
constexpr std::uint32_t kOpenCreate = 0x0200u;
constexpr std::uint32_t kOpenTruncate = 0x0400u;

enum class Device { Disc, MemoryStick, Unknown };

#if defined(__vita__)
struct DiscRead;
#endif
struct OpenFile {
    enum class Kind { Disc, Host, Directory, Failed } kind{};
    std::string path;
    std::uint64_t disc_offset{};  // absolute image offset of byte 0
    std::uint64_t size{};
    std::uint64_t position{};
    // The raw disc device counts 2048-byte sectors, not bytes: a seek moves
    // to a sector, a read asks for that many sectors and answers with how
    // many it got. Everything else here counts bytes, so size and position
    // are sectors for this one kind of handle and the conversion happens
    // where the image is touched.
    bool sector_units{};
    std::unique_ptr<std::fstream> host;
    // What the game reads instead of the file's bytes, if anything
    // (hle_extension::set_file_filter): size and position then count its
    // bytes, and the file's own size is kept here.
    std::shared_ptr<hle_extension::FileFilter> filter;
    std::uint64_t unfiltered_size{};
    // Asynchronous calls (sceIo*Async): the result of the one operation in
    // flight, kept until sceIoWaitAsync or sceIoPollAsync collects it. The
    // operation itself has already run: the files are the host's, and a
    // read from them is done by the time a game could look. A handle whose
    // asynchronous open failed, or that sceIoCloseAsync closed, lives until
    // its result is collected, and no longer.
    // A directory's entries, read at sceIoDopen and handed out one at a time
    // by sceIoDread.
    struct DirectoryEntry {
        std::string name;
        bool directory{};
        std::uint64_t size{};
        std::uint32_t lba{};
    };
    std::vector<DirectoryEntry> entries;
    std::size_t next_entry{};
    std::optional<std::int64_t> async_result;
    bool release_after_async{};
#if defined(__vita__)
    // An asynchronous disc read still running beside the game: its result is
    // known once the reader is done (settle_async).
    std::shared_ptr<DiscRead> async_read;
    std::uint32_t async_asked{};
    std::uint64_t async_unit{1u};
#endif
    SceUID async_callback{};
    std::uint32_t async_callback_argument{};
};

// A read-ahead the game asked the drive for: a range of sectors it wants in
// the drive's cache before it reads them. Nothing is copied anywhere — the
// request names no destination — so all that is kept is what was asked for,
// and the identity the two halves of the request are joined by.
struct DiscReadAhead {
    std::uint32_t lba{};
    std::uint32_t sectors{};
};

struct IoState {
    std::unique_ptr<IsoImage> disc;
    std::filesystem::path disc_path;
    std::filesystem::path memory_stick;
    std::map<std::uint32_t, OpenFile> files;
    std::uint32_t next_fd{3u};
    std::map<std::uint32_t, DiscReadAhead> read_ahead;
    std::uint32_t next_read_ahead{1u};
    // sceIoChdir's directory ("device:/path"), which a path without a device
    // is relative to; empty until a game sets one, and then the disc's root.
    std::string current_directory;
    // Files the host serves at guest paths (hle_extension::add_file_provider),
    // asked in the order they were added.
    std::vector<hle_extension::FileProvider> providers;
};

IoState &io() {
    static IoState state;
    return state;
}

// The drive: one image, present from the start, never ejected.
std::uint32_t drive_status() {
    constexpr std::uint32_t kNotPresent = 0x01u;
    constexpr std::uint32_t kPresent = 0x02u;
    constexpr std::uint32_t kReady = 0x10u;
    constexpr std::uint32_t kReadable = 0x20u;
    return io().disc ? (kPresent | kReady | kReadable) : kNotPresent;
}

// The one callback a game may register to hear about the drive; 0 for none.
SceUID &umd_callback() {
    static SceUID callback = 0;
    return callback;
}

struct SplitPath {
    Device device{Device::Unknown};
    std::string path;  // without device, '/' separated, no leading '/'
};

SplitPath split_path(const std::string &given) {
    SplitPath result;
    std::string full = given;
    if (full.find(':') == std::string::npos && !io().current_directory.empty()) {
        const std::string &current = io().current_directory;
        if (!full.empty() && (full[0] == '/' || full[0] == '\\'))
            full = current.substr(0, current.find(':') + 1u) + full;
        else
            full = current + "/" + full;
    }
    const auto colon = full.find(':');
    std::string device = colon == std::string::npos ? "disc0" : full.substr(0, colon);
    std::transform(device.begin(), device.end(), device.begin(), [](unsigned char c) { return std::tolower(c); });
    if (device == "disc0" || device == "umd0" || device == "umd1" || device == "isofs0") result.device = Device::Disc;
    else if (device == "ms0" || device == "fatms0") result.device = Device::MemoryStick;

    std::string rest = colon == std::string::npos ? full : full.substr(colon + 1u);
    std::replace(rest.begin(), rest.end(), '\\', '/');
    std::vector<std::string> parts;
    std::size_t start = 0u;
    while (start <= rest.size()) {
        const auto end = rest.find('/', start);
        std::string part = rest.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (part == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!part.empty() && part != ".") {
            parts.push_back(part);
        }
        if (end == std::string::npos) break;
        start = end + 1u;
    }
    for (std::size_t i = 0; i < parts.size(); ++i) result.path += (i == 0 ? "" : "/") + parts[i];
    return result;
}

// "sce_lbn0x5e0_size0x1000" -> {lba, size}
std::optional<std::pair<std::uint64_t, std::uint64_t>> parse_lbn_path(const std::string &path) {
    std::string lower = path;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
    const auto lbn = lower.find("sce_lbn");
    const auto size = lower.find("_size");
    if (lbn != 0u || size == std::string::npos) return std::nullopt;
    const auto parse = [](const std::string &text) -> std::optional<std::uint64_t> {
        std::string digits = text;
        int base = 10;
        if (digits.starts_with("0x")) {
            digits = digits.substr(2);
            base = 16;
        }
        std::uint64_t value{};
        const auto [ptr, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), value, base);
        if (ec != std::errc{} || ptr != digits.data() + digits.size()) return std::nullopt;
        return value;
    };
    const auto lba = parse(lower.substr(7, size - 7));
    const auto length = parse(lower.substr(size + 5));
    if (!lba || !length) return std::nullopt;
    return std::make_pair(*lba, *length);
}

// The memory stick's file for `path`. A PSP's memory stick (FAT) and Windows
// match names in any case, and games rely on it: Dissidia 012 asks whether
// "ms0:/PSP/GAME/ULUS10566/2f356e6c.edat" exists, then opens
// "MS0:/PSP/GAME/ULUS10566/2F356E6C.EDAT". Elsewhere each part of the path is
// looked up as it is, then in any ASCII case among that folder's entries; a
// part that is not there (a file about to be made) is kept as the game wrote it.
// A folder's entries by lower-case name, kept for a second. The game asks
// about a few hundred DLC files one after another, most of them absent, and
// listing the folder for each one costs ~150 ms a question on a PS Vita.
// A name the listing lacks is still checked on the file system as written,
// so a file made since the listing was taken is found; except on the PS
// Vita, where that question costs 20 ms each time: there the listing is
// trusted for three seconds, and thrown away whenever the game itself makes,
// renames or removes something (forget_listings).
std::uint64_t g_listing_generation = 0;
void forget_listings() { ++g_listing_generation; }
#if defined(__vita__)
constexpr bool kTrustListings = true;
constexpr auto kListingLife = std::chrono::seconds(3);
#else
constexpr bool kTrustListings = false;
constexpr auto kListingLife = std::chrono::seconds(1);
#endif

struct ListedEntry {
    std::string name;  // the folder's own spelling
    bool directory{};
    std::uint64_t size{};
};

// A folder under PSP/GAME (DLC) only changes when the player copies files
// in, which they do with the game closed: its listing is kept until the game
// itself changes something on the memory stick. The game asks about some
// 240 DLC files there at start-up and again when it loads a fighter, mostly
// files that are not there.
bool long_lived(const std::string &folder) {
    std::string lower = folder;
    for (char &c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return lower.find("/psp/game/") != std::string::npos;
}

const ListedEntry *listed_entry(const std::filesystem::path &folder, const std::string &part) {
    struct Listing {
        std::chrono::steady_clock::time_point taken;
        std::unordered_map<std::string, ListedEntry> entries;
        bool forever{};
    };
    static std::unordered_map<std::string, Listing> listings;
    static std::uint64_t generation = 0;
    if (generation != g_listing_generation) {
        generation = g_listing_generation;
        listings.clear();
    }
    const auto now = std::chrono::steady_clock::now();
    const std::string key = folder.string();
    auto found = listings.find(key);
    if (found == listings.end() || (!found->second.forever && now - found->second.taken > kListingLife)) {
        if (listings.size() > 64u) listings.clear();
        Listing listing;
        listing.forever = kTrustListings && long_lived(key);
#if defined(__vita__)
        // One pass that also gives each entry's size and kind (a stat per
        // file costs as much as the lookup it would save).
        const SceUID dir = sceIoDopen(key.c_str());
        if (dir >= 0) {
            SceIoDirent entry{};
            while (sceIoDread(dir, &entry) > 0) {
                std::string name = entry.d_name;
                if (name == "." || name == "..") continue;
                std::string lower = name;
                for (char &c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                listing.entries.emplace(std::move(lower), ListedEntry{std::move(name), SCE_S_ISDIR(entry.d_stat.st_mode) != 0,
                                                                      static_cast<std::uint64_t>(entry.d_stat.st_size)});
                entry = SceIoDirent{};
            }
            sceIoDclose(dir);
        }
#else
        std::error_code ec;
        for (const auto &entry : std::filesystem::directory_iterator(folder, ec)) {
            std::string name = entry.path().filename().string();
            std::string lower = name;
            for (char &c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            std::error_code e2;
            const bool directory = entry.is_directory(e2);
            const std::uint64_t size = directory ? 0u : entry.file_size(e2);
            listing.entries.emplace(std::move(lower), ListedEntry{std::move(name), directory, e2 ? 0u : size});
        }
#endif
        // Taken after the listing: a slow listing must not expire at once.
        listing.taken = std::chrono::steady_clock::now();
        found = listings.insert_or_assign(key, std::move(listing)).first;
    }
    std::string lower = part;
    for (char &c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const auto entry = found->second.entries.find(lower);
    return entry == found->second.entries.end() ? nullptr : &entry->second;
}

const std::string *listed_name(const std::filesystem::path &folder, const std::string &part) {
    const ListedEntry *entry = listed_entry(folder, part);
    return entry != nullptr ? &entry->name : nullptr;
}

// <data folder>/dlc_aliases.txt: lines "wanted.edat = present.edat". A file
// the game asks for that is not on the memory stick is answered with the
// other one from the same folder: for mods that leave out a file the game
// wants (a costume's second model).
const std::string *alias_of(const std::string &part) {
    static const std::unordered_map<std::string, std::string> aliases = [] {
        std::unordered_map<std::string, std::string> map;
        const char *data = portablekit::env("DATA_DIR");
        if (data == nullptr) return map;
        std::ifstream in(std::filesystem::path(data) / "dlc_aliases.txt");
        std::string line;
        while (std::getline(in, line)) {
            std::string cleaned;
            for (const char c : line)
                if (!std::isspace(static_cast<unsigned char>(c))) cleaned.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            const std::size_t equals = cleaned.find('=');
            if (cleaned.empty() || cleaned[0] == '#' || equals == std::string::npos) continue;
            map.emplace(cleaned.substr(0, equals), cleaned.substr(equals + 1u));
        }
        if (!map.empty()) std::cout << "[dlc] " << map.size() << " file aliases from dlc_aliases.txt" << std::endl;
        return map;
    }();
    if (aliases.empty()) return nullptr;
    std::string lower = part;
    for (char &c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const auto found = aliases.find(lower);
    return found == aliases.end() ? nullptr : &found->second;
}

std::uint64_t g_stick_lookups = 0, g_stick_lookup_us = 0;
struct StickTimer {
    std::chrono::steady_clock::time_point start{std::chrono::steady_clock::now()};
    ~StickTimer() {
        ++g_stick_lookups;
        g_stick_lookup_us += static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count());
    }
};

std::filesystem::path host_path(const std::string &path) {
    const StickTimer timer;
    std::filesystem::path result = io().memory_stick;
    bool found = true;  // every part so far is an existing entry
    std::size_t start = 0;
    while (start <= path.size()) {
        std::size_t end = path.find('/', start);
        if (end == std::string::npos) end = path.size();
        const std::string part = path.substr(start, end - start);
        start = end + 1;
        if (part.empty() || part == ".") continue;
        if (found && part != "..") {
            if (const std::string *name = listed_name(result, part)) {
                // Exact case first, as before; then the folder's own spelling.
                const std::string *exact = name;
                if (*name != part && !kTrustListings) {
                    std::error_code ec;
                    if (std::filesystem::exists(result / part, ec)) exact = &part;
                }
                result /= *exact;
                continue;
            }
            std::error_code ec;
            found = !kTrustListings && std::filesystem::exists(result / part, ec);
            if (!found) {
                if (const std::string *alias = alias_of(part)) {
                    if (const std::string *name = listed_name(result, *alias)) {
                        result /= *name;
                        found = true;
                        continue;
                    }
                }
            }
        }
        result /= part;
    }
    return result;
}

bool trace_io() {
    static const bool enabled = portablekit::env("TRACE_IO") != nullptr;
    return enabled;
}

// The path a file provider is asked about: "disc0:/" or "ms0:/" and the path
// on that device, '/' separated, in the game's own case.
std::string provider_path(const SplitPath &split) {
    return std::string(split.device == Device::Disc ? "disc0:/" : "ms0:/") + split.path;
}

// What the first provider that serves `split` gives for the open file `fd`
// (0: there is no such file); null when none does.
std::shared_ptr<hle_extension::FileFilter> provided_file(const SplitPath &split, std::uint32_t fd) {
    if (io().providers.empty() || split.device == Device::Unknown || split.path.empty()) return nullptr;
    const std::string path = provider_path(split);
    for (const auto &provider : io().providers) {
        if (auto filter = provider(path, fd)) return filter;
    }
    return nullptr;
}

// `consult_providers` is false for the host's own reads (read_guest_file),
// which want the file's bytes.
std::int64_t open_file(const std::string &full_path, std::uint32_t flags, bool consult_providers = true) {
    const SplitPath split = split_path(full_path);
    const bool read_only = (flags & (kOpenWrite | kOpenCreate | kOpenTruncate | kOpenAppend)) == 0u;
    const bool ask_providers = consult_providers && read_only && !io().providers.empty();
    OpenFile file;
    file.path = full_path;
    // A file that is not there may still be one the host serves: a handle of
    // the filter's bytes alone.
    const auto open_provided = [&]() -> std::int64_t {
        if (!ask_providers) return static_cast<std::int32_t>(io_error::kFileNotFound);
        auto filter = provided_file(split, 0u);
        if (!filter) return static_cast<std::int32_t>(io_error::kFileNotFound);
        OpenFile provided;
        provided.path = full_path;
        provided.kind = split.device == Device::Disc ? OpenFile::Kind::Disc : OpenFile::Kind::Host;
        if (provided.kind == OpenFile::Kind::Host) provided.host = std::make_unique<std::fstream>();
        provided.unfiltered_size = 0u;
        provided.size = filter->size();
        provided.filter = std::move(filter);
        if (trace_io()) std::cerr << "[io] " << full_path << " is served by the host, " << provided.size << " bytes\n";
        const std::uint32_t fd = io().next_fd++;
        io().files.emplace(fd, std::move(provided));
        return fd;
    };
    if (split.device == Device::Disc) {
        if (!io().disc) return static_cast<std::int32_t>(io_error::kDeviceNotFound);
        // Write access is not refused at the open: God of War (UCES00842)
        // opens its disc archives read-write (flags 0x3) and cannot go on
        // without them. Writes to a disc file are what fail.
        if (split.path.empty()) {
            // The device itself, with no path: the whole image as a stream of
            // sectors, which is how a game reads the disc without going
            // through the filesystem. This has to be tested before find(),
            // because an empty path finds the root directory and the game
            // then gets a directory handle where it wanted the disc.
            file.kind = OpenFile::Kind::Disc;
            file.sector_units = true;
            file.size = io().disc->size_bytes() / IsoImage::kSectorSize;
        } else if (const auto lbn = parse_lbn_path(split.path)) {
            file.kind = OpenFile::Kind::Disc;
            file.disc_offset = lbn->first * IsoImage::kSectorSize;
            file.size = lbn->second;
        } else if (const auto entry = io().disc->find(split.path)) {
            file.kind = entry->directory ? OpenFile::Kind::Directory : OpenFile::Kind::Disc;
            file.disc_offset = static_cast<std::uint64_t>(entry->lba) * IsoImage::kSectorSize;
            file.size = entry->size;
        } else {
            return open_provided();
        }
    } else if (split.device == Device::MemoryStick) {
        const auto path = host_path(split.path);
        std::error_code ec;
        const bool exists = std::filesystem::exists(path, ec);
        if (!exists && (flags & kOpenCreate) == 0u) return open_provided();
        std::ios::openmode mode = std::ios::binary | std::ios::in;
        if ((flags & kOpenWrite) != 0u) {
            std::filesystem::create_directories(path.parent_path(), ec);
            forget_listings();
            mode |= std::ios::out;
            if (!exists || (flags & kOpenTruncate) != 0u) mode |= std::ios::trunc;
            if ((flags & kOpenAppend) != 0u) mode |= std::ios::app;
        }
        file.kind = OpenFile::Kind::Host;
        file.host = std::make_unique<std::fstream>(path, mode);
        if (!*file.host) return static_cast<std::int32_t>(io_error::kFileNotFound);
        file.size = std::filesystem::exists(path, ec) ? std::filesystem::file_size(path, ec) : 0u;
    } else {
        return static_cast<std::int32_t>(io_error::kDeviceNotFound);
    }
    const bool may_be_provided = ask_providers && file.kind != OpenFile::Kind::Directory && !file.sector_units &&
                                 !parse_lbn_path(split.path);
    const std::uint32_t fd = io().next_fd++;
    io().files.emplace(fd, std::move(file));
    // A file that is there: a provider may serve something else in its
    // place, reading the file's own bytes (read_open_file) if it wants them.
    if (may_be_provided) {
        if (auto filter = provided_file(split, fd)) {
            OpenFile &opened = io().files.at(fd);
            opened.unfiltered_size = opened.size;
            opened.size = filter->size();
            opened.filter = std::move(filter);
            if (trace_io())
                std::cerr << "[io] " << full_path << " is served by the host in place of the file, " << opened.size
                          << " bytes\n";
        }
    }
    return fd;
}

void write_date_time(psprecomp::GuestMemory &memory, std::uint32_t address, std::time_t time) {
    std::tm tm{};
    localtime_r(&time, &tm);
    memory.store16(address, static_cast<std::uint16_t>(tm.tm_year + 1900));
    memory.store16(address + 2u, static_cast<std::uint16_t>(tm.tm_mon + 1));
    memory.store16(address + 4u, static_cast<std::uint16_t>(tm.tm_mday));
    memory.store16(address + 6u, static_cast<std::uint16_t>(tm.tm_hour));
    memory.store16(address + 8u, static_cast<std::uint16_t>(tm.tm_min));
    memory.store16(address + 10u, static_cast<std::uint16_t>(tm.tm_sec));
    memory.store32(address + 12u, 0u);
}

// SceIoStat: mode, attr, size(64), ctime, atime, mtime, private[6].
void write_stat(psprecomp::GuestMemory &memory, std::uint32_t address, bool directory, std::uint64_t size,
                std::uint32_t lba) {
    for (std::uint32_t i = 0; i < 88u; ++i) memory.store8(address + i, 0u);
    memory.store32(address, (directory ? 0x1000u : 0x2000u) | 0x1FFu);
    memory.store32(address + 4u, (directory ? 0x10u : 0x20u) | 0x7u);
    store64(memory, address + 8u, size);
    const std::time_t now = std::time(nullptr);
    write_date_time(memory, address + 16u, now);
    write_date_time(memory, address + 32u, now);
    write_date_time(memory, address + 48u, now);
    memory.store32(address + 64u, lba);
}

} // namespace

// Memory stick path look-ups and the microseconds they took since the last call.
void take_stick_stats(std::uint64_t &lookups, std::uint64_t &microseconds) {
    lookups = g_stick_lookups;
    microseconds = g_stick_lookup_us;
    g_stick_lookups = g_stick_lookup_us = 0u;
}

std::size_t read_open_file(std::uint32_t fd, std::uint64_t offset, std::uint8_t *output, std::size_t size) {
    const auto found = io().files.find(fd);
    if (found == io().files.end()) return 0u;
    OpenFile &file = found->second;
    const std::span<std::uint8_t> out(output, size);
    if (file.kind == OpenFile::Kind::Disc) {
        const std::uint64_t file_size = file.filter ? file.unfiltered_size : file.size;
        if (!io().disc || offset >= file_size) return 0u;
        return io().disc->read(file.disc_offset + offset, out.first(std::min<std::uint64_t>(size, file_size - offset)));
    }
    if (file.kind == OpenFile::Kind::Host) {
        file.host->clear();
        file.host->seekg(static_cast<std::streamoff>(offset));
        file.host->read(reinterpret_cast<char *>(output), static_cast<std::streamsize>(size));
        const auto count = static_cast<std::size_t>(file.host->gcount());
        file.host->clear();
        return count;
    }
    return 0u;
}

void add_file_provider(hle_extension::FileProvider provider) {
    if (provider) io().providers.push_back(std::move(provider));
}

bool set_open_file_filter(std::uint32_t fd, std::shared_ptr<hle_extension::FileFilter> filter) {
    const auto found = io().files.find(fd);
    if (found == io().files.end()) return false;
    OpenFile &file = found->second;
    if ((file.kind != OpenFile::Kind::Disc && file.kind != OpenFile::Kind::Host) || file.sector_units) return false;
    if (filter) {
        if (!file.filter) file.unfiltered_size = file.size;
        file.filter = std::move(filter);
        file.size = file.filter->size();
    } else if (file.filter) {
        file.filter.reset();
        file.size = file.unfiltered_size;
    }
    if (trace_io())
        std::cerr << "[io] filter fd=" << fd << " " << file.path << (file.filter ? " set, size " : " removed, size ")
                  << file.size << "\n";
    return true;
}

// How many `unit`-byte units from `address` fit in guest memory, at most
// `wanted`. A read the game asks for past the end of RAM was a host buffer of
// the whole request (on the 1 GB disc image, hundreds of MB) and then an
// exception: the port's heap ran out (tests 54 and 55).
static std::uint32_t units_that_fit(const psprecomp::GuestMemory &memory, std::uint32_t address, std::uint64_t wanted,
                                    std::uint64_t unit) {
    if (wanted == 0u || memory.contains(address, static_cast<std::size_t>(wanted * unit)))
        return static_cast<std::uint32_t>(wanted);
    std::uint64_t low = 0u, high = wanted;  // low fits, high does not
    while (high - low > 1u) {
        const std::uint64_t middle = (low + high) / 2u;
        if (memory.contains(address, static_cast<std::size_t>(middle * unit))) low = middle;
        else high = middle;
    }
    return static_cast<std::uint32_t>(low);
}

static void note_oversized_read(std::uint32_t fd, const std::string &path, std::uint32_t address, std::uint64_t asked,
                                std::uint32_t fits, std::uint64_t position) {
    static unsigned said = 0u;
    if (said++ < 8u)
        std::cout << "[io] read past the end of guest memory: fd " << fd << " " << path << " at "
                  << psprecomp::hex32(address) << ", asked " << asked << ", " << fits << " fit, position "
                  << position << std::endl;
}

// Reads go to the game's memory through this much host memory at a time.
constexpr std::size_t kReadChunk = 1024u * 1024u;

// sceIoRead through a file's filter: `requested` bytes of what the filter
// gives at the position, which moves by as many.
static std::uint32_t read_filtered(Runtime &rt, std::uint32_t fd, OpenFile &file, std::uint32_t address,
                                   std::uint32_t requested) {
    const std::uint64_t available = file.position < file.size ? file.size - file.position : 0u;
    const std::uint64_t asked = std::min<std::uint64_t>(requested, available);
    const std::uint32_t wanted = units_that_fit(rt.memory(), address, asked, 1u);
    if (wanted != asked) note_oversized_read(fd, file.path, address, asked, wanted, file.position);
    std::vector<std::uint8_t> buffer;
    std::size_t total = 0u;
    while (total < wanted) {
        buffer.resize(std::min<std::size_t>(kReadChunk, wanted - total));
        const std::size_t count = file.filter->read(file.position + total, buffer.data(), buffer.size());
        const std::size_t got = std::min(count, buffer.size());
        rt.memory().copy_in(address + static_cast<std::uint32_t>(total), std::span(buffer.data(), got));
        total += got;
        if (got < buffer.size()) break;
    }
    if (file.kind == OpenFile::Kind::Disc) {
        load_trace::note_disc_read(total);
        fast_loading::note_disc_read();
    } else {
        load_trace::note_memory_stick_read(total);
    }
    if (trace_io())
        std::cerr << "[io] read fd=" << fd << " " << file.path << " filtered offset=" << file.position
                  << " got=" << total << " bytes -> " << psprecomp::hex32(address) << "\n";
    file.position += total;
    return static_cast<std::uint32_t>(total);
}

// A PGD file's decrypted data as a file filter, reading the encrypted bytes
// through read_open_file.
class PgdFilter final : public hle_extension::FileFilter {
public:
    PgdFilter(std::uint32_t fd, pgd::PgdFile file) : fd_(fd), file_(std::move(file)) {}
    [[nodiscard]] std::uint64_t size() const override { return file_.size(); }
    std::size_t read(std::uint64_t offset, std::uint8_t *destination, std::size_t length) override {
        const std::uint32_t fd = fd_;
        return file_.read(offset, std::span<std::uint8_t>(destination, length),
                          [fd](std::uint64_t at, std::span<std::uint8_t> out) {
                              return read_open_file(fd, at, out.data(), out.size());
                          });
    }

private:
    std::uint32_t fd_;
    pgd::PgdFile file_;
};

std::int64_t read_guest_file(const std::string &path, std::uint64_t offset, std::uint8_t *output, std::size_t size) {
    const std::int64_t fd = open_file(path, kOpenRead, false);
    if (fd < 0) return fd;
    const std::size_t count = read_open_file(static_cast<std::uint32_t>(fd), offset, output, size);
    io().files.erase(static_cast<std::uint32_t>(fd));
    return static_cast<std::int64_t>(count);
}

namespace {

// The work of sceIoRead, sceIoWrite and sceIoLseek, shared with their
// asynchronous forms (`async`, for the trace).
#if defined(__vita__)
void finish_async_read(std::uint32_t fd);
#endif
std::uint32_t read_file_op(Runtime &rt, std::uint32_t fd, std::uint32_t address, std::uint32_t requested,
                           bool async = false) {
#if defined(__vita__)
    finish_async_read(fd);
#endif
    const auto started = std::chrono::steady_clock::now();
    auto found = io().files.find(fd);
    if (found == io().files.end() ||
        (found->second.kind != OpenFile::Kind::Disc && found->second.kind != OpenFile::Kind::Host))
        return io_error::kBadFileDescriptor;
    OpenFile &file = found->second;
    if (file.filter) return read_filtered(rt, fd, file, address, requested);
    std::vector<std::uint8_t> buffer;
    std::uint32_t result = 0u;
    std::size_t bytes = 0u;  // copied into the game's memory
    if (file.kind == OpenFile::Kind::Disc) {
        const std::uint64_t available = file.position < file.size ? file.size - file.position : 0u;
        const std::uint64_t asked = std::min<std::uint64_t>(requested, available);
        const std::uint64_t unit = file.sector_units ? IsoImage::kSectorSize : 1u;
        requested = units_that_fit(rt.memory(), address, asked, unit);
        if (requested != asked) note_oversized_read(fd, file.path, address, asked, requested, file.position);
        const std::size_t want = static_cast<std::size_t>(requested) * unit;
        // In whole sectors per piece, so a sector read never splits a sector.
        const std::size_t piece = static_cast<std::size_t>(kReadChunk / unit * unit);
        while (bytes < want) {
            buffer.resize(std::min(piece, want - bytes));
            const std::size_t count = io().disc->read(file.disc_offset + file.position * unit + bytes, buffer);
            const std::size_t got = std::min(count, buffer.size());
            rt.memory().copy_in(address + static_cast<std::uint32_t>(bytes), std::span(buffer.data(), got));
            bytes += got;
            if (got < buffer.size()) break;
        }
        // A raw read answers in sectors, and a partial sector is not one.
        result = static_cast<std::uint32_t>(bytes / unit);
    } else {
        const std::uint32_t asked = requested;
        requested = units_that_fit(rt.memory(), address, asked, 1u);
        if (requested != asked) note_oversized_read(fd, file.path, address, asked, requested, file.position);
        file.host->clear();
        file.host->seekg(static_cast<std::streamoff>(file.position));
        while (bytes < requested) {
            buffer.resize(std::min<std::size_t>(kReadChunk, requested - bytes));
            file.host->read(reinterpret_cast<char *>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
            const std::size_t got = static_cast<std::size_t>(file.host->gcount());
            rt.memory().copy_in(address + static_cast<std::uint32_t>(bytes), std::span(buffer.data(), got));
            bytes += got;
            if (got < buffer.size()) break;
        }
        result = static_cast<std::uint32_t>(bytes);
    }
    // A disc read is what tells a load from play (kernel/fast_loading.hpp).
    if (file.kind == OpenFile::Kind::Disc) {
        load_trace::note_disc_read(bytes);
        fast_loading::note_disc_read();
    } else {
        load_trace::note_memory_stick_read(bytes);
    }
    if (trace_io())
        std::cerr << "[io] read fd=" << fd << " " << file.path
                  << (file.sector_units ? " sector=" : " offset=") << file.position << " got=" << result
                  << (file.sector_units ? " sectors" : " bytes") << " -> " << psprecomp::hex32(address)
                  << (async ? " async" : "") << " in "
                  << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count()
                  << " ms\n";
    file.position += file.kind == OpenFile::Kind::Disc && file.sector_units ? result : bytes;
    return result;
}

#if defined(__vita__)
// ---- Disc reads beside the game ----------------------------------------------
//
// On a PSP a thread that reads the disc waits for the drive while the others
// go on (the game's loading thread reads while its main thread animates). Here
// every guest thread runs on the one host thread, so a read done right there
// stops them all: the game froze for the length of each big read. A large
// read from the disc now goes to a thread on the third core, and only the
// guest thread that asked waits for it (Kernel::wait_host).
struct DiscRead {
    std::uint64_t offset{};
    std::uint8_t *to{};
    std::size_t bytes{};
    std::atomic<bool> done{false};
    std::size_t got{};
};
struct DiscReader {
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<std::shared_ptr<DiscRead>> queue;
    bool started{};
    std::atomic<bool> reading{false};  // a job being read now (test 218)
};
DiscReader &disc_reader() {
    static DiscReader *reader = new DiscReader;  // (never destroyed: its thread may outlive main)
    return *reader;
}
bool disc_reader_busy() {
    DiscReader &r = disc_reader();
    if (!r.started) return false;
    if (r.reading.load(std::memory_order_relaxed)) return true;
    std::lock_guard guard(r.mutex);
    return !r.queue.empty();
}
void *disc_reader_main(void *) {
    // The fourth core, the system's, when CapUnlocker lets applications use
    // it (ur0:tai/CapUnlocker.skprx); the third otherwise.
    if (sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_SYSTEM) < 0) {
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_2);
        std::cout << "[io] disc reads on the third core (the fourth is the system's; CapUnlocker opens it)" << std::endl;
    } else {
        std::cout << "[io] disc reads on the fourth core (CapUnlocker)" << std::endl;
    }
    // Above the SAS mixer (0x60) and ATRAC's decoding ahead (0x61) on the same
    // core. A read mostly waits for the memory card, so it takes little time
    // from them, but at the default priority it only got what they left: since
    // ATRAC's decoding ahead runs raised (test 191), leaving story mode (the
    // music changing, an autosave) read the disc at about 1 MB/s, 1.5 MB in
    // 1.4 s where test 111 took 0.17 s, and the replay menu stalled.
    const int priority = sceKernelChangeThreadPriority(sceKernelGetThreadId(), 0x58);
    std::cout << "[io] disc reads at priority 0x58 (above the audio threads)" << (priority < 0 ? " refused" : "") << std::endl;
    DiscReader &r = disc_reader();
    for (;;) {
        std::shared_ptr<DiscRead> job;
        {
            std::unique_lock lock(r.mutex);
            r.wake.wait(lock, [&r] { return !r.queue.empty(); });
            job = r.queue.front();
            r.queue.pop_front();
        }
        r.reading.store(true, std::memory_order_relaxed);
        job->got = io().disc->read(job->offset, std::span<std::uint8_t>(job->to, job->bytes));
        r.reading.store(false, std::memory_order_relaxed);
        job->done.store(true, std::memory_order_release);
    }
    return nullptr;
}
bool start_disc_reader() {
    DiscReader &r = disc_reader();
    if (r.started) return true;
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 64u << 10u);
    pthread_t thread;
    const bool ok = pthread_create(&thread, &attributes, disc_reader_main, nullptr) == 0;
    pthread_attr_destroy(&attributes);
    if (!ok) return false;
    pthread_detach(thread);
    r.started = true;
    return true;
}
// Reads of at least this many bytes go beside the game; smaller ones (file
// headers, tables) are quicker done in place.
constexpr std::uint32_t kBesideBytes = 64u << 10u;

// sceIoRead for a plain disc file: true when the read was handed to the
// reader (the calling thread then waits for it), false to read in place.
bool read_beside(Runtime &rt, AllegrexContext &ctx, std::uint32_t fd, std::uint32_t address, std::uint32_t requested) {
    static const bool off = portablekit::env("NO_DISC_READS_BESIDE") != nullptr;
    if (off) return false;
    auto found = io().files.find(fd);
    if (found == io().files.end() || found->second.kind != OpenFile::Kind::Disc || found->second.filter) return false;
    OpenFile &file = found->second;
    const std::uint64_t available = file.position < file.size ? file.size - file.position : 0u;
    requested = static_cast<std::uint32_t>(std::min<std::uint64_t>(requested, available));
    const std::uint64_t unit = file.sector_units ? IsoImage::kSectorSize : 1u;
    const std::size_t bytes = static_cast<std::size_t>(requested) * unit;
    // A small read is quicker in place -- unless the reader is busy: then it would wait in place for
    // the reader's current piece of the disc image (one lock, a MiB at a time), with every guest thread
    // held; test 218's log froze 1.5 s at a battle's end in sceIoReadAsync. Behind the reader's queue
    // instead (the same order of reads), the game waits, if at all, in the kernel.
    if (bytes < kBesideBytes && !disc_reader_busy()) return false;
    std::uint8_t *to = rt.memory().raw_pointer(address, bytes);
    if (to == nullptr || !start_disc_reader()) return false;
    auto job = std::make_shared<DiscRead>();
    job->offset = file.disc_offset + file.position * unit;
    job->to = to;
    job->bytes = bytes;
    // The position moves now, as the read will: another read of this file
    // before this one ends starts after it.
    file.position += requested;
    {
        std::lock_guard guard(disc_reader().mutex);
        disc_reader().queue.push_back(job);
    }
    disc_reader().wake.notify_one();
    const std::uint32_t asked = requested;
    static const bool trace = portablekit::env("HITCH_TRACE") != nullptr;
    const auto began = std::chrono::steady_clock::now();
    const std::string reader = trace && bytes >= (512u << 10u) ? psprecomp::runtime_thread_name() : "";
    kernel().wait_host(ctx, std::nullopt, [job, fd, asked, unit, began, reader](bool) -> std::optional<std::uint32_t> {
        if (!job->done.load(std::memory_order_acquire)) return std::nullopt;
        if (!reader.empty())
            std::cout << "[io] '" << reader << "' read " << (job->bytes >> 10u) << " KiB at " << (job->offset >> 20u)
                      << " MiB, back after "
                      << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count()
                      << " ms" << std::endl;
        load_trace::note_disc_read(job->got);
        fast_loading::note_disc_read();
        const std::uint32_t result = static_cast<std::uint32_t>(job->got / unit);
        // A short read leaves the position where the data ended.
        if (result < asked) {
            if (auto again = io().files.find(fd); again != io().files.end()) again->second.position -= asked - result;
        }
        return result;
    });
    return true;
}

// sceIoReadAsync for a plain disc file: the read goes to the reader and the
// game goes on, as on a PSP, where it polls or waits for the drive later.
bool read_async_beside(Runtime &rt, std::uint32_t fd, std::uint32_t address, std::uint32_t requested) {
    static const bool off = portablekit::env("NO_DISC_READS_BESIDE") != nullptr;
    if (off) return false;
    auto found = io().files.find(fd);
    if (found == io().files.end() || found->second.kind != OpenFile::Kind::Disc || found->second.filter) return false;
    OpenFile &file = found->second;
    const std::uint64_t available = file.position < file.size ? file.size - file.position : 0u;
    requested = static_cast<std::uint32_t>(std::min<std::uint64_t>(requested, available));
    const std::uint64_t unit = file.sector_units ? IsoImage::kSectorSize : 1u;
    const std::size_t bytes = static_cast<std::size_t>(requested) * unit;
    // A small read is quicker in place -- unless the reader is busy: then it would wait in place for
    // the reader's current piece of the disc image (one lock, a MiB at a time), with every guest thread
    // held; test 218's log froze 1.5 s at a battle's end in sceIoReadAsync. Behind the reader's queue
    // instead (the same order of reads), the game waits, if at all, in the kernel.
    if (bytes < kBesideBytes && !disc_reader_busy()) return false;
    std::uint8_t *to = rt.memory().raw_pointer(address, bytes);
    if (to == nullptr || !start_disc_reader()) return false;
    auto job = std::make_shared<DiscRead>();
    job->offset = file.disc_offset + file.position * unit;
    job->to = to;
    job->bytes = bytes;
    file.position += requested;
    file.async_read = job;
    file.async_asked = requested;
    file.async_unit = unit;
    {
        std::lock_guard guard(disc_reader().mutex);
        disc_reader().queue.push_back(job);
    }
    disc_reader().wake.notify_one();
    return true;
}

void complete_async(OpenFile &file, std::int64_t result);

// A finished asynchronous read becomes the handle's result. False while it
// still runs.
bool settle_async(OpenFile &file) {
    if (!file.async_read) return true;
    if (!file.async_read->done.load(std::memory_order_acquire)) return false;
    const std::shared_ptr<DiscRead> job = std::move(file.async_read);
    file.async_read.reset();
    load_trace::note_disc_read(job->got);
    fast_loading::note_disc_read();
    const std::uint32_t result = static_cast<std::uint32_t>(job->got / file.async_unit);
    if (result < file.async_asked) file.position -= file.async_asked - result;
    complete_async(file, result);
    return true;
}

// Before anything else is done with a handle, its read in flight ends.
void finish_async_read(std::uint32_t fd) {
    const auto found = io().files.find(fd);
    if (found == io().files.end() || !found->second.async_read) return;
    while (!settle_async(found->second)) std::this_thread::sleep_for(std::chrono::microseconds(500));
}

// Every vblank, so that a game waiting on the completion callback hears of it.
void settle_all_async() {
    for (auto &[fd, file] : io().files) settle_async(file);
}
#endif

std::uint32_t write_file_op(Runtime &rt, std::uint32_t fd, std::uint32_t address, std::uint32_t size) {
    if (fd == 1u || fd == 2u) {
        std::string text(size, '\0');
        for (std::uint32_t i = 0; i < size; ++i) text[i] = static_cast<char>(rt.memory().load8(address + i));
        std::cerr << "[guest] " << text;
        return size;
    }
    auto found = io().files.find(fd);
    if (found == io().files.end() || found->second.kind != OpenFile::Kind::Host) {
        return io_error::kBadFileDescriptor;
    }
    std::vector<char> data(size);
    for (std::uint32_t i = 0; i < size; ++i) data[i] = static_cast<char>(rt.memory().load8(address + i));
    OpenFile &file = found->second;
    file.host->clear();
    file.host->seekp(static_cast<std::streamoff>(file.position));
    file.host->write(data.data(), size);
    file.host->flush();
    file.position += size;
    file.size = std::max(file.size, file.position);
    return size;
}

std::int64_t lseek_op(std::uint32_t fd, std::int64_t offset, std::uint32_t whence) {
#if defined(__vita__)
    finish_async_read(fd);
#endif
    auto found = io().files.find(fd);
    if (found == io().files.end()) return static_cast<std::int32_t>(io_error::kBadFileDescriptor);
    OpenFile &file = found->second;
    std::int64_t base = 0;
    switch (whence) {
    case 0u: base = 0; break;
    case 1u: base = static_cast<std::int64_t>(file.position); break;
    case 2u: base = static_cast<std::int64_t>(file.size); break;
    default:
        return static_cast<std::int32_t>(io_error::kInvalidArgument);
    }
    const std::int64_t target = base + offset;
    if (target < 0) {
        return static_cast<std::int32_t>(io_error::kInvalidArgument);
    }
    file.position = static_cast<std::uint64_t>(target);
    if (trace_io())
        std::cerr << "[io] lseek fd=" << fd << " " << file.path << " -> " << file.position << "\n";
    return static_cast<std::int64_t>(file.position);
}

namespace async_error {
constexpr std::uint32_t kBusy = 0x80020329u;     // SCE_KERNEL_ERROR_ASYNC_BUSY
constexpr std::uint32_t kNoAsync = 0x8002032Au;  // SCE_KERNEL_ERROR_NOASYNC
} // namespace async_error

// Records the result of an operation started on `fd` and tells the handle's
// callback, if it has one, as a PSP does when the operation completes.
void complete_async(OpenFile &file, std::int64_t result) {
    file.async_result = result;
    if (file.async_callback != 0) kernel().notify_callback(file.async_callback, file.async_callback_argument);
}

// The handle an asynchronous call names, if it can start one: it exists and
// has no result waiting to be collected.
OpenFile *async_handle(std::uint32_t fd, std::uint32_t &error) {
    const auto found = io().files.find(fd);
    if (found == io().files.end()) {
        error = io_error::kBadFileDescriptor;
        return nullptr;
    }
    bool running = false;
#if defined(__vita__)
    running = found->second.async_read != nullptr;
#endif
    if (found->second.async_result || found->second.release_after_async || running) {
        error = async_error::kBusy;
        return nullptr;
    }
    return &found->second;
}

// Hands over the result of the operation in flight: the call's own v0 is 0
// and the result goes to *result (64-bit). A handle opened or closed
// asynchronously for nothing more goes away once its result is taken.
std::uint32_t collect_async(Runtime &rt, std::uint32_t fd, std::uint32_t result_address) {
    const auto found = io().files.find(fd);
    if (found == io().files.end()) return io_error::kBadFileDescriptor;
    if (!found->second.async_result) return async_error::kNoAsync;
    const std::int64_t result = *found->second.async_result;
    found->second.async_result.reset();
    if (result_address != 0u) store64(rt.memory(), result_address, static_cast<std::uint64_t>(result));
    if (trace_io()) std::cerr << "[io] async result fd=" << fd << " -> " << result << "\n";
    if (found->second.release_after_async) io().files.erase(found);
    return 0u;
}

// sceIoIoctl(fd, command, in, in size, out, out size). What a disc file
// answers, as the games that ask use it (traced with <prefix>_TRACE_IO):
//   0x01020006  its first sector on the disc (4 bytes out). Patapon asks it
//               of each archive it opens, before it seeks and reads.
//   0x01020007  its size in bytes (4 bytes out).
//   0x01010005  seek: 16 bytes in, a 64-bit byte offset and a 32-bit whence
//               (0 from the start, 1 from here, 2 from the end). Patapon
//               seeks its archives so, all from the start, then reads.
// Anything else is logged once and answered 0, as before.
std::uint32_t ioctl_op(Runtime &rt, AllegrexContext &ctx) {
    const std::uint32_t fd = arg(ctx, 0);
    const std::uint32_t command = arg(ctx, 1);
    const std::uint32_t input = arg(ctx, 2);
    const std::uint32_t input_size = arg(ctx, 3);
    const std::uint32_t output = ctx.gpr[8];        // t0
    const std::uint32_t output_size = ctx.gpr[9];   // t1
    auto &memory = rt.memory();
    const auto found = io().files.find(fd);
    if (found == io().files.end()) return io_error::kBadFileDescriptor;
    OpenFile &file = found->second;
    // PGD: the key of a file opened with flag 0x40000000. The header is read
    // and checked; from here on reads and seeks see the decrypted data, through
    // a file filter (hle_extension::set_file_filter). Phantasy Star Portable 2
    // Infinity opens INSDIR/MEDIA.FPB this way.
    if (command == pgd::kIoctlSetKey && input != 0u && input_size >= 16u && !file.sector_units &&
        (file.kind == OpenFile::Kind::Disc || file.kind == OpenFile::Kind::Host)) {
        // What a PSP answers for a PGD file it cannot use has not been
        // traced: the I/O error.
        constexpr std::uint32_t kPgdUnusable = 0x80010005u;
        pgd::Block vkey{};
        for (std::uint32_t i = 0; i < 16u; ++i) vkey[i] = memory.load8(input + i);
        std::vector<std::uint8_t> header(pgd::kHeaderSize);
        header.resize(read_open_file(fd, 0u, header.data(), header.size()));
        const std::uint64_t raw_size = file.filter ? file.unfiltered_size : file.size;
        std::string error;
        auto opened = pgd::PgdFile::open(header, vkey, raw_size, pgd::player_keys(), error);
        if (!opened) {
            log_once("pgd-" + file.path, "[pgd] " + file.path + ": cannot decrypt: " + error +
                                             " (see docs/DESKTOP_APP.md, \"PGD data\")");
            return kPgdUnusable;
        }
        if (trace_io()) std::cerr << "[io] pgd " << file.path << " size " << opened->size() << "\n";
        (void)set_open_file_filter(fd, std::make_shared<PgdFilter>(fd, std::move(*opened)));
        file.position = 0u;
        return 0u;
    }
    if (file.kind == OpenFile::Kind::Disc && command == 0x01010005u && input != 0u && input_size >= 12u) {
        const auto offset = static_cast<std::int64_t>(static_cast<std::uint64_t>(memory.load32(input)) |
                                                      (static_cast<std::uint64_t>(memory.load32(input + 4u)) << 32u));
        const std::int64_t position = lseek_op(fd, offset, memory.load32(input + 8u));
        return position < 0 ? static_cast<std::uint32_t>(position) : 0u;
    }
    if (file.kind == OpenFile::Kind::Disc && !file.sector_units && output != 0u && output_size >= 4u) {
        if (command == 0x01020006u) {
            const auto sector = static_cast<std::uint32_t>(file.disc_offset / IsoImage::kSectorSize);
            memory.store32(output, sector);
            if (trace_io()) std::cerr << "[io] ioctl " << file.path << " first sector -> " << sector << "\n";
            return 0u;
        }
        if (command == 0x01020007u) {
            memory.store32(output, static_cast<std::uint32_t>(file.size));
            if (trace_io()) std::cerr << "[io] ioctl " << file.path << " size -> " << file.size << "\n";
            return 0u;
        }
    }
    std::string description = "[io] ioctl fd=" + std::to_string(fd) + " " + file.path + " cmd=" +
                               psprecomp::hex32(command) + " in=" + std::to_string(input_size) + " bytes";
    if (input != 0u && input_size != 0u && input_size <= 64u) {
        description += ":";
        for (std::uint32_t i = 0; i < input_size; ++i)
            description += " " + psprecomp::hex32(memory.load8(input + i)).substr(8u);
    }
    description += " out=" + psprecomp::hex32(output) + "/" + std::to_string(output_size);
    log_once("ioctl-" + psprecomp::hex32(command), description + " (unhandled, returning 0)");
    return 0u;
}

void register_async_io(HleRegistrar &hle) {
    hle.add("IoFileMgrForUser", "sceIoIoctlAsync", [](Runtime &rt, AllegrexContext &ctx) {
        std::uint32_t error = 0u;
        OpenFile *file = async_handle(arg(ctx, 0), error);
        if (file == nullptr) {
            kernel().finish(ctx, error);
            return;
        }
        const std::uint32_t result = ioctl_op(rt, ctx);
        complete_async(*file, static_cast<std::int32_t>(result));
        kernel().finish(ctx, 0u);
    });
    // sceIoOpenAsync(path, flags, mode): a handle at once; the open's own
    // result (the handle, or an error) when the game collects it.
    hle.add("IoFileMgrForUser", "sceIoOpenAsync", [](Runtime &rt, AllegrexContext &ctx) {
        const std::string path = read_cstring(rt.memory(), arg(ctx, 0), 256u);
        const std::int64_t fd = open_file(path, arg(ctx, 1));
        if (trace_io() || fd < 0)
            std::cerr << "[io] open async " << path << " flags=" << psprecomp::hex32(arg(ctx, 1)) << " -> "
                      << psprecomp::hex32(static_cast<std::uint32_t>(fd)) << "\n";
        if (fd >= 0) {
            complete_async(io().files.at(static_cast<std::uint32_t>(fd)), fd);
            kernel().finish(ctx, static_cast<std::uint32_t>(fd));
            return;
        }
        // A handle that exists only to report the failure.
        OpenFile failed;
        failed.kind = OpenFile::Kind::Failed;
        failed.path = path;
        failed.release_after_async = true;
        const std::uint32_t handle = io().next_fd++;
        failed.async_result = fd;
        io().files.emplace(handle, std::move(failed));
        kernel().finish(ctx, handle);
    });
    hle.add("IoFileMgrForUser", "sceIoCloseAsync", [](Runtime &, AllegrexContext &ctx) {
        std::uint32_t error = 0u;
        OpenFile *file = async_handle(arg(ctx, 0), error);
        if (file == nullptr) {
            kernel().finish(ctx, error);
            return;
        }
        file->host.reset();
        file->filter.reset();
        file->kind = OpenFile::Kind::Failed;
        file->release_after_async = true;
        complete_async(*file, 0);
        kernel().finish(ctx, 0u);
    });
    hle.add("IoFileMgrForUser", "sceIoReadAsync", [](Runtime &rt, AllegrexContext &ctx) {
        std::uint32_t error = 0u;
        OpenFile *file = async_handle(arg(ctx, 0), error);
        if (file == nullptr) {
            kernel().finish(ctx, error);
            return;
        }
#if defined(__vita__)
        static const bool hooked = [] {
            kernel().add_vblank_hook(settle_all_async);
            return true;
        }();
        (void)hooked;
        if (read_async_beside(rt, arg(ctx, 0), arg(ctx, 1), arg(ctx, 2))) {
            kernel().finish(ctx, 0u);
            return;
        }
#endif
        const auto began = std::chrono::steady_clock::now();
        const std::uint32_t result = read_file_op(rt, arg(ctx, 0), arg(ctx, 1), arg(ctx, 2), true);
        if (const auto took = std::chrono::steady_clock::now() - began; took > std::chrono::milliseconds(100))
            std::cout << "[io] sceIoReadAsync read " << arg(ctx, 2) << " in place, "
                      << (file->kind == OpenFile::Kind::Disc ? (file->filter ? "a filtered disc file" : "a disc file")
                                                             : "not a disc file")
                      << ": " << std::chrono::duration_cast<std::chrono::milliseconds>(took).count()
                      << " ms with every guest thread held (test 218)" << std::endl;
        complete_async(*file, static_cast<std::int32_t>(result));
        kernel().finish(ctx, 0u);
    });
    hle.add("IoFileMgrForUser", "sceIoWriteAsync", [](Runtime &rt, AllegrexContext &ctx) {
        std::uint32_t error = 0u;
        OpenFile *file = async_handle(arg(ctx, 0), error);
        if (file == nullptr) {
            kernel().finish(ctx, error);
            return;
        }
        const std::uint32_t result = write_file_op(rt, arg(ctx, 0), arg(ctx, 1), arg(ctx, 2));
        complete_async(*file, static_cast<std::int32_t>(result));
        kernel().finish(ctx, 0u);
    });
    // sceIoLseekAsync(fd, SceOff offset, whence): offset in a2:a3, whence in t0.
    hle.add("IoFileMgrForUser", "sceIoLseekAsync", [](Runtime &, AllegrexContext &ctx) {
        std::uint32_t error = 0u;
        OpenFile *file = async_handle(arg(ctx, 0), error);
        if (file == nullptr) {
            kernel().finish(ctx, error);
            return;
        }
        complete_async(*file, lseek_op(arg(ctx, 0), static_cast<std::int64_t>(arg64(ctx, 2)), arg(ctx, 4)));
        kernel().finish(ctx, 0u);
    });
    hle.add("IoFileMgrForUser", "sceIoLseek32Async", [](Runtime &, AllegrexContext &ctx) {
        std::uint32_t error = 0u;
        OpenFile *file = async_handle(arg(ctx, 0), error);
        if (file == nullptr) {
            kernel().finish(ctx, error);
            return;
        }
        const auto offset = static_cast<std::int64_t>(static_cast<std::int32_t>(arg(ctx, 1)));
        complete_async(*file, lseek_op(arg(ctx, 0), offset, arg(ctx, 2)));
        kernel().finish(ctx, 0u);
    });
    // Waiting gives the result in *res once the operation is over; polling
    // answers 1 while a disc read still runs beside the game (the only
    // operation that can), else as waiting does.
    const auto settle_or_wait = [](Runtime &rt, AllegrexContext &ctx, std::uint32_t fd, std::uint32_t res, bool poll) {
#if defined(__vita__)
        const auto found = io().files.find(fd);
        if (found != io().files.end() && !settle_async(found->second)) {
            if (poll) {
                kernel().finish(ctx, 1u);
                return;
            }
            Runtime *runtime = &rt;
            kernel().wait_host(ctx, std::nullopt, [runtime, fd, res](bool) -> std::optional<std::uint32_t> {
                const auto again = io().files.find(fd);
                if (again != io().files.end() && !settle_async(again->second)) return std::nullopt;
                return collect_async(*runtime, fd, res);
            });
            return;
        }
#endif
        (void)poll;
        kernel().finish(ctx, collect_async(rt, fd, res));
    };
    hle.add("IoFileMgrForUser", "sceIoWaitAsync", [settle_or_wait](Runtime &rt, AllegrexContext &ctx) {
        settle_or_wait(rt, ctx, arg(ctx, 0), arg(ctx, 1), false);
    });
    hle.add("IoFileMgrForUser", "sceIoWaitAsyncCB", [settle_or_wait](Runtime &rt, AllegrexContext &ctx) {
        settle_or_wait(rt, ctx, arg(ctx, 0), arg(ctx, 1), false);
    });
    hle.add("IoFileMgrForUser", "sceIoPollAsync", [settle_or_wait](Runtime &rt, AllegrexContext &ctx) {
        settle_or_wait(rt, ctx, arg(ctx, 0), arg(ctx, 1), true);
    });
    // (fd, poll, res)
    hle.add("IoFileMgrForUser", "sceIoGetAsyncStat", [settle_or_wait](Runtime &rt, AllegrexContext &ctx) {
        settle_or_wait(rt, ctx, arg(ctx, 0), arg(ctx, 2), arg(ctx, 1) != 0u);
    });
    hle.add("IoFileMgrForUser", "sceIoSetAsyncCallback", [](Runtime &, AllegrexContext &ctx) {
        const auto found = io().files.find(arg(ctx, 0));
        if (found == io().files.end()) {
            kernel().finish(ctx, io_error::kBadFileDescriptor);
            return;
        }
        found->second.async_callback = static_cast<SceUID>(arg(ctx, 1));
        found->second.async_callback_argument = arg(ctx, 2);
        // An operation that finished before the callback was set (they all
        // finish when issued here; on a PSP an asynchronous open is still
        // running when the game sets its callback next) is reported now.
        // Patapon opens its files asynchronously, sets the callback, and
        // waits for it.
        if (found->second.async_result && found->second.async_callback != 0)
            kernel().notify_callback(found->second.async_callback, found->second.async_callback_argument);
        kernel().finish(ctx, 0u);
    });
    // The priority of the thread a PSP runs asynchronous calls on; there is
    // no such thread here. (fd, priority); fd -1 sets the default.
    hle.add("IoFileMgrForUser", "sceIoChangeAsyncPriority", [](Runtime &, AllegrexContext &ctx) {
        const std::uint32_t fd = arg(ctx, 0);
        kernel().finish(ctx, fd == 0xFFFFFFFFu || io().files.contains(fd) ? 0u : io_error::kBadFileDescriptor);
    });
}

} // namespace

const std::filesystem::path &disc_image_path() { return io().disc_path; }
const std::filesystem::path &memory_stick_path() { return io().memory_stick; }

void register_io(HleRegistrar &hle, const std::filesystem::path &disc_image, const std::filesystem::path &memory_stick) {
    if (!disc_image.empty()) {
        io().disc = std::make_unique<IsoImage>(disc_image);
        io().disc_path = disc_image;
    }
    // The image into the file cache while the game boots
    // (IsoImage::read_through_in_background); <prefix>_NO_DISC_READ_THROUGH
    // leaves every read to the drive, as before.
    if (io().disc && portablekit::env("NO_DISC_READ_THROUGH") == nullptr) io().disc->read_through_in_background();
    io().memory_stick = memory_stick;

    hle.add("IoFileMgrForUser", "sceIoOpen", [](Runtime &rt, AllegrexContext &ctx) {
        const std::string path = read_cstring(rt.memory(), arg(ctx, 0), 256u);
        const std::int64_t fd = open_file(path, arg(ctx, 1));
        if (trace_io() || fd < 0)
            std::cerr << "[io] open " << path << " flags=" << psprecomp::hex32(arg(ctx, 1)) << " -> "
                      << psprecomp::hex32(static_cast<std::uint32_t>(fd)) << "\n";
        kernel().finish(ctx, static_cast<std::uint32_t>(fd));
    });
    hle.add("IoFileMgrForUser", "sceIoClose", [](Runtime &, AllegrexContext &ctx) {
#if defined(__vita__)
        finish_async_read(arg(ctx, 0));
#endif
        kernel().finish(ctx, io().files.erase(arg(ctx, 0)) != 0u ? 0u : io_error::kBadFileDescriptor);
    });
    hle.add("IoFileMgrForUser", "sceIoRead", [](Runtime &rt, AllegrexContext &ctx) {
#if defined(__vita__)
        if (read_beside(rt, ctx, arg(ctx, 0), arg(ctx, 1), arg(ctx, 2))) return;
#endif
        kernel().finish(ctx, read_file_op(rt, arg(ctx, 0), arg(ctx, 1), arg(ctx, 2)));
    });
    hle.add("IoFileMgrForUser", "sceIoWrite", [](Runtime &rt, AllegrexContext &ctx) {
        kernel().finish(ctx, write_file_op(rt, arg(ctx, 0), arg(ctx, 1), arg(ctx, 2)));
    });
    hle.add("IoFileMgrForUser", "sceIoLseek", [](Runtime &, AllegrexContext &ctx) {
        kernel().finish64(ctx, static_cast<std::uint64_t>(lseek_op(arg(ctx, 0), static_cast<std::int64_t>(arg64(ctx, 2)), arg(ctx, 4))));
    });
    // sceIoLseek32(fd, offset, whence): a 32-bit offset and result.
    hle.add("IoFileMgrForUser", "sceIoLseek32", [](Runtime &, AllegrexContext &ctx) {
        const auto offset = static_cast<std::int64_t>(static_cast<std::int32_t>(arg(ctx, 1)));
        kernel().finish(ctx, static_cast<std::uint32_t>(lseek_op(arg(ctx, 0), offset, arg(ctx, 2))));
    });
    register_async_io(hle);
    // sceIoChdir(path): the directory later paths without a device are
    // relative to. God of War (UCES00842) sets it at start-up.
    hle.add("IoFileMgrForUser", "sceIoChdir", [](Runtime &rt, AllegrexContext &ctx) {
        const std::string path = read_cstring(rt.memory(), arg(ctx, 0), 256u);
        const SplitPath split = split_path(path);
        std::uint32_t result = 0u;
        if (split.device == Device::Disc) {
            std::optional<IsoImage::Entry> entry;
            if (io().disc) entry = io().disc->find(split.path);
            if (!split.path.empty() && (!entry || !entry->directory)) result = io_error::kFileNotFound;
        } else if (split.device == Device::MemoryStick) {
            std::error_code ec;
            if (!std::filesystem::is_directory(host_path(split.path), ec)) result = io_error::kFileNotFound;
        } else {
            result = io_error::kDeviceNotFound;
        }
        if (result == 0u) {
            const std::string device = split.device == Device::Disc ? "disc0:" : "ms0:";
            io().current_directory = device + "/" + split.path;
        }
        if (trace_io()) std::cerr << "[io] chdir " << path << " -> " << psprecomp::hex32(result) << "\n";
        kernel().finish(ctx, result);
    });
    hle.add("IoFileMgrForUser", "sceIoGetstat", [](Runtime &rt, AllegrexContext &ctx) {
        const std::string path = read_cstring(rt.memory(), arg(ctx, 0), 256u);
        const SplitPath split = split_path(path);
        std::uint32_t result = io_error::kFileNotFound;
        if (split.device == Device::Disc && io().disc) {
            if (const auto entry = io().disc->find(split.path)) {
                write_stat(rt.memory(), arg(ctx, 1), entry->directory, entry->size, entry->lba);
                result = 0u;
            }
        } else if (split.device == Device::MemoryStick && kTrustListings) {
            // From the folder's listing: no question to the memory stick.
            const auto host = host_path(split.path);
            const auto leaf = host.filename().string();
            if (const ListedEntry *entry = leaf.empty() ? nullptr : listed_entry(host.parent_path(), leaf)) {
                write_stat(rt.memory(), arg(ctx, 1), entry->directory, entry->directory ? 0u : entry->size, 0u);
                result = 0u;
            }
        } else if (split.device == Device::MemoryStick) {
            std::error_code ec;
            const auto host = host_path(split.path);
            if (std::filesystem::exists(host, ec)) {
                const bool directory = std::filesystem::is_directory(host, ec);
                write_stat(rt.memory(), arg(ctx, 1), directory, directory ? 0u : std::filesystem::file_size(host, ec), 0u);
                result = 0u;
            }
        }
        // A file only the host serves (hle_extension::add_file_provider).
        if (result != 0u && (split.device == Device::MemoryStick || (split.device == Device::Disc && io().disc))) {
            if (const auto filter = provided_file(split, 0u)) {
                write_stat(rt.memory(), arg(ctx, 1), false, filter->size(), 0u);
                result = 0u;
            }
        }
        // Misses are logged, but not all of them: the game asks about a few
        // hundred DLC files (.edat) that are not there at every start; those
        // after the eighth are not said. Any other miss is said once a path,
        // up to 256 paths (graphics test 161: test 160 said one each time it
        // came, and a file the game looks for over and over cost a log line
        // every time: the frame rate fell).
        static unsigned misses = 0;
        static std::unordered_set<std::string> said;
        const bool dlc = path.size() >= 5u && (path.compare(path.size() - 5u, 5u, ".edat") == 0 ||
                                               path.compare(path.size() - 5u, 5u, ".EDAT") == 0);
        const bool first = !dlc && result != 0u && said.size() < 256u && said.insert(path).second;
        if (trace_io() || first || (result != 0u && dlc && ++misses <= 8u))
            std::cerr << "[io] getstat " << path << " -> " << psprecomp::hex32(result) << "\n";
        if (!trace_io() && result != 0u && dlc && misses == 8u)
            std::cerr << "[io] (further missing .edat files not logged)\n";
        kernel().finish(ctx, result);
    });
    hle.add("IoFileMgrForUser", "sceIoDopen", [](Runtime &rt, AllegrexContext &ctx) {
        const std::string path = read_cstring(rt.memory(), arg(ctx, 0), 256u);
        const SplitPath split = split_path(path);
        bool exists = false;
        if (split.device == Device::Disc && io().disc) {
            const auto entry = io().disc->find(split.path);
            exists = split.path.empty() || (entry && entry->directory);
        } else if (split.device == Device::MemoryStick) {
            std::error_code ec;
            exists = std::filesystem::is_directory(host_path(split.path), ec);
        }
        if (!exists) {
            std::cerr << "[io] dopen " << path << " -> not found\n";
            kernel().finish(ctx, io_error::kFileNotFound);
            return;
        }
        OpenFile file;
        file.kind = OpenFile::Kind::Directory;
        file.path = path;
        // "." and ".." first in a memory stick folder, as FAT has them (not
        // at its root). The disc lists none: Vice City Stories walks
        // PSP_GAME recursively and descends into every folder it is given,
        // "." included.
        const bool root = split.path.empty();
        if (!root && split.device == Device::MemoryStick) {
            file.entries.push_back({".", true, 0u, 0u});
            file.entries.push_back({"..", true, 0u, 0u});
        }
        if (split.device == Device::Disc) {
            for (const std::string &name : io().disc->list(split.path)) {
                const auto entry = io().disc->find(root ? name : split.path + "/" + name);
                if (entry) file.entries.push_back({name, entry->directory, entry->size, entry->lba});
            }
        } else {
            std::error_code ec;
            for (const auto &entry : std::filesystem::directory_iterator(host_path(split.path), ec)) {
                std::error_code size_ec;
                const bool directory = entry.is_directory(size_ec);
                file.entries.push_back({install::path_to_utf8(entry.path().filename()), directory,
                                        directory ? 0u : entry.file_size(size_ec), 0u});
            }
        }
        const std::uint32_t fd = io().next_fd++;
        io().files.emplace(fd, std::move(file));
        kernel().finish(ctx, fd);
    });
    // SceIoDirent: a SceIoStat (88 bytes), then the name (256), then d_private.
    // 1 for an entry, 0 past the last.
    hle.add("IoFileMgrForUser", "sceIoDread", [](Runtime &rt, AllegrexContext &ctx) {
        const auto found = io().files.find(arg(ctx, 0));
        if (found == io().files.end() || found->second.kind != OpenFile::Kind::Directory) {
            kernel().finish(ctx, io_error::kBadFileDescriptor);
            return;
        }
        OpenFile &directory = found->second;
        if (directory.next_entry >= directory.entries.size()) {
            kernel().finish(ctx, 0u);
            return;
        }
        const OpenFile::DirectoryEntry &entry = directory.entries[directory.next_entry++];
        auto &memory = rt.memory();
        const std::uint32_t dirent = arg(ctx, 1);
        write_stat(memory, dirent, entry.directory, entry.size, entry.lba);
        for (std::uint32_t i = 0; i < 256u; ++i)
            memory.store8(dirent + 88u + i, i < entry.name.size() ? static_cast<std::uint8_t>(entry.name[i]) : 0u);
        if (trace_io())
            std::cerr << "[io] dread " << directory.path << " -> " << entry.name << " lba=" << entry.lba
                      << " size=" << entry.size << "\n";
        kernel().finish(ctx, 1u);
    });
    hle.add("IoFileMgrForUser", "sceIoDclose", [](Runtime &, AllegrexContext &ctx) {
        kernel().finish(ctx, io().files.erase(arg(ctx, 0)) != 0u ? 0u : io_error::kBadFileDescriptor);
    });
    // sceIoMkdir(path, mode), sceIoRmdir(path), sceIoRemove(path): on the
    // memory stick, which is a host folder; the disc is read-only. God of
    // War and Vice City Stories import them; no game has been seen calling
    // them yet.
    const auto stick_op = [](const char *name, int op) {
        return [name, op](Runtime &rt, AllegrexContext &ctx) {
            static std::set<std::string> said;
            if (said.insert(name).second) std::cerr << "[io] " << name << " (UNVERIFIED: no game traced yet)\n";
            const std::string path = read_cstring(rt.memory(), arg(ctx, 0), 256u);
            const SplitPath split = split_path(path);
            if (split.device != Device::MemoryStick) {
                kernel().finish(ctx, split.device == Device::Disc ? io_error::kReadOnly : io_error::kDeviceNotFound);
                return;
            }
            std::error_code ec;
            const auto host = host_path(split.path);
            forget_listings();
            bool ok = false;
            if (op == 0) ok = std::filesystem::create_directory(host, ec) && !ec;
            else if (op == 1) ok = std::filesystem::is_directory(host, ec) && std::filesystem::is_empty(host, ec) &&
                                   std::filesystem::remove(host, ec);
            else ok = std::filesystem::is_regular_file(host, ec) && std::filesystem::remove(host, ec);
            if (trace_io()) std::cerr << "[io] " << name << " " << path << (ok ? " ok" : " failed") << "\n";
            kernel().finish(ctx, ok ? 0u : io_error::kFileNotFound);
        };
    };
    hle.add("IoFileMgrForUser", "sceIoMkdir", stick_op("sceIoMkdir", 0));
    hle.add("IoFileMgrForUser", "sceIoRmdir", stick_op("sceIoRmdir", 1));
    hle.add("IoFileMgrForUser", "sceIoRemove", stick_op("sceIoRemove", 2));
    hle.add("IoFileMgrForUser", "sceIoRename", [](Runtime &rt, AllegrexContext &ctx) {
        const SplitPath from = split_path(read_cstring(rt.memory(), arg(ctx, 0), 256u));
        const SplitPath to = split_path(read_cstring(rt.memory(), arg(ctx, 1), 256u));
        if (from.device != Device::MemoryStick || to.device != Device::MemoryStick) {
            kernel().finish(ctx, io_error::kReadOnly);
            return;
        }
        std::error_code ec;
        forget_listings();
        std::filesystem::rename(host_path(from.path), host_path(to.path), ec);
        kernel().finish(ctx, ec ? io_error::kFileNotFound : 0u);
    });
    // sceIoIoctl(fd, command, in, in_size, out, out_size). What a game asks of
    // a file this way is device-specific and undocumented here, so nothing is
    // guessed at: every call is reported once with the buffer the game filled
    // in, which is how the command should be worked out.
    hle.add("IoFileMgrForUser", "sceIoIoctl", [](Runtime &rt, AllegrexContext &ctx) {
        kernel().finish(ctx, ioctl_op(rt, ctx));
    });

    hle.add("IoFileMgrForUser", "sceIoDevctl", [](Runtime &rt, AllegrexContext &ctx) {
        const std::string device = read_cstring(rt.memory(), arg(ctx, 0), 64u);
        const std::uint32_t command = arg(ctx, 1);
        const std::uint32_t input = arg(ctx, 2);
        const std::uint32_t output = arg(ctx, 4);
        const std::uint32_t output_length = arg(ctx, 5);
        auto &memory = rt.memory();
        switch (command) {
        case 0x02015804u:    // register memory stick insert/eject callback (ms0:)
        case 0x02415821u: {  // the same for fatms0:
            // The game waits for the first notification before it continues, and
            // refuses to save while it has not been told a card is inserted, so
            // report the card as present right away.
            const std::uint32_t callback = input != 0u ? memory.load32(input) : 0u;
            if (callback != 0u) kernel().notify_callback(static_cast<SceUID>(callback), 1u);
            break;
        }
        case 0x02015805u: // unregister
        case 0x02415822u:
            break;
        case 0x02025801u: // memory stick state: 4 = inserted and ready
        case 0x02025806u: // memory stick inserted
            if (output != 0u && output_length >= 4u) memory.store32(output, command == 0x02025801u ? 4u : 1u);
            break;
        case 0x02425823u: // fatms inserted
            if (output != 0u && output_length >= 4u) memory.store32(output, 1u);
            break;
        // A pair of commands on the UMD device that ask the drive to read a
        // range of sectors ahead of the game reading them. What each one is
        // for was read out of the game's own code around the call, not
        // guessed: see the comment on kDiscReadAhead below.
        case kDiscReadAheadStart:
        case kDiscReadAheadWait: {
            if (split_path(device).device != Device::Disc) {
                kernel().finish(ctx, io_error::kDeviceNotFound);
                return;
            }
            const std::uint32_t input_length = arg(ctx, 3);
            if (command == kDiscReadAheadStart) {
                if (input == 0u || input_length < 16u || output == 0u || output_length < 4u) {
                    kernel().finish(ctx, io_error::kInvalidArgument);
                    return;
                }
                DiscReadAhead request;
                request.lba = memory.load32(input + 4u);
                request.sectors = memory.load32(input + 12u);
                const std::uint32_t id = io().next_read_ahead++;
                io().read_ahead.emplace(id, request);
                memory.store32(output, id);
                if (trace_io())
                    std::cerr << "[io] " << device << " read ahead " << request.sectors
                              << " sectors from " << request.lba << " -> id " << id << "\n";
                kernel().finish(ctx, 0u);
                return;
            }
            if (input == 0u || input_length < 4u) {
                kernel().finish(ctx, io_error::kInvalidArgument);
                return;
            }
            const std::uint32_t id = memory.load32(input);
            const auto found = io().read_ahead.find(id);
            if (found == io().read_ahead.end()) {
                std::cerr << "[io] " << device << " asked to wait for read ahead " << id
                          << ", which was never started\n";
                kernel().finish(ctx, io_error::kInvalidArgument);
                return;
            }
            // Nothing is outstanding: the image is a host file, so the range
            // was already there when it was asked for. Zero is what says so —
            // see the comment on kDiscReadAheadWait.
            if (trace_io())
                std::cerr << "[io] " << device << " read ahead " << id << " of " << found->second.sectors
                          << " sectors from " << found->second.lba << " has nothing outstanding\n";
            io().read_ahead.erase(found);
            kernel().finish(ctx, 0u);
            return;
        }
        case 0x02425818u: { // free space: input holds a pointer to the info block
            const std::uint32_t info = input != 0u ? memory.load32(input) : 0u;
            if (info != 0u) {
                constexpr std::uint32_t kSectorSize = 0x200u;
                constexpr std::uint32_t kSectorsPerCluster = 0x20u;
                constexpr std::uint32_t kFreeClusters = 0x100000u / 0x10u; // ~1 GiB free
                memory.store32(info, kFreeClusters * 2u);
                memory.store32(info + 4u, kFreeClusters);
                memory.store32(info + 8u, kFreeClusters);
                memory.store32(info + 12u, kSectorSize);
                memory.store32(info + 16u, kSectorsPerCluster);
            }
            break;
        }
        default: {
            // Report the buffers too: what a device is being asked for is
            // usually legible in what the game sends and how much room it
            // leaves for the answer.
            const std::uint32_t input_length = arg(ctx, 3);
            std::string description = "[io] devctl " + device + " cmd=" + psprecomp::hex32(command) +
                                      " in=" + std::to_string(input_length) + " out=" +
                                      std::to_string(output_length);
            if (input != 0u && input_length != 0u && input_length <= 64u) {
                description += " sent:";
                for (std::uint32_t i = 0; i < input_length; ++i)
                    description += " " + psprecomp::hex32(memory.load8(input + i)).substr(8u);
            }
            log_once("devctl:" + device + psprecomp::hex32(command), description + " (unhandled, returning 0)");
        }
            break;
        }
        kernel().finish(ctx, 0u);
    });

    hle.add("sceUmdUser", "sceUmdActivate", [](Runtime &, AllegrexContext &ctx) { kernel().finish(ctx, 0u); });
    // The disc is never taken away, so letting go of it changes nothing.
    hle.add("sceUmdUser", "sceUmdDeactivate", [](Runtime &, AllegrexContext &ctx) { kernel().finish(ctx, 0u); });
    hle.add("sceUmdUser", "sceUmdGetDriveStat",
            [](Runtime &, AllegrexContext &ctx) { kernel().finish(ctx, drive_status()); });
    hle.add("sceUmdUser", "sceUmdGetErrorStat", [](Runtime &, AllegrexContext &ctx) { kernel().finish(ctx, 0u); });

    // The disc never changes here: there is one image, it is present from the
    // start and it is never ejected. A game registers a callback to hear about
    // that, so it is notified once with the state it is already in, and then
    // never again.
    hle.add("sceUmdUser", "sceUmdRegisterUMDCallBack", [](Runtime &, AllegrexContext &ctx) {
        const auto callback = static_cast<SceUID>(arg(ctx, 0));
        if (kernel().callbacks.find(callback) == kernel().callbacks.end()) {
            kernel().finish(ctx, error::kUnknownCbid);
            return;
        }
        umd_callback() = callback;
        kernel().notify_callback(callback, drive_status());
        kernel().finish(ctx, 0u);
    });
    hle.add("sceUmdUser", "sceUmdUnRegisterUMDCallBack", [](Runtime &, AllegrexContext &ctx) {
        const auto callback = static_cast<SceUID>(arg(ctx, 0));
        if (umd_callback() != callback) {
            kernel().finish(ctx, error::kUnknownCbid);
            return;
        }
        umd_callback() = 0;
        kernel().finish(ctx, 0u);
    });
    // Waiting for the drive to reach a state it is already in returns at once,
    // which is every state this host has.
    // 1 when a disc is in the drive.
    hle.add("sceUmdUser", "sceUmdCheckMedium", [](Runtime &, AllegrexContext &ctx) {
        kernel().finish(ctx, io().disc ? 1u : 0u);
    });
    const auto wait_drive = [](Runtime &, AllegrexContext &ctx) {
        kernel().finish(ctx, (drive_status() & arg(ctx, 0)) != 0u ? 0u : error::kWaitTimeout);
    };
    hle.add("sceUmdUser", "sceUmdWaitDriveStatCB", wait_drive);
    hle.add("sceUmdUser", "sceUmdWaitDriveStat", wait_drive);
    // (stat, timeout in microseconds): the same, the timeout never reached.
    hle.add("sceUmdUser", "sceUmdWaitDriveStatWithTimer", wait_drive);
}

} // namespace portablekit
