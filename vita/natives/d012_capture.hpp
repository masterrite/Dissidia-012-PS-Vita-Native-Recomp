// Captured states for the rewrites' harness (plan.md: "skip work only where your harness proves results stay
// bit-exact"; test 285).
//
// A function's subtree is checked on real data: at one call of the function the game thread writes the whole
// machine state as it enters -- the registers (GPRs, FPU, VFPU and its control registers) and the guest RAM --
// to ux0:data/D012/state_<address>_<n>.bin, then lets the call go on. On the PC, the difftest tool
// (PortableKit/tools/difftest, --state FILE) runs the function from that state in the generated code and in
// the build with the rewrite, and compares every call, register and RAM byte.
//
// The writing itself is PortableKit's (stall_watchdog.cpp: d012_capture_state, which holds the runtime and
// its memory); this file only decides when. The capture stops the game for the time the file takes to write
// (about a second for the RAM): a capture build is for capturing, not for measuring.
#pragma once

#include "psprecomp/allegrex_context.hpp"

#include <cstdint>

// (PortableKit/host/kernel/stall_watchdog.cpp; weak, so the tests and the difftest, which link no port, see null)
extern "C" [[gnu::weak]] void d012_capture_state(const std::uint32_t *registers, unsigned count, unsigned address);

namespace d012::capture {

// The registers in the file's order (difftest reads them back in the same one): gpr[32], hi, lo, pc,
// fpr[32] (bits), fcr31, vfpu[128] (bits), vfpu_ctrl[16]: 212 words.
inline constexpr unsigned kWords = 32u + 3u + 32u + 1u + 128u + 16u;

inline void write(const psprecomp::AllegrexContext &ctx, std::uint32_t address) {
    if (d012_capture_state == nullptr) return;
    std::uint32_t w[kWords];
    unsigned n = 0;
    for (const std::uint32_t r : ctx.gpr) w[n++] = r;
    w[n++] = ctx.hi;
    w[n++] = ctx.lo;
    w[n++] = address;
    for (const float f : ctx.fpr) w[n++] = std::bit_cast<std::uint32_t>(f);
    w[n++] = ctx.fcr31;
    for (const float f : ctx.vfpu) w[n++] = std::bit_cast<std::uint32_t>(f);
    for (const std::uint32_t c : ctx.vfpu_ctrl) w[n++] = c;
    d012_capture_state(w, n, address);
}

// The calls captured: the function's call numbers `first` and `first + 1` (two in a row, so the second
// starts from what the first left), counted from the start.
template <std::uint32_t Address, unsigned First>
inline void at_calls(const psprecomp::AllegrexContext &ctx) {
    static unsigned calls = 0;
    const unsigned n = ++calls;
    if (n == First || n == First + 1u) write(ctx, Address);
}

} // namespace d012::capture
