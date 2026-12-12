#pragma once

#include <string>
#include <chrono>

#include <cstdint>
#include <functional>

namespace psprecomp {
class Runtime;
}

namespace portablekit {
class Kernel;
}

// The stall watchdog: when the game has shown no new frame for five seconds
// outside the paused menu, says what the emulated PSP is doing, on stderr
// and flushed, since a stalled game on a handheld cannot be attached to.
//
// - From the scheduler's idle loop, which is where the main thread waits
//   when every guest thread is blocked: every thread's state, what it waits
//   for, its pc and ra, the objects waited on, the clock and the pacing
//   (Kernel::dump_state). Once when the stall is noticed and again every 30
//   seconds while it lasts.
// - From a thread of its own, for a stall anywhere else: how long since the
//   last frame, when the scheduler last went idle, and the last pad words
//   handed to the game. Then where the emulation thread is: the guest thread
//   it runs, the function last dispatched, pc and ra, the HLE call it is
//   inside if any, and from its counts over the last second (HLE calls,
//   starvation boundaries) whether it is stuck in the port's handling of a
//   call, looping through calls, or looping in the game's code without any
//   (psprecomp::Runtime::activity(); a few relaxed stores per HLE call while
//   the game runs, nothing written unless it stalls).
//
// <prefix>_STALL_WATCHDOG=0 turns it off; =N waits N seconds instead of five.
namespace portablekit::stall_watchdog {

// The game flipped its framebuffer.
void note_frame();
// What the game core was doing in the last `window_ms` (sampled every 50 ms): the largest shares, as
// the [hitch] lines give them (test 218; the audio's "ran dry" line).
std::string recent_activity(std::int64_t window_ms);
// A snapshot of the game's user memory to ux0:data/D012/snap_<n>.bin, in a thread of its own (a tap in
// the touch screen's upper right corner; tests 225, 227, 231). Ignored while one is being written.
void request_snapshot();
// The paused menu opened (true) or closed; no frames come meanwhile.
void note_menu(bool open);
// A pad sample handed to the game.
void note_pad(std::uint32_t buttons);
// The scheduler found nothing to run. On the main thread.
void idle(const Kernel &kernel);
// The end of a stretch with nothing to run, its length and what ended it ("an
// interrupt", or what the thread made ready had waited for: "vblank", "host",
// "delay", "sema"...): the [idle] line and the [hot] lines' "waiting".
void idle_ended(std::chrono::steady_clock::duration took, const char *cause);

// Called from idle() about ten times a second while a stall lasts: the
// window's events are otherwise only read when the game flips, so a stalled
// game would ignore closing the window and SIGTERM (which SDL turns into a
// quit event). Set once by whoever owns the window.
void set_stalled_pump(std::function<void()> pump);

// The runtime whose emulation thread the report describes (its context and
// HLE names). Set once, by the kernel's install.
void set_runtime(const psprecomp::Runtime &runtime);

// A CPU profile of the guest's call chains (CorpusRuntime::profile_stack_),
// sampled every millisecond from the fourth core between these two calls;
// stopping prints the report ([cpu-profile] lines): each function's time
// with everything it called (inclusive) and on its own (self), in ms per
// frame, the commonest three-level call paths, the guest return address of
// samples that knew only the dispatched function, and system calls and
// waiting apart. Any thread may call these.
// `label` names the run in the report (a string that outlives it).
void start_cpu_profile(const char *label);
void stop_cpu_profile();

// The counting build (vita/perf/count_blocks.py): sets up the block
// counters if the program has the block table, else does nothing.
void setup_block_counting(psprecomp::Runtime &runtime);
// The block-sampling build's table marks itself so (counting_build() is then false).
void mark_block_sampling();
// The block table's own registration, as the program starts (the table file
// count_blocks.py writes calls it).
void register_block_table(std::uint32_t count, const std::uint8_t *lengths, const std::uint8_t *corpus,
                          const std::uint32_t *addresses, const char *const *corpora, std::uint32_t corpus_count);
[[nodiscard]] bool counting_build();
// Counts the guest instructions run over the next `seconds`, then reports
// them ([count] lines: a frame, by code, the busiest blocks) and saves the
// counts beside the log (block_counts_<n>.bin, one 32-bit count a block).
void count_instructions(const char *label, unsigned seconds);
// The block-sampling build (count_blocks.py --sample): between these two
// calls, the block game code is in (CorpusRuntime::current_block_), sampled
// every millisecond; stopping reports the busiest blocks ([block-samples]
// lines) and saves every block's samples beside the log
// (block_samples_<n>.bin, one 32-bit count a block). Nothing in other builds.
void start_block_samples(const char *label);
void stop_block_samples();

} // namespace portablekit::stall_watchdog
