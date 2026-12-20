// The performance counters on the game thread's core (test 212): see pmu.hpp.
#include "bench/pmu.hpp"

#if defined(D012_HAS_PMU)
#include <psp2/vshbridge.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <iostream>

// The animation prefetch's switch (on: test 217 measured it) and the hand-written channel paths' switch
// (vita/natives/d012_native_089B1994.hpp). Tests 222-269 flipped them every report to measure them in
// alternating windows; test 270 keeps them fixed (below).
extern "C" int d012_prefetch_on;
extern "C" int d012_fast_on;
// The paths' mask (bit 0 the old single key, 1 the old slerp, 2 the volume prefetch, 3 the evaluation by
// hand) and how often the animation paths are reached and taken (d012_native_089B1994.hpp's count()).
extern "C" int d012_fast_mask;
extern "C" unsigned int d012_anim_counts[8];
extern "C" unsigned int d012_split_counts[6];   // (test 279: d012_split.hpp's)
extern "C" unsigned int d012_bypass_counts[8];   // (test 284: d012_matrix_bypass.hpp's)
extern "C" unsigned int d012_collision_counts[6];   // (test 297: d012_native_collision.hpp's)
extern "C" const void *d012_bypass_switch;
extern "C" {
unsigned int d012_split_counts[6];
unsigned int d012_bypass_counts[8];
unsigned int d012_collision_counts[6];
const void *d012_bypass_switch;
int d012_prefetch_on = 1;
int d012_fast_on = 1;
int d012_fast_mask = 8 | 4;   // (test 270) fixed: 0x089B1994's evaluation by hand and the volume prefetch, always
unsigned int d012_anim_counts[8];
}
namespace {
// (tests 251-269 alternated the generated evaluation and the one by hand every window; test 270 keeps the one
// by hand on, bit 3, with the volume loop's prefetch, bit 2; the old single-key and slerp paths, bits 0 and 1, off.)
const char *fast_label(int mask) {
    return mask == 4 ? "generated evaluation" : mask == (8 | 4) ? "evaluation by hand" : "?";
}
}  // namespace
// The hand-written functions' switch (Engine settings; port-src's d012_camera.cpp).
namespace d012 {
extern std::atomic<bool> g_natives_on;
extern std::atomic<bool> g_model_bypass_on;
}

// The plugin's system call (libD012Pmu_stub_weak: a weak import, called only once the plugin
// has been found loaded). Command 1 starts the counters with six events packed in a and b; 7 says
// the protocol's version; 8 latches this core's values, 9 and 10 return 16-bit pieces of a latched
// value and of a slot's figure (pmu_plugin/main.c).
extern "C" int d012PmuControl(unsigned int command, unsigned int a, unsigned int b);

