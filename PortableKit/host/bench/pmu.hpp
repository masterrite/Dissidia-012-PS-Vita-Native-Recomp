#pragma once
// The Cortex-A9's performance counters on the game thread's core (test 212), through the kernel
// plugin d012_pmu.skprx (port-src/port/vita/pmu_plugin): what the game core's cycles go to --
// instructions, stalls on the data and instruction caches and on the TLBs, mispredicted branches.
// Read once a frame, at the guest's flip; a [pmu] line every 5 s. Without the plugin (or on
// other platforms) nothing happens.
namespace portablekit::pmu {
#if defined(__vita__)
void on_game_flip();
#else
inline void on_game_flip() {}
#endif
}  // namespace portablekit::pmu
