// Run-time overlay support. The game copies overlay code into fixed slots, so
// the corpus for an overlay can only be installed once its bytes are in guest
// memory. Each recompiled overlay is a shared library next to the executable,
// identified by the size and hash of the dump it was generated from; on a
// dispatch miss inside a slot the matching corpus replaces whatever was
// registered there before.
#include "profile.hpp"
#include "overlays.hpp"

#include "app_paths.hpp"
#include "hle/hle_common.hpp"
#include "overlay_module.hpp"
#include "psprecomp/common.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <dlfcn.h>

namespace portablekit {

void revalidate_overlays(Runtime &runtime);

namespace {

struct OverlayCorpus {
    std::string name;
    std::uint32_t base{};
    std::uint32_t size{};
    std::uint32_t code_size{};
    std::uint64_t hash{};
    decltype(&portablekit_register_overlay) install{};
};

std::atomic<std::uint32_t> g_overlay_generation{0u};  // (test 133: overlay_generation)

std::vector<OverlayCorpus> &overlay_corpora() {
    static std::vector<OverlayCorpus> corpora;
    return corpora;
}

std::uint64_t fnv1a64(const std::uint8_t *data, std::size_t size) {
    std::uint64_t hash = 0xCBF29CE484222325ull;
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= data[i];
        hash *= 0x100000001B3ull;
    }
    return hash;
}

std::uint64_t fnv1a64(const std::vector<std::uint8_t> &data) { return fnv1a64(data.data(), data.size()); }

std::vector<std::uint8_t> read_guest(const psprecomp::GuestMemory &memory, std::uint32_t address,
                                     std::uint32_t size) {
    std::vector<std::uint8_t> data(size);
    for (std::uint32_t i = 0; i < size; ++i) data[i] = memory.load8(address + i);
    return data;
}

// Fields of the 64-byte overlay header the host needs. The rest is the image
// id, its load address, the bss size and two end-of-image addresses.
struct OverlayHeader {
    std::uint32_t image_size{};
    std::string name;
};

std::optional<OverlayHeader> read_overlay_header(const psprecomp::GuestMemory &memory, std::uint32_t base) {
    const std::vector<std::uint8_t> head = read_guest(memory, base, kOverlayHeaderBytes);
    if (head[0] != 'M' || head[1] != 'W' || head[2] != 'o' || head[3] != '3') return std::nullopt;
    const auto word = [&head](std::size_t offset) {
        return static_cast<std::uint32_t>(head[offset]) | static_cast<std::uint32_t>(head[offset + 1u]) << 8u |
               static_cast<std::uint32_t>(head[offset + 2u]) << 16u |
               static_cast<std::uint32_t>(head[offset + 3u]) << 24u;
    };
    if (word(8u) != base) return std::nullopt;
    OverlayHeader header;
    header.image_size = kOverlayHeaderBytes + word(12u) + word(16u);
    const auto *text = reinterpret_cast<const char *>(head.data()) + 32;
    header.name.assign(text, std::find(text, text + 32, '\0'));
    return header;
}

// The game writes into an overlay's data section while it runs, so the loaded
// image only stays comparable to the one the corpus was built from over its
// header and the code that follows it.
std::uint64_t identity_hash(const psprecomp::GuestMemory &memory, const OverlayCorpus &corpus) {
    if (const std::uint8_t *image = memory.raw_pointer(corpus.base, kOverlayHeaderBytes + corpus.code_size);
        image != nullptr)
        return fnv1a64(image, kOverlayHeaderBytes + corpus.code_size);
    return fnv1a64(read_guest(memory, corpus.base, kOverlayHeaderBytes + corpus.code_size));
}

// Headers whose image has already been hashed in full, and the corpus it
// matched: the game swaps the same few images back and forth, and a full hash
// of one costs tens of milliseconds on a handheld.
std::unordered_map<std::uint64_t, std::uint64_t> &verified_headers() {
    static std::unordered_map<std::uint64_t, std::uint64_t> map;
    return map;
}

bool image_matches(const psprecomp::GuestMemory &memory, const OverlayCorpus &corpus, std::uint64_t head);

// Hashing a megabyte of guest code is far too expensive to repeat every frame.
// A different image in the slot always differs in its 64-byte header, which
// carries the image id, its load address, its section sizes and its name, so
// the header decides whether the full comparison is worth doing at all.
std::uint64_t header_hash(const psprecomp::GuestMemory &memory, std::uint32_t base) {
    if (const std::uint8_t *head = memory.raw_pointer(base, kOverlayHeaderBytes); head != nullptr)
        return fnv1a64(head, kOverlayHeaderBytes);
    return fnv1a64(read_guest(memory, base, kOverlayHeaderBytes));
}

bool image_matches(const psprecomp::GuestMemory &memory, const OverlayCorpus &corpus, std::uint64_t head) {
    if (const auto known = verified_headers().find(head); known != verified_headers().end())
        return known->second == corpus.hash;
    if (identity_hash(memory, corpus) != corpus.hash) return false;
    verified_headers()[head] = corpus.hash;
    return true;
}

// Slot containing `address`, or {0, 0}.
std::pair<std::uint32_t, std::uint32_t> slot_of(std::uint32_t address) {
    const std::span<const std::uint32_t> slots = active_overlay_slots();
    for (std::size_t i = 0; i + 1u < slots.size(); ++i) {
        if (address >= slots[i] && address < slots[i + 1u])
            return {slots[i], slots[i + 1u]};
    }
    return {0u, 0u};
}

// Where the code at `address` is swapped as a whole: the overlay slot holding
// it, or else the range of a corpus whose base lies in no slot. Such a corpus
// is a module the game loads at the same fixed address on every run, outside
// the overlay window (a disc PRX in the first block of the user partition, for
// example), recompiled as an overlay library: it installs on the first miss
// inside it and is identified by its hash like any overlay. {0, 0} for
// neither.
std::pair<std::uint32_t, std::uint32_t> code_range_of(std::uint32_t address) {
    if (const auto slot = slot_of(address); slot.first != 0u) return slot;
    for (const OverlayCorpus &corpus : overlay_corpora()) {
        if (address >= corpus.base && address - corpus.base < corpus.size && slot_of(corpus.base).first == 0u)
            return {corpus.base, corpus.base + corpus.size};
    }
    return {0u, 0u};
}

std::map<std::uint32_t, std::uint64_t> &installed_overlays() {
    static std::map<std::uint32_t, std::uint64_t> installed;
    return installed;
}

// The header hash each installed slot had when it was last verified.
std::map<std::uint32_t, std::uint64_t> &installed_headers() {
    static std::map<std::uint32_t, std::uint64_t> headers;
    return headers;
}

// Slots holding an image no corpus matches, such as an overlay a mod has
// patched, by the header hash of that image. The image runs interpreted, and
// every call into it used to search the slot's corpora again, hashing each
// candidate's code: a patched demo_task.ovl took the game menu from 100% to
// 10% speed. Forgotten when the game loads code again.
std::map<std::uint32_t, std::uint64_t> &unmatched_slots() {
    static std::map<std::uint32_t, std::uint64_t> unmatched;
    return unmatched;
}

std::filesystem::path overlay_directory() {
    if (const char *dir = portablekit::env("OVERLAY_DIR"); dir != nullptr && *dir != '\0') return dir;
    const std::filesystem::path directory = bundled_overlay_directory();
    if (directory.empty()) return "overlays";
    return directory;
}

bool is_overlay_library(const std::filesystem::path &path) {
    const std::filesystem::path extension = path.extension();
    return extension == ".so" || extension == ".dylib" || extension == ".dll";
}

// The library stays mapped for the rest of the process: its code can be reached
// through a dispatch table long after another corpus has taken over the slot,
// and unregistering only removes the entries the runtime knows about.
void *load_library(const std::filesystem::path &path) {
    return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
}

void *library_symbol(void *handle, const char *name) {
    return dlsym(handle, name);
}

std::string library_error() {
    const char *message = dlerror();
    return message != nullptr ? message : "unknown error";
}

void load_overlay_library(const std::filesystem::path &path) {
    void *handle = load_library(path);
    if (handle == nullptr) {
        std::cerr << "[overlay] cannot load " << path.filename().string() << ": " << library_error() << "\n";
        return;
    }
    auto info_of = reinterpret_cast<decltype(&portablekit_overlay_info)>(
        library_symbol(handle, "portablekit_overlay_info"));
    auto install = reinterpret_cast<decltype(&portablekit_register_overlay)>(
        library_symbol(handle, "portablekit_register_overlay"));
    // A library built before its port moved onto the framework names the same
    // two functions after the port. Nothing else about it differs.
    if ((info_of == nullptr || install == nullptr) && game().legacy_overlay_symbol_prefix != nullptr) {
        const std::string prefix = game().legacy_overlay_symbol_prefix;
        info_of = reinterpret_cast<decltype(&portablekit_overlay_info)>(
            library_symbol(handle, (prefix + "_overlay_info").c_str()));
        install = reinterpret_cast<decltype(&portablekit_register_overlay)>(
            library_symbol(handle, (prefix + "_register_overlay").c_str()));
    }
    if (info_of == nullptr || install == nullptr) {
        std::cerr << "[overlay] " << path.filename().string() << " is not an overlay library\n";
        return;
    }
    const OverlayModuleInfo *info = info_of();
    if (info == nullptr || info->abi_version != kOverlayAbiVersion) {
        std::cerr << "[overlay] " << path.filename().string() << " was built for a different host\n";
        return;
    }
    overlay_corpora().push_back(
        OverlayCorpus{info->name, info->base, info->size, info->code_size, info->hash, install});
}

void load_overlay_libraries() {
#if defined(PORTABLEKIT_STATIC_OVERLAYS)
    for (const StaticOverlay *entry = kStaticOverlays; entry->install != nullptr; ++entry) {
        const OverlayModuleInfo &info = entry->info;
        overlay_corpora().push_back(OverlayCorpus{info.name, info.base, info.size, info.code_size, info.hash, entry->install});
    }
    std::cout << "Overlay corpora: " << overlay_corpora().size() << " linked in\n";
    return;
#endif
    const std::filesystem::path directory = overlay_directory();
    std::error_code ec;
    std::filesystem::directory_iterator entries(directory, ec);
    if (ec) {
        std::cerr << "[overlay] no overlay libraries in " << directory.string() << "\n";
        return;
    }
    std::vector<std::filesystem::path> paths;
    for (const std::filesystem::directory_entry &entry : entries) {
        if (entry.is_regular_file() && is_overlay_library(entry.path())) paths.push_back(entry.path());
    }
    std::sort(paths.begin(), paths.end());
    for (const std::filesystem::path &path : paths) load_overlay_library(path);
    std::cout << "Overlay corpora: " << overlay_corpora().size() << " from " << directory.string() << "\n";
}

// Writes the loaded image next to the other dumps so the corpus can be built.
void dump_slot(const psprecomp::GuestMemory &memory, std::uint32_t slot_start, std::uint32_t slot_end) {
    const char *directory = portablekit::env("DUMP_OVERLAYS");
    if (directory == nullptr) {
        log_once("overlay-dump-hint",
                 "[overlay] set <prefix>_DUMP_OVERLAYS=<dir> to dump the loaded overlay for recompilation");
        return;
    }
    std::vector<std::uint8_t> image;
    if (const std::optional<OverlayHeader> header = read_overlay_header(memory, slot_start);
        header.has_value() && header->image_size != 0u) {
        image = read_guest(memory, slot_start, header->image_size);
    } else {
        // Not a recognisable image: fall back to the whole slot without its
        // trailing padding.
        image = read_guest(memory, slot_start, slot_end - slot_start);
        while (!image.empty() && image.back() == 0u) image.pop_back();
    }
    if (image.empty()) {
        std::cerr << "[overlay] slot " << psprecomp::hex32(slot_start) << " is empty\n";
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    const std::filesystem::path path =
        std::filesystem::path(directory) / ("overlay_" + psprecomp::hex32(slot_start).substr(2) + ".bin");
    std::ofstream out(path, std::ios::binary);
    if (!out) throw psprecomp::Error("Cannot write overlay dump: " + path.string());
    out.write(reinterpret_cast<const char *>(image.data()), static_cast<std::streamsize>(image.size()));
    std::cout << "[overlay] dumped " << image.size() / 1024u << " KiB to " << path.string() << "\n"
              << "[overlay] recompile it with: tools/add_overlay.py <build_dir> "
              << path.string() << " " << psprecomp::hex32(slot_start) << "\n";
}

// An overlay swapped out keeps its registrations (Runtime::park_functions),
// and comes back with them when it is loaded again, instead of dropping and
// registering a few hundred thousand entries at every swap.
// <prefix>_NO_OVERLAY_PARKING drops and registers them, as before.
bool overlay_parking() {
    static const bool on = portablekit::env("NO_OVERLAY_PARKING") == nullptr;
    return on;
}

// The other overlays of a window, prepared at its first install: their
// registrations recorded (Runtime::capture_registrations) and kept as parked
// ones (Runtime::adopt_parked), so that their own first install is a restore
// too. Test 107's log: the battle overlay's first install took 486 ms on the
// way into story mode, a restore of its parked registrations 34 ms. Done once
// per overlay, at the first install in its window (the menu's, at boot).
// <prefix>_NO_OVERLAY_PREPARE leaves them to their first install, as before.
bool overlay_prepare() {
    static const bool on = portablekit::env("NO_OVERLAY_PREPARE") == nullptr;
    return on;
}

std::unordered_set<std::uint64_t> &prepared_overlays() {
    static std::unordered_set<std::uint64_t> prepared;
    return prepared;
}

void prepare_window(Runtime &runtime, std::uint32_t slot_start, std::uint64_t installed_hash) {
    for (const OverlayCorpus &other : overlay_corpora()) {
        if (other.base != slot_start || other.hash == installed_hash) continue;
        if (!prepared_overlays().insert(other.hash).second) continue;
        const auto started = std::chrono::steady_clock::now();
        std::vector<Runtime::CapturedRegistration> captured;
        captured.reserve(other.size / 16u);
        Runtime::capture_registrations(&captured);
        try {
            other.install(runtime);
            g_overlay_generation.fetch_add(1u, std::memory_order_relaxed);
        } catch (...) {
            Runtime::capture_registrations(nullptr);
            throw;
        }
        Runtime::capture_registrations(nullptr);
        const bool kept = runtime.adopt_parked(other.hash, slot_start, slot_start + other.size, captured);
        std::cout << "[overlay] " << other.name << " prepared: " << captured.size() << " registrations "
                  << (kept ? "kept as parked ones, its first install a restore" : "not kept (installed at first use)")
                  << ", in " << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count()
                  << " ms\n";
    }
}

OverlayInstalledHook g_overlay_installed_hook = nullptr;  // (set_overlay_installed_hook)

bool install_overlay_for(Runtime &runtime, std::uint32_t pc) {
    const auto [slot_start, slot_end] = code_range_of(pc);
    if (slot_start == 0u) return false;
    if (const auto unmatched = unmatched_slots().find(slot_start);
        unmatched != unmatched_slots().end() && unmatched->second == header_hash(runtime.memory(), slot_start))
        return false;

    for (const OverlayCorpus &corpus : overlay_corpora()) {
        // The slot list records where images start, not how much room each one
        // has: a big overlay such as lobby_task runs past the next slot's base,
        // which is fine because the two are never loaded at the same time.
        if (corpus.base != slot_start) continue;
        if (!image_matches(runtime.memory(), corpus, header_hash(runtime.memory(), slot_start))) continue;
        auto &installed = installed_overlays();
        if (installed[slot_start] == corpus.hash) return false;  // already installed: a real miss
        const auto started = std::chrono::steady_clock::now();
        runtime.unregister_functions(slot_start, slot_start + corpus.size);
        const bool restored = overlay_parking() && runtime.restore_functions(corpus.hash);
        if (!restored) {
            runtime.reserve_functions(corpus.size / 4u);
            corpus.install(runtime);
        }
        installed[slot_start] = corpus.hash;
        installed_headers()[slot_start] = header_hash(runtime.memory(), slot_start);
        g_overlay_generation.fetch_add(1u, std::memory_order_relaxed);
        std::cout << "[overlay] installed " << corpus.name << " (" << corpus.size / 1024u << " KiB) at "
                  << psprecomp::hex32(slot_start) << (restored ? ", its parked registrations," : "") << " in "
                  << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count()
                  << " ms\n";
        prepared_overlays().insert(corpus.hash);
        if (overlay_parking() && overlay_prepare()) prepare_window(runtime, slot_start, corpus.hash);
        if (g_overlay_installed_hook != nullptr) g_overlay_installed_hook(corpus.name, slot_start);
        return true;
    }

    const std::optional<OverlayHeader> header = read_overlay_header(runtime.memory(), slot_start);
    log_once("overlay-miss:" + psprecomp::hex32(slot_start),
             "[overlay] no recompiled corpus for " + (header.has_value() ? header->name : std::string("the overlay")) +
                 " loaded at " + psprecomp::hex32(slot_start));
    dump_slot(runtime.memory(), slot_start, slot_end);
    unmatched_slots()[slot_start] = header_hash(runtime.memory(), slot_start);
    return false;
}

CodeMissHook g_code_miss_hook = nullptr;

bool missing_function_hook(Runtime &runtime, AllegrexContext &ctx, std::uint32_t pc) {
    if (g_code_miss_hook != nullptr && g_code_miss_hook(runtime, ctx, pc)) return true;
    return install_overlay_for(runtime, pc);
}

// Generated overlay code that no longer matches memory decodes as nonsense. If
// the slot really did change, drop the stale corpus and install the right one,
// then let the dispatch retry.
bool unsupported_instruction_hook(Runtime &runtime, AllegrexContext &, std::uint32_t pc, std::uint32_t) {
    const auto [slot_start, slot_end] = code_range_of(pc);
    if (slot_start == 0u) return false;
    (void)slot_end;
    revalidate_overlays(runtime);
    if (installed_overlays().contains(slot_start)) return false;  // corpus still matches: a real problem
    return install_overlay_for(runtime, pc);
}

} // namespace

void revalidate_overlays(Runtime &runtime) {
    for (auto it = installed_overlays().begin(); it != installed_overlays().end();) {
        const std::uint32_t slot_start = it->first;
        const std::uint64_t hash = it->second;
        const OverlayCorpus *corpus = nullptr;
        for (const OverlayCorpus &candidate : overlay_corpora()) {
            if (candidate.base == slot_start && candidate.hash == hash) corpus = &candidate;
        }
        if (corpus == nullptr) {
            installed_headers().erase(slot_start);
            it = installed_overlays().erase(it);
            continue;
        }
        // Cheap first: the header settles almost every call without touching the
        // code behind it.
        const std::uint64_t head = header_hash(runtime.memory(), slot_start);
        if (head == installed_headers()[slot_start]) {
            ++it;
            continue;
        }
        if (const auto known = verified_headers().find(head);
            known == verified_headers().end() ? identity_hash(runtime.memory(), *corpus) == hash : known->second == hash) {
            installed_headers()[slot_start] = head;
            ++it;
            continue;
        }
        // A different overlay now occupies the slot: drop the stale code so the
        // next dispatch there goes through the miss hook.
        const auto started = std::chrono::steady_clock::now();
        if (overlay_parking()) runtime.park_functions(corpus->hash, corpus->base, corpus->base + corpus->size);
        else runtime.unregister_functions(corpus->base, corpus->base + corpus->size);
        std::cout << "[overlay] " << corpus->name << " was replaced in " << psprecomp::hex32(slot_start) << " ("
                  << (overlay_parking() ? "parked" : "dropped") << " in "
                  << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count()
                  << " ms"
                  << (overlay_parking() ? (runtime.last_park_scanned() ? ", every slot looked at"
                                                                       : ", only its " +
                                                                             std::to_string(runtime.last_park_entries()) +
                                                                             " entries")
                                        : std::string())
                  << ")\n";
        installed_headers().erase(slot_start);
        it = installed_overlays().erase(it);
    }
}

void forget_unmatched_overlays() { unmatched_slots().clear(); }

bool overlay_code_overlaps(const psprecomp::GuestMemory &memory, std::uint32_t address, std::uint32_t size) {
    const std::uint64_t start = address, end = static_cast<std::uint64_t>(address) + size;
    const auto overlaps = [&](std::uint64_t from, std::uint64_t to) { return start < to && from < end; };
    const std::span<const std::uint32_t> slots = active_overlay_slots();
    for (std::size_t i = 0; i + 1u < slots.size(); ++i) {
        const std::uint32_t slot = slots[i];
        // An image no corpus matched runs interpreted: writes change it, as
        // on a PSP.
        if (const auto unmatched = unmatched_slots().find(slot);
            unmatched != unmatched_slots().end() && unmatched->second == header_hash(memory, slot))
            continue;
        // The image's own header gives its code's size (a big image runs past
        // the next slot's base); without one, the largest corpus there.
        std::uint64_t code_end = 0u;
        if (memory.raw_pointer(slot, kOverlayHeaderBytes) != nullptr && memory.load8(slot) == 'M' &&
            memory.load8(slot + 1u) == 'W' && memory.load8(slot + 2u) == 'o' && memory.load8(slot + 3u) == '3' &&
            memory.load32(slot + 8u) == slot) {
            code_end = slot + kOverlayHeaderBytes + std::min<std::uint64_t>(memory.load32(slot + 12u), 0x2000000u);
        } else {
            for (const OverlayCorpus &corpus : overlay_corpora())
                if (corpus.base == slot)
                    code_end = std::max<std::uint64_t>(code_end, slot + kOverlayHeaderBytes + corpus.code_size);
        }
        if (overlaps(slot, code_end)) return true;
    }
    for (const OverlayCorpus &corpus : overlay_corpora())
        if (slot_of(corpus.base).first == 0u && overlaps(corpus.base, corpus.base + kOverlayHeaderBytes + corpus.code_size))
            return true;
    return false;
}
void set_code_miss_hook(CodeMissHook hook) { g_code_miss_hook = hook; }
void set_overlay_installed_hook(OverlayInstalledHook hook) { g_overlay_installed_hook = hook; }

void install_overlay_support(Runtime &runtime) {
    (void)runtime;
    load_overlay_libraries();
    psprecomp::set_runtime_missing_function_hook(&missing_function_hook);
    psprecomp::set_runtime_unsupported_hook(&unsupported_instruction_hook);
}

std::uint32_t overlay_generation() noexcept { return g_overlay_generation.load(std::memory_order_relaxed); }

} // namespace portablekit
