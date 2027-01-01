#pragma once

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
// The paused menu opened (true) or closed; no frames come meanwhile.
void note_menu(bool open);
// A pad sample handed to the game.
void note_pad(std::uint32_t buttons);
// The scheduler found nothing to run. On the main thread.
void idle(const Kernel &kernel);
// Called from idle() about ten times a second while a stall lasts: the
// window's events are otherwise only read when the game flips, so a stalled
// game would ignore closing the window and SIGTERM (which SDL turns into a
// quit event). Set once by whoever owns the window.
void set_stalled_pump(std::function<void()> pump);

// The runtime whose emulation thread the report describes (its context and
// HLE names). Set once, by the kernel's install.
void set_runtime(const psprecomp::Runtime &runtime);

} // namespace portablekit::stall_watchdog
