#include "kernel/stall_watchdog.hpp"
#if defined(__vita__)
#include <psp2/kernel/threadmgr.h>
#include "gpu/gxm_renderer.hpp"
#endif

#include "hle/hle_common.hpp"
#include "kernel/kernel.hpp"
#include "profile.hpp"
#include "psprecomp/common.hpp"
#include "psprecomp/runtime.hpp"

#include <array>
#include <bit>
#include <string>
#include <vector>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <cstdio>
#include <cerrno>
#include <deque>
#include <mutex>
#include <sstream>
#include <iomanip>
#include <thread>
#include <utility>

namespace portablekit::stall_watchdog {
namespace {

using Clock = std::chrono::steady_clock;
constexpr std::int64_t kRepeatMs = 30000;
constexpr std::size_t kPadHistory = 16u;

std::int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}

// <prefix>_STALL_WATCHDOG: 0 or off turns it off; a number of seconds
// replaces the five.
std::int64_t stall_limit_ms() {
    static const std::int64_t value = [] {
        const char *text = portablekit::env("STALL_WATCHDOG");
        if (text == nullptr || *text == '\0') return std::int64_t{5000};
        if (std::strcmp(text, "off") == 0) return std::int64_t{0};
        const double seconds = std::atof(text);
        return seconds > 0.0 ? static_cast<std::int64_t>(seconds * 1000.0) : std::int64_t{0};
    }();
    return value;
}

bool enabled() { return stall_limit_ms() > 0; }

struct State {
    std::atomic<std::int64_t> last_frame_ms{0};
    std::atomic<std::uint64_t> frames{0};
    std::atomic<bool> menu{false};
    std::atomic<std::int64_t> last_idle_ms{0};
    // Idle right now (Kernel::schedule with nothing to run, until idle_ended),
    // and the idle time by what ended it, for the [idle] line.
    std::atomic<bool> idle_now{false};
    std::mutex idle_lock;
    std::map<std::string, double> idle_ms;
    // Pad words and when they were handed over, written by the main thread
    // only; the watchdog thread's reads may be torn, which a dump can bear.
    std::array<std::atomic<std::uint32_t>, kPadHistory> pad{};
    std::array<std::atomic<std::int64_t>, kPadHistory> pad_ms{};
    std::atomic<std::uint64_t> pads{0};
    std::atomic<std::uint32_t> last_pad{0xFFFFFFFFu};
    std::atomic<const psprecomp::Runtime *> runtime{nullptr};
    // Main thread only.
    std::function<void()> pump;
    std::int64_t pumped_ms{0};
    std::int64_t dumped_ms{0};
    std::uint64_t dumped_frames{~0ull};
    std::uint64_t idle_traced_frames{~0ull};
    // The watchdog thread's.
    std::int64_t reported_ms{0};
    std::uint64_t reported_frames{~0ull};
};

State &state() {
    static State value;
    return value;
}

// Frames are what the watchdog waits for; a stall is time without one.
std::int64_t stalled_ms(const State &s, std::int64_t now) {
    if (s.menu.load() || s.frames.load() == 0u) return 0;
    return now - s.last_frame_ms.load();
}

std::string pad_history(const State &s, std::int64_t now) {
    std::ostringstream out;
    const std::uint64_t count = s.pads.load();
    out << "[stall] last pad words handed to the game (newest first; only changes are kept):";
    for (std::uint64_t i = 0; i < kPadHistory && i < count; ++i) {
        const std::size_t slot = static_cast<std::size_t>((count - 1u - i) % kPadHistory);
        out << " 0x" << std::hex << s.pad[slot].load() << std::dec << "@-" << (now - s.pad_ms[slot].load()) << "ms";
    }
    return out.str();
}

// Where the emulation thread is, as this thread can see it, and what its
// counts over the last second say it is doing. Its context is read while it
// may be writing it; a report can bear a torn value.
std::string emulation_thread(const State &s, const psprecomp::Runtime::Activity &before,
                             const psprecomp::Runtime::Activity &after, std::int64_t now) {
    const psprecomp::Runtime *runtime = s.runtime.load();
    const char *name = psprecomp::runtime_thread_name();
    const std::uint64_t calls = after.hle_calls - before.hle_calls;
    const std::uint64_t preemptions = after.starvation_boundaries - before.starvation_boundaries;
    const std::string call = runtime != nullptr ? runtime->hle_function_name(after.hle_function) : std::string();
    std::ostringstream out;
    out << "[stall] the emulation thread: guest thread " << psprecomp::runtime_thread_uid() << " '"
        << name << "', last dispatched " << psprecomp::hex32(psprecomp::runtime_dispatch_pc());
    if (runtime != nullptr)
        out << ", pc " << psprecomp::hex32(runtime->cpu().pc) << " ra " << psprecomp::hex32(runtime->cpu().gpr[31]);
    out << "; " << (call.empty() ? std::string("in no HLE call") : "in " + call) << "; in the last second " << calls
        << " HLE calls and " << preemptions << " preemptions\n[stall] ";
    if (s.last_idle_ms.load() != 0 && now - s.last_idle_ms.load() < 1500)
        out << "every guest thread waits: the scheduler's own [stall] lines say on what";
    else if (calls == 0u && !call.empty())
        out << "stuck in the port's handling of " << call << ", which has not returned for at least a second";
    // A preemption is a guest thread that ran a stretch with no HLE call; the
    // calls counted meanwhile are the other threads' it let run.
    else if (preemptions != 0u)
        out << "looping in the game's code with no HLE call (pc is in the loop or the last function it called)";
    else if (calls != 0u)
        out << "looping through HLE calls: the game waits for something that does not come";
    else
        out << "no HLE call and no preemption: a loop inside one recompiled function, or in host code it called "
               "(a port's override)";
    return out.str();
}

void watch() {
    State &s = state();
    psprecomp::Runtime::Activity before = psprecomp::Runtime::activity();
    for (;;) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const psprecomp::Runtime::Activity previous = std::exchange(before, psprecomp::Runtime::activity());
        const std::int64_t now = now_ms();
        const std::int64_t stalled = stalled_ms(s, now);
        if (stalled < stall_limit_ms()) continue;
        const std::uint64_t frames = s.frames.load();
        if (frames == s.reported_frames && now - s.reported_ms < kRepeatMs) continue;
        s.reported_frames = frames;
        s.reported_ms = now;
        std::ostringstream out;
        out << "[stall] no frame for " << stalled / 1000.0 << " s after " << frames << " frames; the scheduler "
            << (s.last_idle_ms.load() == 0 ? std::string("never went idle")
                                           : "last went idle " + std::to_string(now - s.last_idle_ms.load()) +
                                                 " ms ago")
            << "\n"
            << pad_history(s, now) << "\n"
            << emulation_thread(s, previous, before, now) << "\n";
        std::cerr << out.str() << std::flush;
    }
}

