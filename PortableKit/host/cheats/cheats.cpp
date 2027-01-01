#include "cheats/cheats.hpp"

#include "cheats/cwcheat.hpp"
#include "hle/hle_common.hpp"
#include "kernel/kernel.hpp"
#include "overlays.hpp"
#include "profile.hpp"
#include "settings/settings.hpp"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <span>
#include <sstream>
#include <utility>

namespace portablekit::cheats {
namespace {

constexpr std::uint64_t kDefaultIntervalUs = 77'000u;  // PPSSPP's default refresh

struct State {
    std::mutex lock;
    psprecomp::Runtime *runtime{};
    std::vector<std::pair<std::uint32_t, std::uint32_t>> code;  // the executable's code, [start, end)
    std::filesystem::path memory_stick;
    std::filesystem::path path;
    bool loaded{};
    bool file_found{};
    std::string problem;
    CheatFile file;
    std::vector<bool> changes_code;
    // The port's own: each one's choices, and the one that is on (0: none).
    std::vector<std::vector<Cheat>> builtin;
    std::vector<std::size_t> builtin_choice;
    std::vector<bool> builtin_changes_code;
    std::uint64_t interval_us{kDefaultIntervalUs};
    std::uint64_t next_us{};
};

State &state() {
    static State s;
    return s;
}

bool trace() {
    static const bool on = env("TRACE_CHEATS") != nullptr;
    return on;
}

// The game's memory as cheats see it.
class GameMemory final : public Memory {
public:
    GameMemory(psprecomp::GuestMemory &memory, const State &s) : memory_(memory), state_(s) {}