namespace portablekit::pmu {
namespace {
// Cortex-A9 Technical Reference Manual, the PMU events.
constexpr unsigned int kEvents[6] = {
    0x68u,  // instructions (out of the renaming stage)
    0x61u,  // stall cycles: data cache
    0x10u,  // branches mispredicted (counter 2: the per-function slots read counters 0-2; test 218)
    0x83u,  // stall cycles: data-side main TLB miss
    0x82u,  // stall cycles: instruction-side main TLB miss
    0x60u,  // stall cycles: instruction cache
};
struct Sample {
    unsigned int core = 0, cycles = 0, counter[6]{};
};
bool g_tried = false, g_available = false;
// Per-function slots (test 215; vita/apply_pmu_bracket.py wraps the functions): the plugin adds up
// each slot's cycles, instructions and stall cycles in 64 bits; the guest address names the slot.
constexpr unsigned int kSlots = 16u;
unsigned int g_slot_address[kSlots]{};
Sample g_last;
std::uint64_t g_frames = 0, g_cycles = 0, g_events[6]{};
std::chrono::steady_clock::time_point g_report;

// One reading of this core's counters (test 228): the plugin latches the eight values at once and
// hands them out in 16-bit pieces. Until test 227 they came back whole, and a value of 2^31 or more
// is a negative system-call result, which arrived mangled: the per-window [pmu] figures were wrong
// (the long averages were right: the differences telescoped). False when the thread moved to
// another core meanwhile.
bool read(Sample &out) {
    const int core = d012PmuControl(8u, 0u, 0u);
    if (core < 0 || core > 3) return false;
    const auto value = [core](unsigned int which) {
        const auto piece = [&](unsigned int half) {
            return static_cast<unsigned int>(d012PmuControl(9u, static_cast<unsigned int>(core), which | half << 4)) & 0xFFFFu;
        };
        return piece(0u) | piece(1u) << 16;
    };
    out.core = value(7u);
    out.cycles = value(6u);
    for (unsigned int i = 0; i < 6u; ++i) out.counter[i] = value(i);
    return out.core == static_cast<unsigned int>(core) && d012PmuControl(8u, 0u, 0u) == core;
}

bool start_here() {
    const unsigned int low = kEvents[0] | kEvents[1] << 8 | kEvents[2] << 16 | kEvents[3] << 24;
    const unsigned int high = kEvents[4] | kEvents[5] << 8;
    return d012PmuControl(1u, low, high) >= 0 && read(g_last);
}
}  // namespace

void on_game_flip() {
    if (!g_tried) {
        g_tried = true;
        int search[2]{};
        const bool loaded = _vshKernelSearchModuleByName("d012_pmu", search) >= 0;
        const bool current = loaded && d012PmuControl(7u, 0u, 0u) == 2;   // (test 228's protocol)
        g_available = current && start_here();
        std::cerr << (g_available ? "[pmu] d012_pmu.skprx found: the game core's counters, a line every 5 s\n"
                      : loaded && !current
                          ? "[pmu] d012_pmu.skprx is an older version: copy test 228's to ur0:tai/ and reboot\n"
                          : "[pmu] d012_pmu.skprx not loaded (or not answering): no performance counters\n");
        g_report = std::chrono::steady_clock::now();
        return;
    }
    if (!g_available) return;
    Sample now;
    if (!read(now)) return;          // (moved while reading: this frame is not counted)
    if (now.core != g_last.core) {  // the thread moved: this core's counters start now
        start_here();
        return;
    }
    ++g_frames;
    g_cycles += static_cast<std::uint32_t>(now.cycles - g_last.cycles);  // (32-bit counters: wrap)
    for (int i = 0; i < 6; ++i) g_events[i] += static_cast<std::uint32_t>(now.counter[i] - g_last.counter[i]);
    g_last = now;
    const auto t = std::chrono::steady_clock::now();
    if (t - g_report < std::chrono::seconds(5) || g_frames == 0) return;
    g_report = t;
    const double f = static_cast<double>(g_frames), c = static_cast<double>(g_cycles);
    const auto pct = [&](int i) { return c > 0.0 ? 100.0 * static_cast<double>(g_events[i]) / c : 0.0; };
    char line[320];
    std::snprintf(line, sizeof line,
                  "[pmu] core %u, %llu frames: a frame %.2f M cycles, %.2f M instructions (IPC %.2f); "
                  "stalled: data cache %.1f%%, instruction cache %.1f%%, data TLB %.1f%%, instruction TLB %.1f%%; "
                  "%.0fk branches mispredicted a frame\n",
                  now.core, static_cast<unsigned long long>(g_frames), c / f / 1e6, g_events[0] / f / 1e6,
                  c > 0.0 ? static_cast<double>(g_events[0]) / c : 0.0, pct(1), pct(5), pct(3), pct(4),
                  g_events[2] / f / 1e3);
    std::cerr << line;
    const int fast = d012_fast_mask;   // (the state during the window just measured)
    {
        const unsigned int *n = d012_anim_counts;
        std::snprintf(line, sizeof line,
                      "[anim] a frame: %.0f channels evaluated; by hand %.0f, declined %.0f; fast paths %s\n",
                      n[0] / f, n[1] / f, n[2] / f, fast_label(fast));
        std::cerr << line;
        for (auto &x : d012_anim_counts) x = 0;
    }
    {   // (test 279) 0x089B1994's channels shared with the worker on core 3 ("Second core: animation")
        unsigned int n[6];
        for (int i = 0; i < 6; ++i) n[i] = __atomic_exchange_n(&d012_split_counts[i], 0u, __ATOMIC_RELAXED);
        std::snprintf(line, sizeof line,
                      "[split] a frame: %.1f calls shared (%.1f groups, %.1f by the worker); in order: %.1f a channel "
                      "could call out, %.1f a channel's type, %.1f too small\n",
                      n[0] / f, n[1] / f, n[2] / f, n[3] / f, n[4] / f, n[5] / f);
        std::cerr << line;
    }
    {   // (test 284) "Bypass: model matrices": what the game's side did (d012_matrix_bypass.hpp)
        unsigned int n[8];
        for (int i = 0; i < 8; ++i) n[i] = __atomic_exchange_n(&d012_bypass_counts[i], 0u, __ATOMIC_RELAXED);
        char bypass[512];
        std::snprintf(bypass, sizeof bypass,
                      "[bypass] switch %s; a frame: bone blocks %.1f as floats, %.1f commands (switch off), %.1f "
                      "commands (address), %.1f in sub-lists; world blocks %.1f as floats, %.1f commands (switch "
                      "off), %.1f commands (address); the switch the game's code reads %s the menu's (%p, %p)\n",
                      d012::g_model_bypass_on.load() ? "on" : "off", n[0] / f, n[1] / f, n[2] / f, n[3] / f,
                      n[4] / f, n[5] / f, n[6] / f,
                      d012_bypass_switch == nullptr ? "(not seen yet)"
                      : d012_bypass_switch == static_cast<const void *>(&d012::g_model_bypass_on) ? "is" : "IS NOT",
                      d012_bypass_switch, static_cast<const void *>(&d012::g_model_bypass_on));
        std::cerr << bypass;
    }
    {   // (test 297) Collision queries: how many have a callback, which the hand-written code hands back
        unsigned int n[6];
        for (int i = 0; i < 6; ++i) n[i] = __atomic_exchange_n(&d012_collision_counts[i], 0u, __ATOMIC_RELAXED);
        std::snprintf(line, sizeof line,
                      "[collision] a frame (calls, of them with a callback): ray 0x0889BEB0 %.1f, %.1f; sphere "
                      "0x0889C708 %.1f, %.1f; moving sphere 0x0889CF04 %.1f, %.1f\n",
                      n[0] / f, n[1] / f, n[2] / f, n[3] / f, n[4] / f, n[5] / f);
        std::cerr << line;
    }
    for (unsigned int k = 0; k < kSlots; ++k) {
        if (g_slot_address[k] == 0u) continue;
        const auto figure = [k](unsigned int which) {   // (16-bit pieces, test 228)
            std::uint64_t value = 0;
            for (unsigned int piece = 0; piece < 4u; ++piece)
                value |= static_cast<std::uint64_t>(static_cast<unsigned int>(d012PmuControl(10u, k, which | piece << 4)) & 0xFFFFu)
                         << (16u * piece);
            return value;
        };
        const auto total = [&](unsigned int i) { return figure(i); };
        const double cycles = static_cast<double>(total(0u)), calls = static_cast<double>(figure(8u));
        if (cycles <= 0.0 || calls <= 0.0) continue;
        std::snprintf(line, sizeof line,
                      "[pmu-fn] 0x%08X: %.1f calls a frame, %.1f%% of the frame's cycles (with what it calls), "
                      "IPC %.2f; stalled: data cache %.1f%%; %.1f branches mispredicted a call (%.2f%% of its "
                      "instructions); a call %.0f cycles, %.0f of them data stalls, %.0f instructions; fast paths %s\n",
                      g_slot_address[k], calls / f, c > 0.0 ? 100.0 * cycles / c : 0.0,
                      static_cast<double>(total(1u)) / cycles, 100.0 * static_cast<double>(total(2u)) / cycles,
                      static_cast<double>(total(3u)) / calls,
                      total(1u) > 0u ? 100.0 * static_cast<double>(total(3u)) / static_cast<double>(total(1u)) : 0.0,
                      cycles / calls,
                      static_cast<double>(total(2u)) / calls, static_cast<double>(total(1u)) / calls,
                      fast_label(fast));
        std::cerr << line;
    }
    d012PmuControl(6u, 0u, 0u);
    g_frames = g_cycles = 0;
    for (auto &e : g_events) e = 0;
}
}  // namespace portablekit::pmu

// The wrapped functions' begin and end (weak in the generated code: absent elsewhere).
extern "C" void d012_pmu_begin(unsigned int slot, unsigned int address) {
    if (!portablekit::pmu::g_available || slot >= portablekit::pmu::kSlots) return;
    portablekit::pmu::g_slot_address[slot] = address;
    d012PmuControl(3u, slot, 0u);
}
extern "C" void d012_pmu_end(unsigned int slot) {
    if (portablekit::pmu::g_available && slot < portablekit::pmu::kSlots) d012PmuControl(4u, slot, 0u);
}

#elif defined(__vita__)
namespace portablekit::pmu {
void on_game_flip() {}  // (built without the plugin's stub library)
}  // namespace portablekit::pmu
#endif