// <prefix>_HITCH_TRACE: what the emulation thread was in during each stretch
// of a quarter second or more without a frame, sampled every 50 ms, and once
// a second what every guest thread waits on.
bool hitch_trace() {
    static const bool on = portablekit::env("HITCH_TRACE") != nullptr;
    return on;
}

// The last two seconds of samples, always taken (test 218): what the audio's "ran dry" line names,
// gaps too short for a [hitch] line included.
std::mutex g_recent_mutex;
std::deque<std::pair<std::int64_t, std::string>> g_recent;

// Memory snapshots for finding where the battle setup keeps a fighter's costume (tests 225, 227, 231): a
// tap in the touch screen's upper right corner (vita_platform.cpp; the game never sees the touch screen,
// unlike SELECT, which also switches the equipment set in character select) writes the game's user memory (0x08800000-0x09FFFFFF, 24 MB) to
// ux0:data/D012/snap_<n>.bin, numbered on after the files already there, in a thread of its own. The
// comparison is done on the PC (test 225's on the Vita read 96 MB back, 39 s, ignoring presses meanwhile).
constexpr std::uint32_t kSnapStart = 0x08800000u, kSnapEnd = 0x0A000000u;
std::atomic<bool> g_snap_busy{false};
std::atomic<int> g_snaps{0};

std::string snap_path(int n) { return "ux0:data/D012/snap_" + std::to_string(n) + ".bin"; }

void take_snapshot(const psprecomp::Runtime *runtime) {
    if (g_snaps.load() == 0) {   // on after the files from earlier sessions
        int last = 0;
        for (int k = 1; k < 1000; ++k) {
            std::FILE *existing = std::fopen(snap_path(k).c_str(), "rb");
            if (existing == nullptr) break;
            std::fclose(existing);
            last = k;
        }
        g_snaps.store(last);
    }
    const int n = g_snaps.fetch_add(1) + 1;
    const auto &ram = runtime->memory().bytes();
    const std::uint32_t from = kSnapStart - psprecomp::GuestMemory::kPhysicalBase;
    const std::uint32_t length = kSnapEnd - kSnapStart;
    if (ram.size() < from + length) {
        std::cout << "[snapshot] the guest RAM is smaller than expected: no snapshot\n";
        return;
    }
    if (std::FILE *file = std::fopen(snap_path(n).c_str(), "wb")) {
        const bool written = std::fwrite(ram.data() + from, 1, length, file) == length;
        std::fclose(file);
        std::cout << "[snapshot] " << n << (written ? " written: " : " FAILED: ") << snap_path(n) << "\n" << std::flush;
    } else {
        std::cout << "[snapshot] " << n << " could not be written: " << std::strerror(errno) << "\n";
    }
}

void watch_hitches() {
    State &s = state();
    std::map<std::string, int> seen;
    int samples = 0;
    std::int64_t began = 0;
    std::uint64_t frames = s.frames.load();
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        const std::int64_t now = now_ms();
        const std::uint64_t current = s.frames.load();
        const auto describe = [&s, now] {
            const psprecomp::Runtime *runtime = s.runtime.load();
            const psprecomp::Runtime::Activity activity = psprecomp::Runtime::activity();
            std::string what = std::string("'") + psprecomp::runtime_thread_name() + "' ";
            const std::string call =
                runtime != nullptr ? runtime->hle_function_name(activity.hle_function) : std::string();
            if (!call.empty()) what += "in " + call;
            else if (s.last_idle_ms.load() != 0 && now - s.last_idle_ms.load() < 60) what = "every thread waiting";
            else if (runtime != nullptr)
                what += "game code at " + psprecomp::hex32(psprecomp::runtime_dispatch_pc()) + " (ra " +
                        psprecomp::hex32(runtime->cpu().gpr[31] & ~0xFFu) + ")";
            return what;
        };
        const std::string sample = current != 0u ? describe() : std::string();
        if (!sample.empty()) {
            std::lock_guard lock(g_recent_mutex);
            g_recent.emplace_back(now, sample);
            while (!g_recent.empty() && now - g_recent.front().first > 2000) g_recent.pop_front();
        }
        if (current != frames) {
            if (samples > 0) {
                std::vector<std::pair<int, std::string>> order;
                for (const auto &[what, count] : seen) order.emplace_back(count, what);
                std::sort(order.rbegin(), order.rend());
                std::ostringstream out;
                out << "[hitch] " << (s.last_frame_ms.load() - began) << " ms without a frame:";
                for (std::size_t i = 0; i < order.size() && i < 10u; ++i)
                    out << " " << order[i].first * 100 / samples << "% " << order[i].second << ";";
                std::cout << out.str() << std::endl;
            }
            seen.clear();
            samples = 0;
            frames = current;
            continue;
        }
        if (s.menu.load() || current == 0u || now - s.last_frame_ms.load() < 250) continue;
        if (samples == 0) began = s.last_frame_ms.load();
        ++samples;
        ++seen[sample];
    }
}