    bool valid(std::uint32_t address, std::uint32_t size) const override {
        return size != 0u && memory_.raw_pointer(address, size) != nullptr;
    }
    std::uint8_t read8(std::uint32_t address) const override { return memory_.load8(address); }
    void write8(std::uint32_t address, std::uint8_t value) override { memory_.store8(address, value); }
    bool code(std::uint32_t address, std::uint32_t size) const override {
        const std::uint64_t end = static_cast<std::uint64_t>(address) + size;
        for (const auto &[from, to] : state_.code)
            if (address < to && from < end) return true;
        return overlay_code_overlaps(memory_, address, size);
    }

private:
    psprecomp::GuestMemory &memory_;
    const State &state_;
};

// One choice of a built-in cheat, read as a file's cheat would be.
Cheat builtin_cheat(const BuiltinCheat &cheat, const CheatChoice &choice) {
    std::string text = std::string("_C1 ") + cheat.name + "\n";
    std::istringstream lines(choice.code != nullptr ? choice.code : "");
    for (std::string line; std::getline(lines, line);)
        if (line.find_first_not_of(" \t\r") != std::string::npos) text += "_L " + line + "\n";
    CheatFile file = parse(text, game().disc_id);
    if (file.problems != 0u || file.cheats.size() != 1u)
        std::cerr << "[cheats] the built-in cheat \"" << cheat.name << "\" has lines that cannot be read\n";
    return file.cheats.empty() ? Cheat{} : std::move(file.cheats.front());
}

// The built-in cheats that are on, from settings.ini's "key=choice,...".
// Called with the lock held.
void read_builtin_choices(State &s) {
    const std::span<const BuiltinCheat> cheats = game().cheats;
    s.builtin_choice.assign(cheats.size(), 0u);
    std::istringstream entries(settings::current().builtin_cheats);
    for (std::string entry; std::getline(entries, entry, ',');) {
        const std::size_t equals = entry.find('=');
        const std::string key = entry.substr(0, equals);
        const std::size_t choice =
            equals == std::string::npos ? 1u : static_cast<std::size_t>(std::atoi(entry.c_str() + equals + 1));
        for (std::size_t i = 0; i < cheats.size(); ++i)
            if (key == cheats[i].key && choice <= cheats[i].choices.size()) s.builtin_choice[i] = choice;
    }
}

void write_builtin_choices(const State &s) {
    const std::span<const BuiltinCheat> cheats = game().cheats;
    std::string text;
    for (std::size_t i = 0; i < cheats.size(); ++i) {
        if (s.builtin_choice[i] == 0u) continue;
        if (!text.empty()) text += ",";
        text += std::string(cheats[i].key) + "=" + std::to_string(s.builtin_choice[i]);
    }
    settings::current().builtin_cheats = text;
    settings::save();
}

// Reads the file for the disc running now. Called with the lock held.
void load(State &s) {
    s.loaded = true;
    s.file = CheatFile{};
    s.changes_code.clear();
    s.problem.clear();
    const std::string disc_id = active_disc_id();
    // <prefix>_CHEATS_DIR names another folder than the memory stick's (the
    // PS Vita build keeps the file with its own data, not with the PSP
    // emulator's CWCheat plugin's).
    const char *elsewhere = portablekit::env("CHEATS_DIR");
    const std::filesystem::path folder =
        elsewhere != nullptr && *elsewhere != '\0' ? std::filesystem::path(elsewhere) : s.memory_stick / "PSP" / "Cheats";
    s.path = folder / (disc_id + ".ini");
    // The folder is made so that a player can see where the file goes.
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    std::ifstream in(s.path, std::ios::binary);
    s.file_found = static_cast<bool>(in);
    if (!s.file_found) {
        std::cout << "[cheats] no cheat file (" << s.path.string() << ")\n";
        return;
    }
    std::ostringstream text;
    text << in.rdbuf();
    s.file = parse(text.str(), disc_id);
    s.changes_code.assign(s.file.cheats.size(), false);
    std::size_t on = 0u;
    for (const Cheat &cheat : s.file.cheats) on += cheat.enabled ? 1u : 0u;
    std::cout << "[cheats] " << s.file.cheats.size() << " cheats for " << disc_id << " in " << s.path.string() << ", "
              << on << " on";
    if (s.file.problems != 0u) std::cout << "; " << s.file.problems << " lines could not be read";
    std::cout << "\n";
}

// Writes the file back, as a whole, through a temporary file.
void save(State &s) {
    const std::filesystem::path temporary = s.path.string() + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << text_of(s.file);
        if (!out) {
            s.problem = "The cheat file could not be saved.";
            return;
        }
    }
    std::error_code ec;
    std::filesystem::rename(temporary, s.path, ec);
    if (ec) {
        std::filesystem::remove(temporary, ec);
        s.problem = "The cheat file could not be saved.";
    }
}

// Each vblank: a pass when the interval has passed on the game's clock.
void on_vblank() {
    State &s = state();
    const std::uint64_t now = kernel().now_us();
    if (now < s.next_us && s.next_us - now <= s.interval_us) return;  // (the clock goes back when a save state is loaded)
    s.next_us = now + s.interval_us;
    if (!settings::current().cheats) return;
    const std::lock_guard<std::mutex> hold(s.lock);
    if (!s.loaded) load(s);
    if (s.runtime == nullptr) return;
    const std::uint32_t buttons = first_pad_sample_now().buttons;
    GameMemory memory(s.runtime->memory(), s);
    // (Test only) <prefix>_DUMP_RAM_ON_SELECT=file: main memory written to
    // the file the first time select is held, to look for cheat pointers.
    static unsigned dump_count = 0u;
    if (const char *dump = env("DUMP_RAM_ON_SELECT");
        dump != nullptr && s.runtime->memory().load32(0x08B633B0u) != 0u && ++dump_count == 40u) {
        static bool done = false;
        if (!done) {
            done = true;
            std::ofstream out(dump, std::ios::binary);
            for (std::uint32_t at = 0x08800000u; at < 0x0A000000u; at += 4u) {
                const std::uint32_t word = s.runtime->memory().load32(at);
                out.write(reinterpret_cast<const char *>(&word), 4);
            }
            std::cout << "[cheats] memory dumped to " << dump << "\n";
        }
    }
    for (std::size_t i = 0; i < s.builtin.size(); ++i) {
        if (s.builtin_choice[i] == 0u) continue;
        const Cheat &cheat = s.builtin[i][s.builtin_choice[i] - 1u];
        const RunResult result = run(cheat, memory, buttons);
        if (result.wrote_code && !s.builtin_changes_code[i]) {
            s.builtin_changes_code[i] = true;
            std::cout << "[cheats] \"" << cheat.name
                      << "\" writes into the game's code, which is not supported yet; its other writes are made\n";
        }
        if (trace()) std::cout << "[cheats] ran the built-in \"" << cheat.name << "\"\n";
    }
    for (std::size_t i = 0; i < s.file.cheats.size(); ++i) {
        const Cheat &cheat = s.file.cheats[i];
        if (!cheat.enabled) continue;
        const RunResult result = run(cheat, memory, buttons);
        if (result.wrote_code && !s.changes_code[i]) {
            s.changes_code[i] = true;
            std::cout << "[cheats] \"" << cheat.name
                      << "\" writes into the game's code, which is not supported yet; its other writes are made\n";
        }
        // What a cheat did, whenever that changes (D012_EXPLAIN_CHEATS): where
        // its pointers led and whether its writes landed.
        static const bool explain = env("EXPLAIN_CHEATS") != nullptr;
        if (explain) {
            static std::vector<std::string> previous;
            if (previous.size() < s.file.cheats.size()) previous.resize(s.file.cheats.size());
            std::string trail = result.trail;
            if (result.invalid) trail += " (stopped)";
            if (trail != previous[i]) {
                previous[i] = trail;
                std::cout << "[cheats] \"" << cheat.name << "\":" << (trail.empty() ? " nothing" : trail) << "\n";
            }
        }
        if (trace())
            std::cout << "[cheats] ran \"" << cheat.name << "\"" << (result.wrote_code ? ", code write left out" : "")
                      << (result.invalid ? ", stopped at a line it cannot run" : "") << "\n";
    }
}

} // namespace

