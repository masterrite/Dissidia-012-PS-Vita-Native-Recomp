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
// (vita/natives/d012_native_089B1994.hpp), flipped every report so they are measured in alternating
// windows (test 222).
extern "C" int d012_prefetch_on;
extern "C" int d012_fast_on;
// (test 229) The fast paths one at a time, the windows in turn: none, the single key + the volume loop's
// prefetch, none, the slerp + the prefetch (bit 0 the single key, 1 the slerp, 2 the prefetch); and how
// often the animation paths are reached and why they decline (d012_native_089B1994.hpp's count()).
extern "C" int d012_fast_mask;
extern "C" unsigned int d012_anim_counts[8];
extern "C" {
int d012_prefetch_on = 1;
int d012_fast_on = 0;
int d012_fast_mask = 0;
unsigned int d012_anim_counts[8];
}
namespace {
constexpr int kFastMasks[4] = {0, 1 | 4, 0, 2 | 4};
int g_fast_phase = 0;
const char *fast_label(int mask) {
    return mask == 0 ? "none" : mask == (1 | 4) ? "single key + volume prefetch" : mask == (2 | 4) ? "slerp + volume prefetch" : "?";
}
}  // namespace
// The hand-written functions' switch (Engine settings; port-src's d012_camera.cpp), flipped every report
// (test 224): the whole hand-written 0x089B1994 against the generated code, in alternating windows.
namespace d012 {
extern std::atomic<bool> g_natives_on;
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
                      "[anim] a frame: %.0f channels; single key taken %.0f, declined: not one plain key %.0f, weight "
                      "below 1 %.0f, kind 73/74 %.0f, prefixes %.0f; slerps %.0f, taken %.0f; fast paths %s\n",
                      n[0] / f, n[1] / f, n[2] / f, n[3] / f, n[4] / f, n[5] / f, n[6] / f, n[7] / f, fast_label(fast));
        std::cerr << line;
        for (auto &x : d012_anim_counts) x = 0;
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
    g_fast_phase = (g_fast_phase + 1) & 3;   // the next window's paths
    d012_fast_mask = kFastMasks[g_fast_phase];
    d012_fast_on = d012_fast_mask != 0 ? 1 : 0;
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
