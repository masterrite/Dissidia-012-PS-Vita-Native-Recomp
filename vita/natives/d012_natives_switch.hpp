// The hand-written functions always run in the game. The tests build with D012_NATIVES_SWITCH, to run the generated code
// in their place and compare.
#pragma once

#include <atomic>

namespace d012 {
#if defined(D012_NATIVES_SWITCH)
extern std::atomic<bool> g_natives_on;
[[nodiscard]] inline bool natives_on() noexcept { return g_natives_on.load(std::memory_order_relaxed); }
#else
[[nodiscard]] constexpr bool natives_on() noexcept { return true; }
#endif
}  // namespace d012