void install(psprecomp::Runtime &runtime, const psprecomp::Elf32Image &elf, const std::filesystem::path &memory_stick) {
    if (env("NO_CHEATS") != nullptr) {
        std::cout << "[cheats] " << env_name("NO_CHEATS") << ": no cheats\n";
        return;
    }
    State &s = state();
    s.runtime = &runtime;
    s.memory_stick = memory_stick;
    for (const BuiltinCheat &cheat : game().cheats) {
        std::vector<Cheat> choices;
        for (const CheatChoice &choice : cheat.choices) choices.push_back(builtin_cheat(cheat, choice));
        s.builtin.push_back(std::move(choices));
    }
    s.builtin_changes_code.assign(s.builtin.size(), false);
    read_builtin_choices(s);
    // The executable's code: its code sections, or else its executable
    // segments.
    constexpr std::uint32_t kExecutableSection = 0x4u, kExecutableSegment = 0x1u;
    for (const psprecomp::ElfSection &section : elf.sections())
        if ((section.flags & kExecutableSection) != 0u && section.size != 0u) {
            const std::uint32_t start = elf.section_runtime_address(section, game().load_base);
            s.code.emplace_back(start, start + section.size);
        }
    if (s.code.empty())
        for (std::size_t i = 0; i < elf.segments().size(); ++i)
            if (const psprecomp::ElfSegment &segment = elf.segments()[i];
                segment.type == 1u && (segment.flags & kExecutableSegment) != 0u) {
                const std::uint32_t start = elf.segment_runtime_address(i, game().load_base);
                s.code.emplace_back(start, start + segment.memory_size);
            }
    if (const char *ms = env("CHEAT_INTERVAL_MS"); ms != nullptr && std::atoi(ms) > 0)
        s.interval_us = static_cast<std::uint64_t>(std::atoi(ms)) * 1000u;
    kernel().add_vblank_hook(on_vblank);
}

Overview overview() {
    State &s = state();
    const std::lock_guard<std::mutex> hold(s.lock);
    Overview o;
    o.available = s.runtime != nullptr;
    if (!o.available) return o;
    if (!s.loaded) load(s);
    o.file = s.path;
    o.file_found = s.file_found;
    o.problem = s.problem;
    o.unreadable_lines = s.file.problems;
    for (std::size_t i = 0; i < s.file.cheats.size(); ++i) {
        const Cheat &cheat = s.file.cheats[i];
        o.cheats.push_back({cheat.name, cheat.enabled, s.changes_code[i], cheat.action_replay});
    }
    const std::span<const BuiltinCheat> cheats = game().cheats;
    for (std::size_t i = 0; i < s.builtin.size(); ++i) {
        BuiltinRow row{cheats[i].section, cheats[i].name, cheats[i].description ? cheats[i].description : "", {},
                       s.builtin_choice[i], s.builtin_changes_code[i]};
        if (cheats[i].choices.size() > 1u)
            for (const CheatChoice &choice : cheats[i].choices) row.labels.emplace_back(choice.label);
        o.builtin.push_back(std::move(row));
    }
    return o;
}

void set_enabled(std::size_t index, bool enabled) {
    State &s = state();
    const std::lock_guard<std::mutex> hold(s.lock);
    if (index >= s.file.cheats.size()) return;
    cheats::set_enabled(s.file, index, enabled);
    save(s);
}

void set_builtin(std::size_t index, std::size_t choice) {
    State &s = state();
    const std::lock_guard<std::mutex> hold(s.lock);
    if (index >= s.builtin.size() || choice > s.builtin[index].size()) return;
    s.builtin_choice[index] = choice;
    write_builtin_choices(s);
}

void reload() {
    State &s = state();
    const std::lock_guard<std::mutex> hold(s.lock);
    if (s.runtime != nullptr) load(s);
}

} // namespace portablekit::cheats
