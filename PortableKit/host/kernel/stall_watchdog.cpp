#include "kernel/stall_watchdog.hpp"

#include "hle/hle_common.hpp"
#include "kernel/kernel.hpp"
#include "profile.hpp"
#include "psprecomp/common.hpp"
#include "psprecomp/runtime.hpp"

#include <array>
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
#include <mutex>
#include <sstream>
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
    // The watchdog thread's.
    std::int64_t reported_ms{0};
    std::uint64_t reported_frames{~0ull};
    std::uint64_t examined_frames{~0ull};   // the stall d012_stall_report was last called for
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

// A port's report on a stall (weak: none unless the port defines it). On the watchdog thread; it may read
// guest memory while the stuck thread runs.
extern "C" [[gnu::weak]] void d012_stall_report(unsigned dispatched_pc);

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
        // The port's own look at the stuck state, once a stall (d012_heap_overflow.cpp: broken heap lists).
        if (d012_stall_report != nullptr && frames != s.examined_frames) {
            s.examined_frames = frames;
            d012_stall_report(psprecomp::runtime_dispatch_pc());
        }
    }
}

void start_thread() {
    static const bool started = [] {
        std::thread(watch).detach();
        return true;
    }();
    (void)started;
}

} // namespace

void note_frame() {
    if (!enabled()) return;
    State &s = state();
    s.last_frame_ms.store(now_ms());
    const std::uint64_t frame = s.frames.fetch_add(1u);
    if (frame == 0u) start_thread();
#if !defined(__vita__)
    static const char *const block_counts_out = std::getenv("PSPRECOMP_BLOCK_COUNTS_OUT");
    if (block_counts_out != nullptr && frame % 300u == 299u) ::psprecomp::write_block_counts(block_counts_out);
#endif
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

void idle(const Kernel &kernel) {
    State &s = state();
    if (!enabled()) return;
    const std::int64_t now = now_ms();
    s.last_idle_ms.store(now);
    const std::int64_t stalled = stalled_ms(s, now);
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

} // namespace portablekit::stall_watchdog