std::string summarize_recent(std::int64_t window_ms) {
    const std::int64_t now = now_ms();
    std::map<std::string, int> seen;
    int samples = 0;
    {
        std::lock_guard lock(g_recent_mutex);
        for (const auto &[when, what] : g_recent)
            if (now - when <= window_ms) ++seen[what], ++samples;
    }
    if (samples == 0) return "no samples";
    std::vector<std::pair<int, std::string>> order;
    for (const auto &[what, count] : seen) order.emplace_back(count, what);
    std::sort(order.rbegin(), order.rend());
    std::string out;
    for (std::size_t i = 0; i < order.size() && i < 4u; ++i)
        out += (i ? "; " : "") + std::to_string(order[i].first * 100 / samples) + "% " + order[i].second;
    return out;
}

// The counting build's block table (generated/d012_block_table.cpp, written
// by vita/perf/count_blocks.py), handed over by register_block_table as the
// program starts. Plain pointers, zero before any constructor runs, so the
// order of the program's static constructors does not matter; empty in every
// other build.
std::uint32_t portablekit_block_count = 0u, portablekit_block_corpus_count = 0u;
const std::uint8_t *portablekit_block_lengths = nullptr;
const std::uint8_t *portablekit_block_corpus = nullptr;
const std::uint32_t *portablekit_block_addresses = nullptr;
const char *const *portablekit_block_corpora = nullptr;
std::vector<std::uint32_t> g_block_counts;  // the counters (a counting build only)
std::atomic<const char *> g_count_label{""};
std::atomic<unsigned> g_count_seconds{0u};

std::atomic<bool> g_bsample_on{false}, g_bsample_start{false}, g_bsample_stop{false};
std::atomic<const char *> g_bsample_label{""};
struct BlockSamples {
    const char *label{""};
    std::int64_t start_ms{};
    std::uint64_t start_frames{};
    std::uint64_t samples{}, game{}, outside{};  // all ticks; game code; game code in no block
    std::vector<std::uint32_t> per_block;
};

struct CountWindow {
    bool active{};
    const char *label{""};
    std::int64_t start_ms{}, end_ms{};
    std::uint64_t start_frames{};
    std::vector<std::uint32_t> start;
};

void count_report(const CountWindow &w, std::int64_t now, std::uint64_t frames_now) {
    const std::uint32_t n = portablekit_block_count;
    const std::uint64_t frames = frames_now - w.start_frames;
    const double seconds = static_cast<double>(now - w.start_ms) / 1000.0;
    std::vector<std::uint32_t> delta(n);
    std::vector<std::uint64_t> per_corpus(portablekit_block_corpus_count, 0u);
    std::vector<std::pair<std::uint64_t, std::uint32_t>> busiest;
    std::uint64_t instructions = 0u, blocks = 0u;
    for (std::uint32_t i = 0; i < n; ++i) {
        delta[i] = g_block_counts[i] - w.start[i];
        if (delta[i] == 0u) continue;
        const std::uint64_t run = static_cast<std::uint64_t>(delta[i]) * portablekit_block_lengths[i];
        instructions += run;
        blocks += delta[i];
        per_corpus[portablekit_block_corpus[i]] += run;
        busiest.emplace_back(run, i);
    }
    const double f = frames != 0u ? static_cast<double>(frames) : 1.0;
    char line[320];
    std::snprintf(line, sizeof line,
                  "[count] %s: %.1f s, %llu frames: %.0f guest instructions a frame in %.0f blocks a frame "
                  "(%.1f a block); %.1f million instructions a second",
                  w.label, seconds, static_cast<unsigned long long>(frames), static_cast<double>(instructions) / f,
                  static_cast<double>(blocks) / f,
                  blocks ? static_cast<double>(instructions) / static_cast<double>(blocks) : 0.0,
                  seconds > 0.0 ? static_cast<double>(instructions) / seconds / 1e6 : 0.0);
    std::cout << line << std::endl;
    std::string by = "[count] a frame by code:";
    for (std::uint32_t c = 0; c < portablekit_block_corpus_count; ++c) {
        if (per_corpus[c] == 0u) continue;
        std::snprintf(line, sizeof line, " %s %.0f;", portablekit_block_corpora[c], static_cast<double>(per_corpus[c]) / f);
        by += line;
    }
    std::cout << by << std::endl;
    std::sort(busiest.rbegin(), busiest.rend());
    by = "[count] busiest blocks (instructions a frame):";
    for (std::size_t i = 0; i < busiest.size() && i < 25u; ++i) {
        std::snprintf(line, sizeof line, " %s %.0f;", psprecomp::hex32(portablekit_block_addresses[busiest[i].second]).c_str(),
                      static_cast<double>(busiest[i].first) / f);
        by += line;
    }
    std::cout << by << std::endl;
    // Every block's count, for reading off the Vita with block_table.txt.
    static unsigned saved = 0u;
#if defined(__vita__)
    const std::string path = "ux0:data/D012/block_counts_" + std::to_string(++saved) + ".bin";
#else
    const std::string path = "block_counts_" + std::to_string(++saved) + ".bin";
#endif
    if (std::FILE *file = std::fopen(path.c_str(), "wb")) {
        std::fwrite(delta.data(), sizeof(std::uint32_t), delta.size(), file);
        std::fclose(file);
        std::cout << "[count] every block's count saved to " << path << " (" << frames << " frames)" << std::endl;
    }
}

