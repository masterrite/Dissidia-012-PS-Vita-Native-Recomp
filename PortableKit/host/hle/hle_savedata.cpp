// sceUtilitySavedata*: the PSP's save-data dialog, backed by PSP-layout
// folders on the host (see save_data/savedata_store.hpp).
//
// Load, save, delete, sizes and the list modes are answered from those
// folders; each game uses its own few. <prefix>_TRACE_SAVEDATA prints every
// request, which is how to find out which a game asks for.
// The modes that ask the player on a PSP (the list modes, SAVE and DELETE)
// draw the port's save-data dialog and wait for the answer; the others do
// their work at once and report QUIT after a few polls (utility_dialog.hpp).
#include "../profile.hpp"
#include "hle_common.hpp"
#include "utility_dialog.hpp"

#include "crypto_keys.hpp"
#include "save_data/param_sfo.hpp"
#include "save_data/savedata_crypto.hpp"
#include "save_data/savedata_store.hpp"
#include "save_data/save_transfer.hpp"

#if defined(__vita__)
#include "platform/vita_platform.hpp"
#include "platform/vita_settings.hpp"
#endif

#include "psprecomp/common.hpp"

#include <algorithm>
#include <atomic>
#include <unordered_set>
#include <cctype>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace portablekit {
namespace {

// SceUtilitySavedataParam, after the common dialog header.
namespace param {
constexpr std::uint32_t kMode = 0x30u;
constexpr std::uint32_t kOverwrite = 0x38u;
constexpr std::uint32_t kGameName = 0x3Cu;      // char[13]
constexpr std::uint32_t kSaveName = 0x4Cu;      // char[20]
constexpr std::uint32_t kSaveNameList = 0x60u;  // pointer to char[20] entries, "" terminated
constexpr std::uint32_t kFileName = 0x64u;      // char[13]
constexpr std::uint32_t kDataBuf = 0x74u;
constexpr std::uint32_t kDataBufSize = 0x78u;
constexpr std::uint32_t kDataSize = 0x7Cu;
constexpr std::uint32_t kTitle = 0x80u;          // char[128]
constexpr std::uint32_t kSavedataTitle = 0x100u; // char[128]
constexpr std::uint32_t kDetail = 0x180u;        // char[1024]
constexpr std::uint32_t kParentalLevel = 0x580u;
constexpr std::uint32_t kIcon0 = 0x584u;  // {buf, bufSize, size, unknown}
constexpr std::uint32_t kIcon1 = 0x594u;
constexpr std::uint32_t kPic1 = 0x5A4u;
constexpr std::uint32_t kSnd0 = 0x5B4u;
constexpr std::uint32_t kFocus = 0x5C8u;
constexpr std::uint32_t kMsFree = 0x5D0u;
constexpr std::uint32_t kMsData = 0x5D4u;
constexpr std::uint32_t kUtilityData = 0x5D8u;
constexpr std::uint32_t kKey = 0x5DCu;  // char[16], firmware 2.00 and later
constexpr std::uint32_t kSecureVersion = 0x5ECu;
// LIST: a pointer to {maxCount, resultCount, entries}. Read off a game's own
// request (the only pointer in the block past the names), not recalled.
constexpr std::uint32_t kIdList = 0x5F4u;
constexpr std::uint32_t kMinimumSizeWithKey = 0x5ECu;
} // namespace param

enum Mode : std::uint32_t {
    kAutoLoad = 0,
    kAutoSave = 1,
    kLoad = 2,
    kSave = 3,
    kListLoad = 4,
    kListSave = 5,
    kListDelete = 6,
    kDelete = 7,
    kSizes = 8,
    kAutoDelete = 9,
    kSingleDelete = 10,
    kList = 11,
    kFiles = 12,
    kMakeDataSecure = 13,
    kMakeData = 14,
    kReadDataSecure = 15,
    kReadData = 16,
    kWriteDataSecure = 17,
    kWriteData = 18,
    kEraseSecure = 19,
    kErase = 20,
    kDeleteData = 21,
    kGetSize = 22,
};

const char *mode_name(std::uint32_t mode) {
    static const char *const names[] = {"AUTOLOAD", "AUTOSAVE", "LOAD", "SAVE", "LISTLOAD", "LISTSAVE",
                                        "LISTDELETE", "DELETE", "SIZES", "AUTODELETE", "SINGLEDELETE", "LIST",
                                        "FILES", "MAKEDATASECURE", "MAKEDATA", "READDATASECURE", "READDATA",
                                        "WRITEDATASECURE", "WRITEDATA", "ERASESECURE", "ERASE", "DELETEDATA",
                                        "GETSIZE"};
    return mode < std::size(names) ? names[mode] : "UNKNOWN";
}

// Result codes written to the parameter block's result field.
namespace result {
constexpr std::uint32_t kOk = 0u;
constexpr std::uint32_t kLoadDataBroken = 0x80110306u;
constexpr std::uint32_t kLoadNoData = 0x80110307u;
constexpr std::uint32_t kLoadParam = 0x80110308u;
constexpr std::uint32_t kDeleteNoData = 0x80110347u;
constexpr std::uint32_t kSaveAccessError = 0x80110385u;
constexpr std::uint32_t kSaveParam = 0x80110388u;
constexpr std::uint32_t kSizesNoData = 0x801103C7u;
// The common header's result when the player backs out of the dialog.
constexpr std::uint32_t kCancelled = 1u;
} // namespace result

constexpr std::uint32_t kClusterSize = 0x8000u;
constexpr std::uint32_t kFreeClusters = 0x8000u;  // 1 GiB

struct SavedataState {
    std::filesystem::path memory_stick;
    DialogLifecycle dialog;
    // Loads, saves and the other requests that ask the player nothing run
    // here, as on a PSP, where the utility works while the game keeps
    // running and polls: the game's frames and its audio thread go on. The
    // dialog stays VISIBLE until it is done. The game leaves the parameter
    // block and its buffer alone until then.
    std::thread worker;
    std::atomic<bool> working{false};
};

SavedataState &state() {
    static SavedataState s;
    return s;
}

void finish_worker() {
    if (state().worker.joinable()) state().worker.join();
}

std::uint32_t poll_dialog() {
    if (state().working.load(std::memory_order_acquire) && state().dialog.status() == dialog_status::kVisible)
        return dialog_status::kVisible;
    return state().dialog.poll();
}

bool trace_savedata() {
    static const bool enabled = portablekit::env("TRACE_SAVEDATA") != nullptr;
    return enabled;
}

std::string hex_bytes(const savedata::Block &block) {
    std::string text;
    char digits[3];
    for (const std::uint8_t b : block) {
        std::snprintf(digits, sizeof digits, "%02x", b);
        text += digits;
    }
    return text;
}

// "<>" stands for "no save name": the folder is the game name alone.
std::string save_name_at(const psprecomp::GuestMemory &memory, std::uint32_t address) {
    std::string name = read_cstring(memory, address, 20u);
    return name == "<>" ? std::string{} : name;
}

std::vector<std::string> save_name_list(const psprecomp::GuestMemory &memory, std::uint32_t list) {
    std::vector<std::string> names;
    if (list == 0u) return names;
    for (std::uint32_t i = 0; i < 64u; ++i) {
        const std::uint32_t entry = list + i * 20u;
        if (memory.load8(entry) == 0u) break;
        names.push_back(save_name_at(memory, entry));
    }
    return names;
}

std::vector<std::uint8_t> read_guest(const psprecomp::GuestMemory &memory, std::uint32_t address, std::uint32_t size) {
    std::vector<std::uint8_t> bytes(size);
    for (std::uint32_t i = 0; i < size; ++i) bytes[i] = memory.load8(address + i);
    return bytes;
}

// {buf, bufSize, size, unknown}: the bytes the game supplies for an icon file.
std::vector<std::uint8_t> read_file_data(const psprecomp::GuestMemory &memory, std::uint32_t field) {
    const std::uint32_t buffer = memory.load32(field);
    const std::uint32_t size = std::min(memory.load32(field + 8u), memory.load32(field + 4u));
    if (buffer == 0u || size == 0u) return {};
    return read_guest(memory, buffer, size);
}

savedata::SaveFiles files_for(const psprecomp::GuestMemory &memory, std::uint32_t params, const std::string &save_name) {
    savedata::SaveFiles files;
    files.game_name = read_cstring(memory, params + param::kGameName, 13u);
    files.save_name = save_name;
    files.file_name = read_cstring(memory, params + param::kFileName, 13u);
    if (memory.load32(params + dialog_common::kSizeOffset) > param::kMinimumSizeWithKey) {
        savedata::Block key{};
        for (std::uint32_t i = 0; i < key.size(); ++i) key[i] = memory.load8(params + param::kKey + i);
        if (!savedata::is_zero(key)) {
            // Without the console's keys the save is kept unencrypted; the
            // game cannot tell, since it only ever sees the plain data. The
            // key is still remembered, so the save can be encrypted for a PSP
            // once keys are added.
            if (savedata_keys_available()) files.key = key;
            // The menu's Import checks saves with it.
            savedata::remember_game_key(files.game_name, key);
        }
    }
    return files;
}

void log_request(const psprecomp::GuestMemory &memory, std::uint32_t params) {
    const std::uint32_t mode = memory.load32(params + param::kMode);
    std::cerr << "[savedata] " << mode_name(mode) << " (" << mode << ")"
              << " game=\"" << read_cstring(memory, params + param::kGameName, 13u) << "\""
              << " save=\"" << read_cstring(memory, params + param::kSaveName, 20u) << "\""
              << " file=\"" << read_cstring(memory, params + param::kFileName, 13u) << "\"";
    if (trace_savedata()) {
        const std::uint32_t size = memory.load32(params + dialog_common::kSizeOffset);
        std::cerr << " size=" << psprecomp::hex32(size)
                  << " buf=" << psprecomp::hex32(memory.load32(params + param::kDataBuf))
                  << " bufSize=" << psprecomp::hex32(memory.load32(params + param::kDataBufSize))
                  << " dataSize=" << psprecomp::hex32(memory.load32(params + param::kDataSize))
                  << " overwrite=" << memory.load32(params + param::kOverwrite)
                  << " focus=" << memory.load32(params + param::kFocus)
                  << " icon0=" << memory.load32(params + param::kIcon0 + 8u)
                  << " icon1=" << memory.load32(params + param::kIcon1 + 8u)
                  << " pic1=" << memory.load32(params + param::kPic1 + 8u)
                  << " snd0=" << memory.load32(params + param::kSnd0 + 8u);
        if (size > param::kMinimumSizeWithKey) {
            savedata::Block key{};
            for (std::uint32_t i = 0; i < key.size(); ++i) key[i] = memory.load8(params + param::kKey + i);
            std::cerr << " key=" << hex_bytes(key)
                      << " secureVersion=" << memory.load32(params + param::kSecureVersion);
        }
        const auto names = save_name_list(memory, memory.load32(params + param::kSaveNameList));
        if (!names.empty()) {
            std::cerr << " list=[";
            for (std::size_t i = 0; i < names.size(); ++i) std::cerr << (i ? "," : "") << "\"" << names[i] << "\"";
            std::cerr << "]";
        }
    }
    std::cerr << "\n";
}

std::uint32_t do_load(psprecomp::GuestMemory &memory, std::uint32_t params, const std::string &save_name) {
    const auto files = files_for(memory, params, save_name);
    const std::uint32_t buffer = memory.load32(params + param::kDataBuf);
    const std::uint32_t capacity = memory.load32(params + param::kDataBufSize);
    if (files.game_name.empty() || files.file_name.empty() || buffer == 0u) return result::kLoadParam;

    const auto loaded = savedata::load_save(state().memory_stick, files);
    if (loaded.status == savedata::LoadStatus::NoData) {
        std::cerr << "[savedata] no save data in " << savedata::save_folder(state().memory_stick, files).string() << "\n";
        return result::kLoadNoData;
    }
    if (loaded.status == savedata::LoadStatus::Broken) {
        std::cerr << "[savedata] broken save in " << savedata::save_folder(state().memory_stick, files).string()
                  << ": " << loaded.reason << "\n";
        return result::kLoadDataBroken;
    }
    const auto &data = loaded.contents.data;
    const auto count = static_cast<std::uint32_t>(std::min<std::size_t>(data.size(), capacity));
    memory.copy_in(buffer, std::span<const std::uint8_t>(data.data(), count));
    memory.store32(params + param::kDataSize, count);
    if (const auto hook = savedata::loaded_hook(); hook != nullptr)
        hook(savedata::save_folder(state().memory_stick, files).filename().string(), loaded.by_console);
    write_cstring(memory, params + param::kTitle, loaded.contents.title, 128u);
    write_cstring(memory, params + param::kSavedataTitle, loaded.contents.savedata_title, 128u);
    write_cstring(memory, params + param::kDetail, loaded.contents.detail, 1024u);
    std::cerr << "[savedata] loaded " << count << " bytes from "
              << savedata::save_folder(state().memory_stick, files).string()
              << (files.key ? " (decrypted)" : "") << "\n";
    // Earlier builds padded an encrypted file with zeros to a multiple of 16
    // bytes, so a buffer the size the game saved leaves up to 15 zero bytes
    // behind. Only data that does not fit is worth saying.
    const bool padded = data.size() > capacity && data.size() - capacity < 16u && data.size() % 16u == 0u &&
                        std::all_of(data.begin() + capacity, data.end(), [](std::uint8_t b) { return b == 0u; });
    if (data.size() > capacity && !padded)
        std::cerr << "[savedata] " << files.file_name << " holds " << data.size() << " bytes; the buffer takes "
                  << capacity << "\n";
    // PPSSPP and a PSP refuse such a file, longer than the buffer the game
    // gives them, so write it again at the length the game asks for: the
    // save then moves to them without the player saving first.
    // <prefix>_NO_SAVEDATA_REPAIR leaves it as it is.
    static const bool no_repair = portablekit::env("NO_SAVEDATA_REPAIR") != nullptr;
    if (padded && files.key && !no_repair) {
        savedata::SaveContents repaired = loaded.contents;
        repaired.data.resize(capacity);
        std::string error;
        if (savedata::write_save(state().memory_stick, files, repaired, error))
            std::cerr << "[savedata] wrote " << files.file_name << " again at " << capacity
                      << " bytes, without the padding earlier builds added\n";
        else
            std::cerr << "[savedata] could not write " << files.file_name << " again: " << error << "\n";
    }
    return result::kOk;
}

std::uint32_t do_save(psprecomp::GuestMemory &memory, std::uint32_t params, const std::string &save_name) {
    const auto files = files_for(memory, params, save_name);
    const std::uint32_t buffer = memory.load32(params + param::kDataBuf);
    const std::uint32_t size = memory.load32(params + param::kDataSize);
    if (files.game_name.empty() || files.file_name.empty() || buffer == 0u) return result::kSaveParam;

    savedata::SaveContents contents;
    contents.data = read_guest(memory, buffer, size);
    contents.title = read_cstring(memory, params + param::kTitle, 128u);
    contents.savedata_title = read_cstring(memory, params + param::kSavedataTitle, 128u);
    contents.detail = read_cstring(memory, params + param::kDetail, 1024u);
    contents.parental_level = memory.load8(params + param::kParentalLevel);
    contents.icon0 = read_file_data(memory, params + param::kIcon0);
    contents.icon1 = read_file_data(memory, params + param::kIcon1);
    contents.pic1 = read_file_data(memory, params + param::kPic1);
    contents.snd0 = read_file_data(memory, params + param::kSnd0);

    std::string error;
    if (!savedata::write_save(state().memory_stick, files, contents, error)) {
        std::cerr << "[savedata] save failed: " << error << "\n";
        return result::kSaveAccessError;
    }
    std::cerr << "[savedata] saved " << size << " bytes to " << savedata::save_folder(state().memory_stick, files).string()
              << (files.key ? " (encrypted)" : "") << "\n";
    return result::kOk;
}

std::uint32_t do_delete(psprecomp::GuestMemory &memory, std::uint32_t params, const std::string &save_name) {
    const auto files = files_for(memory, params, save_name);
    if (!savedata::delete_save(state().memory_stick, files)) return result::kDeleteNoData;
    std::cerr << "[savedata] deleted " << savedata::save_folder(state().memory_stick, files).string() << "\n";
    return result::kOk;
}

void write_size_string(psprecomp::GuestMemory &memory, std::uint32_t address, std::uint64_t kilobytes) {
    const std::string text = kilobytes >= 1024u * 1024u ? std::to_string(kilobytes / (1024u * 1024u)) + " GB"
                             : kilobytes >= 1024u     ? std::to_string(kilobytes / 1024u) + " MB"
                                                      : std::to_string(kilobytes) + " KB";
    write_cstring(memory, address, text, 8u);
}

// SIZES: free space on the stick, the space an existing save takes, and the
// space the requested save would need.
std::uint32_t do_sizes(psprecomp::GuestMemory &memory, std::uint32_t params) {
    std::uint32_t outcome = result::kOk;
    if (const std::uint32_t free = memory.load32(params + param::kMsFree); free != 0u) {
        memory.store32(free, kClusterSize);
        memory.store32(free + 4u, kFreeClusters);
        const std::uint64_t free_kb = static_cast<std::uint64_t>(kClusterSize) * kFreeClusters / 1024u;
        memory.store32(free + 8u, static_cast<std::uint32_t>(free_kb));
        write_size_string(memory, free + 12u, free_kb);
    }
    if (const std::uint32_t data = memory.load32(params + param::kMsData); data != 0u) {
        savedata::SaveFiles files;
        files.game_name = read_cstring(memory, data, 13u);
        files.save_name = save_name_at(memory, data + 16u);
        const std::uint64_t bytes = savedata::save_size(state().memory_stick, files);
        const std::uint32_t info = data + 36u;
        const auto clusters = static_cast<std::uint32_t>((bytes + kClusterSize - 1u) / kClusterSize);
        memory.store32(info, clusters);
        memory.store32(info + 4u, static_cast<std::uint32_t>((bytes + 1023u) / 1024u));
        write_size_string(memory, info + 8u, (bytes + 1023u) / 1024u);
        memory.store32(info + 16u, static_cast<std::uint32_t>((bytes + 1023u) / 1024u));
        write_size_string(memory, info + 20u, (bytes + 1023u) / 1024u);
        if (bytes == 0u) outcome = result::kSizesNoData;
    }
    if (const std::uint32_t needed = memory.load32(params + param::kUtilityData); needed != 0u) {
        std::uint64_t bytes = memory.load32(params + param::kDataSize) + 16u;
        for (const std::uint32_t field : {param::kIcon0, param::kIcon1, param::kPic1, param::kSnd0})
            bytes += memory.load32(params + field + 8u);
        bytes += 0x2000u;  // PARAM.SFO and directory entries
        const auto clusters = static_cast<std::uint32_t>((bytes + kClusterSize - 1u) / kClusterSize);
        const std::uint64_t kb = static_cast<std::uint64_t>(clusters) * kClusterSize / 1024u;
        memory.store32(needed, clusters);
        memory.store32(needed + 4u, static_cast<std::uint32_t>(kb));
        write_size_string(memory, needed + 8u, kb);
        memory.store32(needed + 16u, static_cast<std::uint32_t>(kb));
        write_size_string(memory, needed + 20u, kb);
    }
    return outcome;
}

// A save name pattern as LIST takes it: '?' stands for any one character and
// '*' for any run of characters, none included. A game was traced asking for
// "NAME*" to find its saves "NAME00" to "NAME19"; with '?' alone that found
// none, and the game took its save to be gone and said it could not
// autosave. <prefix>_NO_SAVEDATA_LIST_STAR matches '?' only, as before.
bool name_matches(std::string_view pattern, std::string_view name) {
    static const bool no_star = portablekit::env("NO_SAVEDATA_LIST_STAR") != nullptr;
    if (no_star) {
        if (pattern.size() != name.size()) return false;
        for (std::size_t i = 0; i < name.size(); ++i)
            if (pattern[i] != '?' && pattern[i] != name[i]) return false;
        return true;
    }
    std::size_t p = 0, n = 0;
    std::size_t star = std::string_view::npos, resume = 0;
    while (n < name.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == name[n])) {
            ++p;
            ++n;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            resume = n;
        } else if (star != std::string_view::npos) {
            p = star + 1u;
            n = ++resume;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

// When a save was last written: its PARAM.SFO's date, which every save writes last. The folder's own date is not that: on the Vita it stays
// as it was when the folder was made. (Dissidia 012 loads the newest save at the title, and has its title voices only until the day after.)
std::filesystem::file_time_type saved_time(const std::filesystem::path &folder) {
    std::error_code error;
    const auto written = std::filesystem::last_write_time(folder / "PARAM.SFO", error);
    return error ? std::filesystem::last_write_time(folder, error) : written;
}

std::string format_time(std::filesystem::file_time_type written) {
    const auto system_time = std::chrono::system_clock::now() +
                             std::chrono::duration_cast<std::chrono::system_clock::duration>(
                                 written - std::filesystem::file_time_type::clock::now());
    const std::time_t time = std::chrono::system_clock::to_time_t(system_time);
    std::tm tm{};
    localtime_r(&time, &tm);
    char text[32];
    std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M", &tm);
    return text;
}

// LIST: which saves of this game match the save name, up to the list's
// capacity. Each entry is a folder mode word, three 16-byte date records
// (created, accessed, modified) and the 20-byte save name. Only the count has
// been seen used, by a game with no saves yet; the entry layout is the
// documented one, not traced.
std::uint32_t do_list(psprecomp::GuestMemory &memory, std::uint32_t params) {
    const std::uint32_t list = memory.load32(params + param::kIdList);
    if (list == 0u || !memory.contains(list, 12u)) return result::kLoadParam;
    const std::uint32_t capacity = memory.load32(list);
    const std::uint32_t entries = memory.load32(list + 8u);
    const std::string game_name = read_cstring(memory, params + param::kGameName, 13u);
    const std::string pattern = save_name_at(memory, params + param::kSaveName);
    std::vector<std::pair<std::string, std::filesystem::file_time_type>> found;
    std::error_code error;
    for (const auto &entry : std::filesystem::directory_iterator(savedata::savedata_root(state().memory_stick), error)) {
        // Names first: on the Vita every is_directory or last_write_time is a
        // look-up on the memory card, and the folder holds every PSP game's saves.
        const std::string folder = entry.path().filename().string();
        if (!folder.starts_with(game_name)) continue;
        const std::string save = folder.substr(game_name.size());
        if (!name_matches(pattern, save)) continue;
        if (!entry.is_directory(error)) continue;
        found.emplace_back(save, saved_time(entry.path()));
    }
    std::sort(found.begin(), found.end());
    constexpr std::uint32_t kEntrySize = 4u + 3u * 16u + 20u;
    std::uint32_t count = 0u;
    for (const auto &[save, written] : found) {
        if (count >= capacity || entries == 0u) break;
        const std::uint32_t at = entries + count * kEntrySize;
        if (!memory.contains(at, kEntrySize)) break;
        memory.store32(at, 0x11FFu);  // a folder, readable and writable
        // file_time_type's clock is not the system clock everywhere, and not
        // every standard library converts between them; offset by now.
        const auto system_time = std::chrono::system_clock::now() +
                                 std::chrono::duration_cast<std::chrono::system_clock::duration>(
                                     written - std::filesystem::file_time_type::clock::now());
        const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(system_time.time_since_epoch());
        const std::time_t time = static_cast<std::time_t>(seconds.count());
        std::tm tm{};
        localtime_r(&time, &tm);
        for (std::uint32_t record = 0; record < 3u; ++record) {
            const std::uint32_t date = at + 4u + record * 16u;
            memory.store16(date, static_cast<std::uint16_t>(tm.tm_year + 1900));
            memory.store16(date + 2u, static_cast<std::uint16_t>(tm.tm_mon + 1));
            memory.store16(date + 4u, static_cast<std::uint16_t>(tm.tm_mday));
            memory.store16(date + 6u, static_cast<std::uint16_t>(tm.tm_hour));
            memory.store16(date + 8u, static_cast<std::uint16_t>(tm.tm_min));
            memory.store16(date + 10u, static_cast<std::uint16_t>(tm.tm_sec));
            memory.store32(date + 12u, 0u);
        }
        write_cstring(memory, at + 52u, save, 20u);
        ++count;
    }
    memory.store32(list + 4u, count);
    if (!found.empty()) {
        const auto newest = std::max_element(found.begin(), found.end(),
                                             [](const auto &a, const auto &b) { return a.second < b.second; });
        std::cerr << "[savedata] newest of " << found.size() << ": " << newest->first << ", saved " << format_time(newest->second)
                  << " (now " << format_time(std::filesystem::file_time_type::clock::now()) << ")\n";
    }
    if (trace_savedata())
        std::cerr << "[savedata] LIST " << game_name << pattern << ": " << count << " of " << found.size()
                  << " matching saves\n";
    return result::kOk;
}

// The modes that ask the player on a PSP: the three list modes, where the
// player picks a slot, and saving and deleting one named save, which ask
// first. They are drawn by the interface (host/ui/save_list_dialog.hpp) and
// stay VISIBLE until the player has answered; the work is done then.
//
//   <prefix>_SAVEDATA_ANSWERS=new,cancel,DATA01,first
//       answers the next asking requests in order, without drawing them: a
//       save name, "new" (the first listed slot with no save), "first" (the
//       first listed slot with one) or "cancel". For tests and runs without a
//       window.
//   <prefix>_SAVEDATA_INSTANT=1
//       no dialog, as before, but nothing is overwritten or deleted without a
//       person: a list load takes the first save there is, a list save the
//       first empty slot, a save goes ahead only if there is no save to
//       replace, and the rest cancel.
//
// With no window and no scripted answer the request waits and says so once.
// LOAD and the automatic and data modes never ask.
enum class Asking { No, List, Single };

Asking asking_mode(std::uint32_t mode) {
    switch (mode) {
    case kListLoad:
    case kListSave:
    case kListDelete: return Asking::List;
    case kSave:
    case kDelete: return Asking::Single;
    default: return Asking::No;
    }
}


bool action_saves(std::uint32_t mode) { return mode == kListSave || mode == kSave; }

bool savedata_instant() {
    static const bool instant = [] {
        const char *text = portablekit::env("SAVEDATA_INSTANT");
        return text != nullptr && *text != '\0' && *text != '0';
    }();
    return instant;
}

std::vector<std::string> &savedata_answers() {
    static std::vector<std::string> answers = [] {
        std::vector<std::string> list;
        const char *text = portablekit::env("SAVEDATA_ANSWERS");
        if (text == nullptr) return list;
        std::string item;
        for (const char c : std::string(text) + ",") {
            if (c != ',' && c != ';' && c != ' ') {
                item.push_back(c);
                continue;
            }
            if (!item.empty()) list.push_back(item);
            item.clear();
        }
        std::reverse(list.begin(), list.end());
        return list;
    }();
    return answers;
}

struct Slot {
    std::string name;
    bool exists{};
    std::string title;
    std::string detail;
    std::string modified;
    std::vector<std::uint8_t> icon;  // ICON0.PNG (the desktop's list)
    std::string icon_path;           // ICON0.PNG's file (the Vita's list reads it when the row is shown)
};

// A small file whole, in one read (the byte-by-byte stream iterators this used
// were slow on the memory card, with many saves to a list).
std::vector<std::uint8_t> read_small_file(const std::filesystem::path &path) {
    std::vector<std::uint8_t> bytes;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return bytes;
    const std::streamoff size = in.tellg();
    if (size <= 0 || size > (16 << 20)) return bytes;
    bytes.resize(static_cast<std::size_t>(size));
    in.seekg(0);
    in.read(reinterpret_cast<char *>(bytes.data()), size);
    if (!in) bytes.clear();
    return bytes;
}

// The slots the request offers: the listed names for a list mode, else the
// one save name; each with what its PARAM.SFO says when it holds a save.
// Runs on the game's thread inside sceUtilitySavedataInitStart, so it reads
// as little as it can: which folders exist comes from one listing of the save
// directory (not a look-up for each of the names the game offers, which a
// replay list has many of), each save's PARAM.SFO in one read, and on the
// Vita the pictures not at all (the list reads a picture when its row is
// shown). That's two calls to the card per save instead of four; it once took over 6 s for 21 saves while
// the card was busy with disc reads. The log line gives the time spent in each kind of call.
std::vector<Slot> request_slots(const psprecomp::GuestMemory &memory, std::uint32_t params, Asking asking) {
    const auto started = std::chrono::steady_clock::now();
    std::vector<std::string> names;
    if (asking == Asking::List) names = save_name_list(memory, memory.load32(params + param::kSaveNameList));
    if (names.empty()) names.push_back(save_name_at(memory, params + param::kSaveName));
    std::vector<Slot> slots;
    // Folder names in the save directory, lower case (the memory card's file
    // system ignores case; a folder a PSP wrote may differ in it).
    std::optional<std::unordered_set<std::string>> present;
    const auto lower = [](std::string text) {
        for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text;
    };
    using Clock = std::chrono::steady_clock;
    double listing_ms = 0.0, sfo_ms = 0.0, date_ms = 0.0;
    const auto since = [](Clock::time_point from) {
        return std::chrono::duration<double, std::milli>(Clock::now() - from).count();
    };
    for (const std::string &name : names) {
        Slot slot;
        slot.name = name;
        const auto files = files_for(memory, params, name);
        const auto folder = savedata::save_folder(state().memory_stick, files);
        if (!present) {
            const auto at = Clock::now();
            present.emplace();
            std::error_code error;
            for (std::filesystem::directory_iterator it(folder.parent_path(), error), end; !error && it != end;
                 it.increment(error))
                present->insert(lower(it->path().filename().string()));
            listing_ms += since(at);
        }
        // A save is a listed folder whose PARAM.SFO reads back: the same as savedata::save_exists (a directory
        // with a PARAM.SFO in it), minus its two look-ups.
        std::vector<std::uint8_t> sfo_bytes;
        if (present->contains(lower(folder.filename().string()))) {
            const auto at = Clock::now();
            sfo_bytes = read_small_file(folder / "PARAM.SFO");
            sfo_ms += since(at);
        }
        slot.exists = !sfo_bytes.empty();
        if (slot.exists) {
            const auto at = Clock::now();
            slot.modified = format_time(saved_time(folder));
            date_ms += since(at);
            if (const auto sfo = savedata::ParamSfo::parse(sfo_bytes)) {
                slot.title = sfo->string("SAVEDATA_TITLE").value_or("");
                slot.detail = sfo->string("SAVEDATA_DETAIL").value_or("");
            }
#if defined(__vita__) && !defined(PORTABLEKIT_HAS_RENDERER)
            slot.icon_path = (folder / "ICON0.PNG").string();
#else
            slot.icon = read_small_file(folder / "ICON0.PNG");
#endif
        }
        slots.push_back(std::move(slot));
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    if (names.size() > 1u || ms > 20.0) {
        std::size_t found = 0u;
        for (const Slot &slot : slots) found += slot.exists ? 1u : 0u;
        std::cerr << "[savedata] list of " << names.size() << " names (" << found << " saves) read in " << ms
                  << " ms (the folder's listing " << listing_ms << " ms, PARAM.SFO reads " << sfo_ms << " ms, dates "
                  << date_ms << " ms)\n";
    }
    return slots;
}

// The slot the request focuses first (the focus field), in list order.
std::size_t focused_slot(const std::vector<Slot> &slots, std::uint32_t focus) {
    // 1 first, 2 last, 3 latest, 4 oldest; anything else the first.
    if (focus == 2u && !slots.empty()) return slots.size() - 1u;
    if (focus == 3u || focus == 4u) {
        std::optional<std::size_t> best;
        for (std::size_t i = 0; i < slots.size(); ++i) {
            if (!slots[i].exists) continue;
            if (!best || (focus == 3u ? slots[i].modified >= slots[*best].modified
                                      : slots[i].modified < slots[*best].modified))
                best = i;
        }
        if (best) return *best;
    }
    return 0u;
}

std::optional<std::string> scripted_choice(const std::vector<Slot> &slots, const std::string &answer,
                                           std::uint32_t mode) {
    if (answer == "cancel") return std::nullopt;
    for (const Slot &slot : slots) {
        if (answer == "new" && !slot.exists) return slot.name;
        if (answer == "first" && slot.exists) return slot.name;
        if (answer == slot.name && (slot.exists || action_saves(mode))) return slot.name;
    }
    std::cerr << "[savedata] SAVEDATA_ANSWERS: \"" << answer << "\" names no slot this request can use; cancelling\n";
    return std::nullopt;
}

std::optional<std::string> instant_choice(const std::vector<Slot> &slots, std::uint32_t mode) {
    for (const Slot &slot : slots) {
        if (mode == kListLoad && slot.exists) return slot.name;
        if ((mode == kListSave || mode == kSave) && !slot.exists) return slot.name;
    }
    return std::nullopt;
}

struct AskingState {
    bool active{};
    std::uint32_t params{};
    std::uint32_t mode{};
    std::uint32_t status{dialog_status::kNone};
    // Set once answered: the save name chosen, or nullopt for a cancel.
    std::optional<std::optional<std::string>> choice;
    unsigned serial{};
};

AskingState &asking_state() {
    static AskingState value;
    return value;
}

// The slots of a request that asks the player, read alongside the game. On a PSP
// sceUtilitySavedataInitStart returns at once and the game polls while the utility works. Read on the game's
// thread, the replay list held every game thread (audio included) for 376 ms and the music ran dry. The
// dialog is shown (or answered) at the first status poll after the read finishes, on the game's thread.
struct SlotLoad {
    std::thread worker;
    std::atomic<bool> ready{false};
    std::vector<Slot> slots;
    bool pending = false;   // read started, its list not yet shown
};
SlotLoad &slot_load() {
    static SlotLoad value;
    return value;
}
void finish_slot_load() {
    if (slot_load().worker.joinable()) slot_load().worker.join();
}

void set_choice(std::optional<std::string> choice, const char *by) {
    AskingState &a = asking_state();
    std::cerr << "[savedata] " << mode_name(a.mode) << " -> " << (choice ? "\"" + *choice + "\"" : "cancel") << " ("
              << by << ")" << std::endl;
    a.choice = std::move(choice);
}

#if defined(__vita__)
// The save names of the list on the Vita's screen, in row order.
std::vector<std::string> &vita_list_names() {
    static std::vector<std::string> names;
    return names;
}

// The setting that remembers the save chosen last in a list, one for each
// kind of list (by its file: DISSIDIA.BIN, QUEST.BIN, REPLAY.BIN), so the
// game's save list keeps its own place when a quest or a replay is saved.
// The key of the list now open, set by start_asking.
std::string &vita_list_setting() {
    static std::string key;
    return key;
}
std::string last_choice_key(const std::string &file_name) {
    std::string key = "savedata.last";
    if (file_name.empty()) return key;
    key += '.';
    for (const char c : file_name) key += (std::isalnum(static_cast<unsigned char>(c)) ? c : '_');
    return key;
}
#endif

// Starts an asking request: where the answer comes from.
void present_asking(psprecomp::GuestMemory &memory, const std::vector<Slot> &slots);

void start_asking(psprecomp::GuestMemory &memory, std::uint32_t params, std::uint32_t mode, Asking asking) {
    AskingState &a = asking_state();
    a = AskingState{true, params, mode, dialog_status::kInit, std::nullopt, a.serial + 1u};
    finish_slot_load();
    SlotLoad &l = slot_load();
    l.ready.store(false, std::memory_order_relaxed);
    l.slots.clear();
    l.pending = true;
    const auto read = [&memory, params, asking] {
        std::vector<Slot> slots;
        try {
            slots = request_slots(memory, params, asking);
        } catch (const std::exception &e) {   // (no HLE dispatcher above a worker to catch it)
            std::cerr << "[savedata] reading the save list failed: " << e.what() << "\n";
        }
        slot_load().slots = std::move(slots);
        slot_load().ready.store(true, std::memory_order_release);
    };
    static const bool in_place = portablekit::env("SAVEDATA_ON_GAME_THREAD") != nullptr;
    if (in_place) read();
    else l.worker = std::thread(read);
}

// The read slots shown to the player (or answered): what start_asking did after reading them.
void present_asking(psprecomp::GuestMemory &memory, const std::vector<Slot> &slots) {
    const AskingState &a = asking_state();
    const std::uint32_t params = a.params, mode = a.mode;
    (void)params;
    if (savedata_instant()) {
        set_choice(instant_choice(slots, mode), "SAVEDATA_INSTANT");
        return;
    }
    if (auto &script = savedata_answers(); !script.empty()) {
        const std::string answer = script.back();
        script.pop_back();
        set_choice(scripted_choice(slots, answer, mode), "SAVEDATA_ANSWERS");
        return;
    }
#if defined(__vita__)
    {
        std::vector<vita::ListRow> rows;
        vita_list_names().clear();
        for (const Slot &slot : slots) {
            vita_list_names().push_back(slot.name);
            vita::ListRow row;
            row.title = slot.exists ? (slot.title.empty() ? slot.name : slot.title) : "(empty) " + slot.name;
            row.detail = slot.exists ? slot.modified + "  " + slot.detail : "";
            for (char &c : row.detail)
                if (c == '\n' || c == '\r') c = ' ';
            row.selectable = slot.exists || action_saves(mode);
            if (slot.exists) {
                row.icon_png = slot.icon;
                row.icon_path = slot.icon_path;
                row.lines.push_back(slot.modified);
                for (std::size_t at = 0; at <= slot.detail.size();) {
                    std::size_t end = slot.detail.find('\n', at);
                    if (end == std::string::npos) end = slot.detail.size();
                    std::string line = slot.detail.substr(at, end - at);
                    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
                    if (!line.empty()) row.lines.push_back(std::move(line));
                    at = end + 1u;
                }
            } else {
                row.title = "New save";
                row.lines.push_back(slot.name);
            }
            rows.push_back(std::move(row));
        }
        const char *title = mode == kListLoad ? "Load" : action_saves(mode) ? "Save" : "Delete";
        // The cursor starts on the save chosen last time (kept in
        // vita_settings.ini), where the game would put it otherwise.
        int cursor = static_cast<int>(focused_slot(slots, memory.load32(params + param::kFocus)));
        vita_list_setting() = last_choice_key(read_cstring(memory, params + param::kFileName, 13u));
        // (The one setting all lists shared before is still read for the
        // game's own saves, so its place carries over.)
        std::string last = vita::settings::text(vita_list_setting());
        if (last.empty() && vita_list_setting() == last_choice_key("DISSIDIA.BIN")) last = vita::settings::text("savedata.last");
        if (!last.empty()) {
            for (std::size_t i = 0; i < slots.size(); ++i)
                if (slots[i].name == last && rows[i].selectable) cursor = static_cast<int>(i);
        }
        vita::open_list(title, std::move(rows), cursor);
        return;
    }
#endif
    log_once("savedata-waiting",
             "[savedata] no window to draw the save-data dialog in and no answer scripted; the game waits "
             "(<prefix>_SAVEDATA_ANSWERS answers save-data dialogs in order)");
}

// The player's choice carried out, as the PSP does once the dialog closes.
std::uint32_t finish_asking(psprecomp::GuestMemory &memory) {
    const AskingState &a = asking_state();
    const std::optional<std::string> &choice = *a.choice;
    if (!choice) return result::kCancelled;
    write_cstring(memory, a.params + param::kSaveName, *choice, 20u);
    switch (a.mode) {
    case kListLoad: return do_load(memory, a.params, *choice);
    case kListSave:
    case kSave: return do_save(memory, a.params, *choice);
    default: return do_delete(memory, a.params, *choice);
    }
}

std::uint32_t asking_poll(psprecomp::GuestMemory &memory) {
    AskingState &a = asking_state();
    if (SlotLoad &l = slot_load(); l.pending && l.ready.load(std::memory_order_acquire)) {
        finish_slot_load();
        l.pending = false;
        present_asking(memory, l.slots);
    }
    const std::uint32_t reported = a.status;
    switch (a.status) {
    case dialog_status::kInit: a.status = dialog_status::kVisible; break;
    case dialog_status::kVisible:
#if defined(__vita__)
        if (!a.choice) {
            if (const int answer = vita::take_dialog_answer(); answer != -1) {
                const auto &names = vita_list_names();
                if (answer >= 0 && static_cast<std::size_t>(answer) < names.size() &&
                    vita::settings::text(vita_list_setting()) != names[static_cast<std::size_t>(answer)])
                    vita::settings::set_text(vita_list_setting(), names[static_cast<std::size_t>(answer)]);
                set_choice(answer >= 0 && static_cast<std::size_t>(answer) < names.size()
                               ? std::optional<std::string>(names[static_cast<std::size_t>(answer)])
                               : std::nullopt,
                           "player");
            }
        }
#endif
        if (a.choice) {
            const std::uint32_t outcome = finish_asking(memory);
            memory.store32(a.params + dialog_common::kResultOffset, outcome);
            if (outcome != result::kOk || trace_savedata())
                std::cerr << "[savedata] result " << psprecomp::hex32(outcome) << "\n";
            a.status = dialog_status::kQuit;
        }
        break;
    case dialog_status::kFinished:
        a.status = dialog_status::kNone;
        a.active = false;
        break;
    default: break;
    }
    return reported;
}

void close_asking_ui() {
    finish_slot_load();
    slot_load().pending = false;
#if defined(__vita__)
    vita::close_dialog();
#endif
}

std::uint32_t run_request(psprecomp::GuestMemory &memory, std::uint32_t params) {
    const std::uint32_t mode = memory.load32(params + param::kMode);
    const std::string save_name = save_name_at(memory, params + param::kSaveName);
    switch (mode) {
    case kAutoLoad:
    case kLoad:
        return do_load(memory, params, save_name);
    case kAutoSave:
    case kSave:
        return do_save(memory, params, save_name);
    // The list modes, SAVE and DELETE ask the player first (start_asking).
    case kDelete:
    case kAutoDelete:
    case kSingleDelete:
        return do_delete(memory, params, save_name);
    case kSizes:
    // GETSIZE asks the same question as SIZES and is answered from the same
    // three blocks of the parameter: what the card has free, what the save
    // already on it takes, and what this one would need. What the two modes
    // do differently on a PSP is not established here; what is established
    // is that a game asks GETSIZE while checking the memory stick, and that
    // answering it with a parameter error puts an error dialog on the screen
    // and stops the game there.
    case kGetSize:
        return do_sizes(memory, params);
    case kList:
        return do_list(memory, params);
    default:
        // Not used by this game. Report a parameter error so the guest takes
        // its failure path instead of reading results that were never written.
        std::cerr << "[savedata] mode " << mode << " (" << mode_name(mode) << ") is not implemented\n";
        if (trace_savedata()) {
            // What the game put in the block past the names, so a mode can be
            // implemented from what a game sends rather than from memory.
            const std::uint32_t size = memory.load32(params);
            for (std::uint32_t offset = 0x580u; offset + 4u <= std::min<std::uint32_t>(size, 0x800u); offset += 4u)
                if (const std::uint32_t word = memory.load32(params + offset); word != 0u) {
                    std::cerr << "[savedata]   +" << psprecomp::hex32(offset) << " = " << psprecomp::hex32(word);
                    // A pointer into RAM: what it points at, too.
                    if (memory.contains(word, 16u))
                        for (std::uint32_t i = 0; i < 4u; ++i)
                            std::cerr << (i == 0u ? " -> " : " ") << psprecomp::hex32(memory.load32(word + i * 4u));
                    std::cerr << "\n";
                }
        }
        return result::kLoadParam;
    }
}

} // namespace

bool savedata_active() {
    return state().dialog.active() || state().worker.joinable() || asking_state().active || asking_state().status != dialog_status::kNone;
}

void register_savedata(HleRegistrar &hle, const std::filesystem::path &memory_stick) {
    state().memory_stick = memory_stick;
    savedata::set_memory_stick(memory_stick);

    hle.add("sceUtility", "sceUtilitySavedataInitStart", [](Runtime &rt, AllegrexContext &ctx) {
        auto &memory = rt.memory();
        const std::uint32_t params = arg(ctx, 0);
        // A new request while one is still active replaces it rather than
        // failing: the earlier request's work is already done.
        if (state().dialog.active())
            std::cerr << "[savedata] InitStart while a dialog is active (status " << state().dialog.status() << ")\n";
        log_request(memory, params);
        const std::uint32_t mode = memory.load32(params + param::kMode);
        if (const Asking asking = asking_mode(mode); asking != Asking::No) {
            close_asking_ui();
            memory.store32(params + dialog_common::kResultOffset, 0u);
            start_asking(memory, params, mode, asking);
            kernel().finish(ctx, 0u);
            return;
        }
        asking_state().active = false;
        finish_slot_load();
        slot_load().pending = false;
        finish_worker();
        static const bool in_place = portablekit::env("SAVEDATA_ON_GAME_THREAD") != nullptr;
        const auto work = [&memory, params, mode] {
            // On the worker an exception has no HLE dispatcher above it to
            // catch it: it would end the program (std::terminate). A failed
            // request is reported to the game as one instead. (A range-for
            // over a std::filesystem::directory_iterator can still throw from
            // operator++ even when the iterator was made with an error_code.)
            std::uint32_t outcome;
            try {
                outcome = run_request(memory, params);
            } catch (const std::exception &e) {
                std::cerr << "[savedata] " << mode_name(mode) << " failed: " << e.what() << "\n";
                outcome = mode == kAutoSave || mode == kSave || mode == kMakeData || mode == kMakeDataSecure ||
                                  mode == kWriteData || mode == kWriteDataSecure
                              ? result::kSaveAccessError
                              : result::kLoadDataBroken;
            }
            memory.store32(params + dialog_common::kResultOffset, outcome);
            if (outcome != result::kOk || trace_savedata())
                std::cerr << "[savedata] result " << psprecomp::hex32(outcome) << "\n";
            state().working.store(false, std::memory_order_release);
        };
        state().dialog.start();
        state().working.store(true, std::memory_order_release);
        if (in_place) work();
        else state().worker = std::thread(work);
        kernel().finish(ctx, 0u);
    });

    hle.add("sceUtility", "sceUtilitySavedataUpdate", [](Runtime &rt, AllegrexContext &ctx) {
        if (asking_state().active) (void)asking_poll(rt.memory());
        else (void)poll_dialog();
        kernel().finish(ctx, 0u);
    });

    hle.add("sceUtility", "sceUtilitySavedataGetStatus", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint32_t status = asking_state().active ? asking_poll(rt.memory()) : poll_dialog();
        if (trace_savedata()) std::cerr << "[savedata] status " << status << "\n";
        kernel().finish(ctx, status);
    });

    hle.add("sceUtility", "sceUtilitySavedataShutdownStart", [](Runtime &, AllegrexContext &ctx) {
        if (AskingState &a = asking_state(); a.active) {
            if (a.status == dialog_status::kNone) {
                kernel().finish(ctx, kErrorUtilityInvalidStatus);
                return;
            }
            if (a.status != dialog_status::kQuit)
                std::cerr << "[savedata] ShutdownStart before the player answered\n";
            close_asking_ui();
            a.status = dialog_status::kFinished;
            kernel().finish(ctx, 0u);
            return;
        }
        finish_worker();
        if (!state().dialog.active()) {
            kernel().finish(ctx, kErrorUtilityInvalidStatus);
            return;
        }
        if (!state().dialog.shutdown())
            std::cerr << "[savedata] ShutdownStart before the dialog finished\n";
        kernel().finish(ctx, 0u);
    });
}

} // namespace portablekit