void block_samples_report(const BlockSamples &b, std::int64_t now, std::uint64_t frames_now) {
    const std::uint64_t frames = frames_now - b.start_frames;
    const double seconds = static_cast<double>(now - b.start_ms) / 1000.0;
    if (b.samples == 0u || frames == 0u || b.per_block.empty()) {
        std::cout << "[block-samples] " << b.label << ": no samples" << std::endl;
        return;
    }
    const double frame_ms = seconds * 1000.0 / static_cast<double>(frames);
    const auto ms = [&](std::uint64_t n) { return frame_ms * static_cast<double>(n) / static_cast<double>(b.samples); };
    char line[320];
    std::snprintf(line, sizeof line,
                  "[block-samples] %s: %.1f s, %llu frames (%.2f ms a frame), %llu samples: game code %.2f ms a frame, "
                  "of it %.2f ms in no block (before the first label of a call)",
                  b.label, seconds, static_cast<unsigned long long>(frames), frame_ms,
                  static_cast<unsigned long long>(b.samples), ms(b.game), ms(b.outside));
    std::cout << line << std::endl;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> order;
    for (std::uint32_t i = 0; i < b.per_block.size(); ++i)
        if (b.per_block[i] != 0u) order.emplace_back(b.per_block[i], i);
    std::sort(order.rbegin(), order.rend());
    std::string list = "[block-samples] busiest blocks (ms a frame):";
    for (std::size_t i = 0; i < order.size() && i < 40u; ++i) {
        std::snprintf(line, sizeof line, " %s%s %.2f;", portablekit_block_corpus[order[i].second] == 0u ? "" : "ovl:",
                      psprecomp::hex32(portablekit_block_addresses[order[i].second]).c_str(), ms(order[i].first));
        list += line;
    }
    std::cout << list << std::endl;
    static unsigned saved = 0u;
#if defined(__vita__)
    const std::string path = "ux0:data/D012/block_samples_" + std::to_string(++saved) + ".bin";
#else
    const std::string path = "block_samples_" + std::to_string(++saved) + ".bin";
#endif
    if (std::FILE *file = std::fopen(path.c_str(), "wb")) {
        std::fwrite(b.per_block.data(), sizeof(std::uint32_t), b.per_block.size(), file);
        std::fclose(file);
        std::cout << "[block-samples] every block's samples saved to " << path << " (" << b.samples << " samples, "
                  << frames << " frames, " << seconds << " s)" << std::endl;
    }
}

// The CPU profile (start_cpu_profile): switched by any thread, sampled and
// reported by watch_hot's thread only.
std::atomic<bool> g_profile_on{false}, g_profile_start{false}, g_profile_stop{false};
std::atomic<const char *> g_profile_label{""};
struct CpuProfile {
    const char *label{""};
    // Innermost three functions of each sample's chain (0: none that deep).
    std::map<std::array<std::uint32_t, 3>, std::uint64_t> paths;
    // Samples that knew only the dispatched function: it and the guest's ra.
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint64_t> top_only_callers;
    std::int64_t start_ms{};
    std::uint64_t start_frames{};
    std::uint64_t samples{}, game{}, waiting{}, unattributed{}, top_only{}, too_deep{};
    std::unordered_map<std::uint32_t, std::uint64_t> inclusive, self;
    std::map<std::string, std::uint64_t> calls;
};

void profile_sample(CpuProfile &p, const psprecomp::Runtime &runtime, const std::string &call, bool waiting) {
    ++p.samples;
    if (!call.empty()) {
        ++p.calls[call];
        return;
    }
    if (waiting) {
        ++p.waiting;
        return;
    }
    ++p.game;
    std::uint32_t chain[psprecomp::CorpusRuntime::kProfileStackSize];
    const std::uint32_t depth = runtime.profile_snapshot(chain, psprecomp::CorpusRuntime::kProfileStackSize);
    const std::uint32_t n = depth < psprecomp::CorpusRuntime::kProfileStackSize ? depth : psprecomp::CorpusRuntime::kProfileStackSize;
    if (n == 0u) {
        ++p.unattributed;
        return;
    }
    if (depth == 1u) {
        ++p.top_only;
        ++p.top_only_callers[{chain[0], runtime.cpu().gpr[31]}];
    }
    ++p.paths[{n >= 3u ? chain[n - 3u] : 0u, n >= 2u ? chain[n - 2u] : 0u, chain[n - 1u]}];
    if (depth > psprecomp::CorpusRuntime::kProfileStackSize) ++p.too_deep;
    ++p.self[chain[n - 1u]];
    for (std::uint32_t i = 0; i < n; ++i) {
        bool seen = false;  // a recursive function counts once a sample
        for (std::uint32_t j = 0; j < i && !seen; ++j) seen = chain[j] == chain[i];
        if (!seen) ++p.inclusive[chain[i]];
    }
}

void profile_report(const CpuProfile &p, std::int64_t now, std::uint64_t frames_now) {
    const double seconds = static_cast<double>(now - p.start_ms) / 1000.0;
    const std::uint64_t frames = frames_now - p.start_frames;
    if (p.samples == 0u || frames == 0u || seconds <= 0.0) {
        std::cout << "[cpu-profile] no samples" << std::endl;
        return;
    }
    // Each sample is a share of the wall time; times are per frame.
    const double frame_ms = seconds * 1000.0 / static_cast<double>(frames);
    const auto ms = [&](std::uint64_t count) { return frame_ms * static_cast<double>(count) / static_cast<double>(p.samples); };
    char line[256];
    std::snprintf(line, sizeof line,
                  "[cpu-profile] %s: %.1f s, %llu frames (%.2f fps, %.2f ms a frame), %llu samples: game code %.2f ms, "
                  "system calls %.2f ms, waiting %.2f ms a frame",
                  p.label, seconds, static_cast<unsigned long long>(frames), static_cast<double>(frames) / seconds, frame_ms,
                  static_cast<unsigned long long>(p.samples), ms(p.game),
                  ms(p.samples - p.game - p.waiting), ms(p.waiting));
    std::cout << line << std::endl;
    std::snprintf(line, sizeof line,
                  "[cpu-profile] of the game-code samples: %.1f%% with no function known, %.1f%% knew only the "
                  "function the dispatcher entered (no callers), %.1f%% deeper than the %u the chain holds",
                  p.game ? 100.0 * static_cast<double>(p.unattributed) / static_cast<double>(p.game) : 0.0,
                  p.game ? 100.0 * static_cast<double>(p.top_only) / static_cast<double>(p.game) : 0.0,
                  p.game ? 100.0 * static_cast<double>(p.too_deep) / static_cast<double>(p.game) : 0.0,
                  psprecomp::CorpusRuntime::kProfileStackSize);
    std::cout << line << std::endl;
    // The functions with the most time including what they call, each with its own.
    std::vector<std::pair<std::uint64_t, std::uint32_t>> order;
    for (const auto &[function, count] : p.inclusive) order.emplace_back(count, function);
    std::sort(order.rbegin(), order.rend());
    std::cout << "[cpu-profile] ms a frame, including callees / on its own (inlined leaves count as their own):"
              << std::endl;
    for (std::size_t i = 0; i < order.size() && i < 40u; ++i) {
        const auto own = p.self.find(order[i].second);
        std::snprintf(line, sizeof line, "[cpu-profile]   %s  %6.2f / %6.2f", psprecomp::hex32(order[i].second).c_str(),
                      ms(order[i].first), ms(own != p.self.end() ? own->second : 0u));
        std::cout << line << std::endl;
    }
    // The most time on its own (where the instructions are).
    std::vector<std::pair<std::uint64_t, std::uint32_t>> own;
    for (const auto &[function, count] : p.self) own.emplace_back(count, function);
    std::sort(own.rbegin(), own.rend());
    std::string list = "[cpu-profile] most time on its own:";
    for (std::size_t i = 0; i < own.size() && i < 20u; ++i) {
        std::snprintf(line, sizeof line, " %s %.2f;", psprecomp::hex32(own[i].second).c_str(), ms(own[i].first));
        list += line;
    }
    std::cout << list << std::endl;
    // Time on its own by module (the D012 rewrites compare these: a native runs inside the function it
    // replaces, so its time stays in that function's module).
    {
        struct Module {
            const char *name;
            std::uint32_t begin, end;
            std::uint64_t count;
        } modules[]{{"stage collision 08897000-0889FFFF", 0x08897000u, 0x088A0000u, 0u},
                    {"model 089B0000-089BFFFF", 0x089B0000u, 0x089C0000u, 0u},
                    {"graphics library 0899E270-089A5FFF", 0x0899E270u, 0x089A6000u, 0u}};
        for (const auto &[function, count] : p.self)
            for (Module &module : modules)
                if (function >= module.begin && function < module.end) module.count += count;
        list = "[cpu-profile] on its own by module, ms a frame:";
        for (const Module &module : modules) {
            std::snprintf(line, sizeof line, " %s %.2f;", module.name, ms(module.count));
            list += line;
        }
        std::cout << list << std::endl;
    }
    // The commonest call paths (caller's caller > caller > function).
    std::vector<std::pair<std::uint64_t, std::array<std::uint32_t, 3>>> paths;
    for (const auto &[path, count] : p.paths) paths.emplace_back(count, path);
    std::sort(paths.rbegin(), paths.rend());
    std::cout << "[cpu-profile] commonest call paths, ms a frame (outer > caller > function):" << std::endl;
    for (std::size_t i = 0; i < paths.size() && i < 20u; ++i) {
        const auto &q = paths[i].second;
        std::snprintf(line, sizeof line, "[cpu-profile]   %6.2f  %s > %s > %s", ms(paths[i].first),
                      q[0] ? psprecomp::hex32(q[0]).c_str() : "-", q[1] ? psprecomp::hex32(q[1]).c_str() : "-",
                      psprecomp::hex32(q[2]).c_str());
        std::cout << line << std::endl;
    }
    // Samples with no chain below the dispatched function: where its ra pointed.
    std::vector<std::pair<std::uint64_t, std::pair<std::uint32_t, std::uint32_t>>> callers;
    for (const auto &[key, count] : p.top_only_callers) callers.emplace_back(count, key);
    std::sort(callers.rbegin(), callers.rend());
    list = "[cpu-profile] chain-less samples (function, guest ra, ms a frame):";
    for (std::size_t i = 0; i < callers.size() && i < 16u; ++i) {
        std::snprintf(line, sizeof line, " %s ra %s %.2f;", psprecomp::hex32(callers[i].second.first).c_str(),
                      psprecomp::hex32(callers[i].second.second).c_str(), ms(callers[i].first));
        list += line;
    }
    std::cout << list << std::endl;
    std::vector<std::pair<std::uint64_t, std::string>> calls;
    for (const auto &[name, count] : p.calls) calls.emplace_back(count, name);
    std::sort(calls.rbegin(), calls.rend());
    list = "[cpu-profile] system calls:";
    for (std::size_t i = 0; i < calls.size() && i < 12u; ++i) {
        std::snprintf(line, sizeof line, " %s %.2f;", calls[i].second.c_str(), ms(calls[i].first));
        list += line;
    }
    std::cout << list << std::endl;
}

// <prefix>_HOT_TRACE: where the game spends its time, sampled every 4 ms from
// another core, as the share of samples per guest function (the last one the
// dispatcher entered), per system call, and waiting; printed every 5 seconds.
void watch_hot() {
#if defined(__vita__)
    // The fourth core, with the sound: off the game's core and the renderer's.
    if (sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_SYSTEM) < 0)
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_2);
#endif
    State &s = state();
    std::map<std::string, int> seen;
    int samples = 0;
    std::int64_t printed = now_ms();
    std::uint64_t frames = s.frames.load();
    CpuProfile profile;
    CountWindow counting;
    BlockSamples bsamples;
    for (;;) {
        // Every millisecond while a CPU profile runs, for its samples.
        std::this_thread::sleep_for(std::chrono::milliseconds(g_profile_on.load() || g_bsample_on.load() ? 1 : 4));
#if defined(__vita__)
        portablekit::gpu::gxm::sample_stage();
#endif
        const std::int64_t now = now_ms();
        const psprecomp::Runtime *runtime = s.runtime.load();
        // (A stop and the next start can land in one tick: report first.)
        if (g_profile_stop.exchange(false)) {
            if (runtime != nullptr) runtime->set_profile_tracking(false);
            profile_report(profile, now, s.frames.load());
        }
        // (BlockSamples: see start_block_samples.)
// The counting build's window (count_instructions).
        if (const unsigned seconds = g_count_seconds.exchange(0u); seconds != 0u && !g_block_counts.empty()) {
            counting.active = true;
            counting.label = g_count_label.load();
            counting.start_ms = now;
            counting.end_ms = now + static_cast<std::int64_t>(seconds) * 1000;
            counting.start_frames = s.frames.load();
            counting.start = g_block_counts;
            std::cout << "[count] " << counting.label << ": counting for " << seconds << " s" << std::endl;
        }
        // The block-sampling build's window (start_block_samples).
        if (g_bsample_stop.exchange(false)) block_samples_report(bsamples, now, s.frames.load());
        if (g_bsample_start.exchange(false)) {
            bsamples = BlockSamples{};
            bsamples.label = g_bsample_label.load();
            bsamples.start_ms = now;
            bsamples.start_frames = s.frames.load();
            bsamples.per_block.assign(portablekit_block_count, 0u);
        }
        if (counting.active && now >= counting.end_ms) {
            counting.active = false;
            count_report(counting, now, s.frames.load());
        }
        if (g_profile_start.exchange(false)) {
            if (runtime != nullptr) runtime->set_profile_tracking(true);
            profile = CpuProfile{};
            profile.label = g_profile_label.load();
            profile.start_ms = now;
            profile.start_frames = s.frames.load();
        }
        if (runtime == nullptr || s.menu.load()) continue;
        const psprecomp::Runtime::Activity activity = psprecomp::Runtime::activity();
        const std::string call = runtime->hle_function_name(activity.hle_function);
        std::string what;
        // (Idle first: a thread blocked in a system call -- audio output, a
        // GPU sync -- leaves the call active while nothing runs. Until test
        // 197 "waiting" also took the 8 ms after each idle stretch.)
        if (s.idle_now.load()) what = "waiting";
        else if (!call.empty()) what = call.substr(call.find("::") == std::string::npos ? 0u : call.find("::") + 2u);
        else what = psprecomp::hex32(runtime->current_function());
        if (g_profile_on.load())
            profile_sample(profile, *runtime, call.empty() ? std::string() : what, call.empty() && what == "waiting");
        if (g_bsample_on.load() && !bsamples.per_block.empty()) {
            ++bsamples.samples;
            if (call.empty() && what != "waiting") {
                ++bsamples.game;
                const std::uint32_t block = runtime->current_block_;
                if (block < bsamples.per_block.size()) ++bsamples.per_block[block];
                else ++bsamples.outside;
            }
        }
        ++seen[what];
        ++samples;
        if (now - printed < 5000) continue;
        const std::uint64_t current = s.frames.load();
        std::vector<std::pair<int, std::string>> order;
        for (const auto &[name, count] : seen) order.emplace_back(count, name);
        std::sort(order.rbegin(), order.rend());
        std::ostringstream out;
        out << "[hot] " << (current - frames) * 1000 / static_cast<std::uint64_t>(now - printed) << " fps:";
        // The top 96 in tenths of a percent, then what the rest add up to (test 282: 32, and the log cut
        // the line at 400 characters, which hid over half the profile).
        int listed = 0;
        std::size_t shown = 0;
        for (; shown < order.size() && shown < 96u; ++shown) {
            const int tenths = order[shown].first * 1000 / samples;
            out << " " << order[shown].second << " " << tenths / 10 << "." << tenths % 10 << "%;";
            listed += order[shown].first;
        }
        if (shown < order.size())
            out << " and " << order.size() - shown << " more, " << (samples - listed) * 100 / samples << "% together";
        std::cout << out.str() << std::endl;
        // The dispatcher over the same 5 seconds: how often a function was
        // entered through it rather than straight from its caller, and where.
        {
            const psprecomp::Runtime::DispatchCounts d = psprecomp::Runtime::take_dispatch_counts();
            const std::uint64_t frames_here = current - frames;
            if (d.entries != 0u && frames_here != 0u) {
                std::ostringstream line;
                line << "[dispatch] " << d.entries / frames_here << " entries a frame, " << d.returns * 100u / d.entries
                     << "% of them returns (to the address in $ra); most entered (by the dispatch loops and by calls through a register), a frame:";
                for (const auto &[pc, n] : d.top)
                    line << " " << psprecomp::hex32(pc) << " " << (n + frames_here / 2u) / frames_here << ";";
                std::cout << line.str() << std::endl;
            }
            // Calls counted at chosen functions' entries (psprecomp::count_call).
            std::ostringstream calls;
            for (std::size_t slot = 0; slot < psprecomp::CountedCalls::kSlots; ++slot) {
                const std::uint32_t address = psprecomp::g_counted_calls.address[slot].load(std::memory_order_relaxed);
                const std::uint64_t n = psprecomp::g_counted_calls.calls[slot].exchange(0u, std::memory_order_relaxed);
                if (address != 0u && frames_here != 0u)
                    calls << " " << psprecomp::hex32(address) << " " << static_cast<double>(n) / static_cast<double>(frames_here)
                          << " a frame;";
            }
            if (!calls.str().empty()) std::cout << "[calls]" << calls.str() << std::endl;
            // Time with nothing to run, by what ended it (Kernel::schedule).
            std::map<std::string, double> idle;
            {
                std::lock_guard guard(s.idle_lock);
                idle.swap(s.idle_ms);
            }
            if (!idle.empty() && frames_here != 0u) {
                double total = 0.0;
                for (const auto &[cause, ms] : idle) total += ms;
                std::vector<std::pair<double, std::string>> by_cause;
                for (const auto &[cause, ms] : idle) by_cause.emplace_back(ms, cause);
                std::sort(by_cause.rbegin(), by_cause.rend());
                std::ostringstream line;
                line << "[idle] " << std::fixed << std::setprecision(2) << total / static_cast<double>(frames_here)
                     << " ms a frame with nothing to run, ended by:";
                for (const auto &[ms, cause] : by_cause)
                    line << " " << cause << " " << ms / static_cast<double>(frames_here) << ";";
                std::cout << line.str() << std::endl;
            }
        }
#if defined(__vita__)
        // The renderer's thread over the same samples.
        if (const std::string stages = portablekit::gpu::gxm::take_stage_report(); !stages.empty())
            std::cout << "[render] " << stages << std::endl;
#endif
        seen.clear();
        samples = 0;
        printed = now;
        frames = current;
    }
}

void start_thread() {
    if (hitch_trace()) std::thread(watch_hitches).detach();
    if (portablekit::env("HOT_TRACE") != nullptr) std::thread(watch_hot).detach();

    static const bool started = [] {
        std::thread(watch).detach();
        return true;
    }();
    (void)started;
}


// (test 285) A captured state for the rewrites' harness (vita/natives/d012_capture.hpp): the registers the
// hand-written side gives, then the guest RAM, to ux0:data/D012/state_<address>_<n>.bin. Written on the game
// thread, at the call, so the RAM is exactly what the function starts from. The file: "D012STAT", version 1,
// the function's address, the register count, the registers, the RAM's guest address, its length, the RAM.
void capture_state(const psprecomp::Runtime *runtime, const std::uint32_t *registers, unsigned count,
                   unsigned address) {
    static int written = 0;
    const int n = ++written;
    char path[96];
    std::snprintf(path, sizeof path, "ux0:data/D012/state_%08X_%d.bin", address, n);
    const auto &ram = runtime->memory().bytes();
    std::FILE *file = std::fopen(path, "wb");
    if (file == nullptr) {
        std::cout << "[capture] " << path << " could not be written: " << std::strerror(errno) << "\n";
        return;
    }
    const auto word = [file](std::uint32_t v) { std::fwrite(&v, 4, 1, file); };
    std::fwrite("D012STAT", 1, 8, file);
    word(1u);
    word(address);
    word(count);
    std::fwrite(registers, 4, count, file);
    word(psprecomp::GuestMemory::kPhysicalBase);
    word(static_cast<std::uint32_t>(ram.size()));
    const bool ok = std::fwrite(ram.data(), 1, ram.size(), file) == ram.size();
    std::fclose(file);
    std::cout << "[capture] " << (ok ? "written: " : "FAILED: ") << path << " (" << ram.size() / 1024u / 1024u
              << " MiB of RAM)" << std::endl;
}
} // namespace

void note_frame() {
    if (!enabled()) return;
    State &s = state();
    s.last_frame_ms.store(now_ms());
    const std::uint64_t frame = s.frames.fetch_add(1u);
    if (frame == 0u) start_thread();
    static const bool hle_times = std::getenv("PSPRECOMP_HLE_TIMES") != nullptr;
#if !defined(__vita__)
    static const char *const block_counts_out = std::getenv("PSPRECOMP_BLOCK_COUNTS_OUT");
    if (block_counts_out != nullptr && frame % 300u == 299u) ::psprecomp::write_block_counts(block_counts_out);
#endif
    if (hle_times && frame % 150u == 149u) {
        if (const psprecomp::Runtime *runtime = s.runtime.load()) {
            const auto times = runtime->take_hle_times();
            std::uint64_t total = 0;
            for (const auto &t : times) total += t.microseconds;
            std::ostringstream out;
            out << "[hle-time] " << total / 150u / 1000.0 << " ms a frame in system calls:";
            for (std::size_t i = 0; i < times.size() && i < 8u; ++i)
                out << " " << times[i].name.substr(times[i].name.find("::") == std::string::npos ? 0u : times[i].name.find("::") + 2u)
                    << " " << times[i].microseconds / 150u / 1000.0 << " (x" << times[i].calls / 150u << ");";
            std::cout << out.str() << std::endl;

        }
    }
    static const bool threads = portablekit::env("THREAD_TRACE") != nullptr;
    if (threads && frame % 30u == 29u) {
        std::ostringstream out;
        out << "[threads]";
        kernel().brief_state(out);
        // The system calls the game made most over that second
        // (PSPRECOMP_HLE_HISTOGRAM counts them).
        if (const psprecomp::Runtime *runtime = s.runtime.load()) {
            static std::map<std::string, std::uint64_t> before;
            std::vector<std::pair<std::uint64_t, std::string>> made;
            for (const auto &[key, count] : runtime->hle_histogram()) {
                std::uint64_t &seen = before[key];
                if (count > seen) made.emplace_back(count - seen, key);
                seen = count;
            }
            std::sort(made.rbegin(), made.rend());
            if (!made.empty()) out << " | calls:";
            for (std::size_t i = 0; i < made.size() && i < 10u; ++i) {
                const std::string &key = made[i].second;
                const std::size_t colon = key.find(':');
                const std::string library = key.substr(0, colon);
                const auto nid = static_cast<std::uint32_t>(std::strtoul(key.substr(colon + 1u).c_str(), nullptr, 16));
                out << " " << runtime->nids().resolve(library, nid).value_or(key) << " x" << made[i].first;
            }
        }
        std::cout << out.str() << std::endl;
    }
}

void note_menu(bool open) {
    if (!enabled()) return;
    State &s = state();
    s.menu.store(open);
    s.last_frame_ms.store(now_ms());
}

void note_pad(std::uint32_t buttons) {
    if (!enabled()) return;
    State &s = state();
    if (s.last_pad.exchange(buttons) == buttons) return;
    const std::uint64_t index = s.pads.load();
    const std::size_t slot = static_cast<std::size_t>(index % kPadHistory);
    s.pad[slot].store(buttons);
    s.pad_ms[slot].store(now_ms());
    s.pads.store(index + 1u);
}

void set_stalled_pump(std::function<void()> pump) { state().pump = std::move(pump); }

void set_runtime(const psprecomp::Runtime &runtime) { state().runtime.store(&runtime); }

void idle_ended(std::chrono::steady_clock::duration took, const char *cause) {
    State &s = state();
    s.idle_now.store(false);
    const double ms = std::chrono::duration<double, std::milli>(took).count();
    std::lock_guard guard(s.idle_lock);
    s.idle_ms[cause] += ms;
}

void idle(const Kernel &kernel) {
    State &s = state();
    s.idle_now.store(true);
    if (!enabled()) return;
    const std::int64_t now = now_ms();
    s.last_idle_ms.store(now);
    const std::int64_t stalled = stalled_ms(s, now);
    if (hitch_trace() && stalled >= 300 && s.frames.load() != s.idle_traced_frames) {
        s.idle_traced_frames = s.frames.load();
        std::ostringstream out;
        out << "[hitch] every thread waiting, " << stalled << " ms after the last frame:";
        kernel.brief_state(out);
        std::cout << out.str() << std::endl;
    }
    if (stalled < stall_limit_ms()) return;
    if (s.pump && now - s.pumped_ms >= 100) {
        s.pumped_ms = now;
        s.pump();
    }
    const std::uint64_t frames = s.frames.load();
    if (frames == s.dumped_frames && now - s.dumped_ms < kRepeatMs) return;
    s.dumped_frames = frames;
    s.dumped_ms = now;
    std::ostringstream out;
    out << "[stall] no frame for " << stalled / 1000.0 << " s after " << frames
        << " frames, and no guest thread can run. The emulated PSP:\n";
    kernel.dump_state(out);
    out << pad_history(s, now) << "\n";
    std::cerr << out.str() << std::flush;
}

void register_block_table(std::uint32_t count, const std::uint8_t *lengths, const std::uint8_t *corpus,
                          const std::uint32_t *addresses, const char *const *corpora, std::uint32_t corpus_count) {
    portablekit_block_count = count;
    portablekit_block_lengths = lengths;
    portablekit_block_corpus = corpus;
    portablekit_block_addresses = addresses;
    portablekit_block_corpora = corpora;
    portablekit_block_corpus_count = corpus_count;
}

void setup_block_counting(psprecomp::Runtime &runtime) {
    if (portablekit_block_count == 0u) {
        std::cout << "[count] not a counting build (no block table)" << std::endl;
        return;
    }
    g_block_counts.assign(portablekit_block_count, 0u);
    runtime.block_counts_ = g_block_counts.data();
    std::cout << "[count] counting build: " << portablekit_block_count << " block counters, from "
              << static_cast<const void *>(runtime.block_counts_) << std::endl;
}

// A block-sampling build registers the same table but has no counters in
// its code (count_blocks.py --sample): counting there gives only zeros.
bool g_block_sampling = false;
void mark_block_sampling() { g_block_sampling = true; }

bool counting_build() { return !g_block_counts.empty() && !g_block_sampling; }

void count_instructions(const char *label, unsigned seconds) {
    g_count_label = label;
    g_count_seconds = seconds;
}

void start_block_samples(const char *label) {
    if (portablekit_block_count == 0u) return;  // (not a sampling build)
    g_bsample_label = label;
    g_bsample_start = true;
    g_bsample_on = true;
}

void stop_block_samples() {
    if (!g_bsample_on.exchange(false)) return;
    g_bsample_stop = true;
}

void start_cpu_profile(const char *label) {
    g_profile_label = label;
    g_profile_start = true;
    g_profile_on = true;
}

void stop_cpu_profile() {
    g_profile_on = false;
    g_profile_stop = true;
}

} // namespace portablekit::stall_watchdog

namespace portablekit::stall_watchdog {
std::string recent_activity(std::int64_t window_ms) { return summarize_recent(window_ms); }
}  // namespace portablekit::stall_watchdog

namespace portablekit::stall_watchdog {
void request_snapshot() {
    if (g_snap_busy.exchange(true)) return;
    const psprecomp::Runtime *runtime = state().runtime.load();
    if (runtime == nullptr) {
        g_snap_busy.store(false);
        return;
    }
    std::thread([runtime] {
        take_snapshot(runtime);
        g_snap_busy.store(false);
    }).detach();
}
}  // namespace portablekit::stall_watchdog

// (test 285) d012_capture.hpp's entry point: the runtime the watchdog holds.
extern "C" void d012_capture_state(const std::uint32_t *registers, unsigned count, unsigned address) {
    using namespace portablekit::stall_watchdog;
    if (const psprecomp::Runtime *runtime = state().runtime.load()) capture_state(runtime, registers, count, address);
}

// (test 297) The same capture for overlay modules, which import nothing: the runtime passes the context on
// (CorpusHostApi::capture_state; vita/apply_capture.py places the call at a listed function's entry). Which
// calls are written is decided here: each address's calls are counted per scene (the count starts again after
// two seconds without a call: a loading screen or a menu between the world map and a battle), and calls 1000
// and 3000 of each scene are captured (roughly 7 and 20 s into the map, 17 and 50 s into a battle), at most
// six files a run: the world map and a battle in one test.
extern "C" void d012_capture_context(const psprecomp::AllegrexContext *ctx, unsigned address) {
    struct Count {
        unsigned calls = 0;
        std::chrono::steady_clock::time_point last{};
    };
    static std::map<unsigned, Count> counts;
    static unsigned written = 0;
    const auto now = std::chrono::steady_clock::now();
    Count &c = counts[address];
    if (c.calls != 0u && now - c.last > std::chrono::seconds(2)) c.calls = 0;
    c.last = now;
    const unsigned n = ++c.calls;
    if ((n != 1000u && n != 3000u) || written >= 6u) return;
    ++written;
    // The registers in d012_capture.hpp's order: gpr[32], hi, lo, pc, fpr[32], fcr31, vfpu[128], vfpu_ctrl[16].
    std::uint32_t w[32u + 3u + 32u + 1u + 128u + 16u];
    unsigned k = 0;
    for (const std::uint32_t r : ctx->gpr) w[k++] = r;
    w[k++] = ctx->hi;
    w[k++] = ctx->lo;
    w[k++] = address;
    for (const float f : ctx->fpr) w[k++] = std::bit_cast<std::uint32_t>(f);
    w[k++] = ctx->fcr31;
    for (const float f : ctx->vfpu) w[k++] = std::bit_cast<std::uint32_t>(f);
    for (const std::uint32_t r : ctx->vfpu_ctrl) w[k++] = r;
    std::cout << "[capture] 0x" << std::hex << address << std::dec << ", call " << n << " of this scene\n";
    d012_capture_state(w, k, address);
}
