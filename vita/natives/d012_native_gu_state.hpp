// 0x089A12FC by hand: the graphics library's state setter, which writes one GE command into the display list
// for a state number. Its own work is a few instructions, but the recompiler made each case of its jump table
// a separate unit, so every call went out through the runtime's dispatcher and back (about 900 times a frame
// on the map).
//
// 0x089A12FC(a0 = context, a1 = state number, a2 = value). In the context: +8 is the list's write pointer;
// +160/+164 the screen width and height (case 2, off); +168 case 2's flag; +172/+176/+180/+184 the region's
// x0, y0, x1, y1 (case 2, on); +228/+232/+236 case 21's flag and two values. The jump table at 0x089D18F4 is
// read from memory the way the game reads it; a target this file doesn't know is declined without writing.
//
// Callers see the same results as with the generated code: memory (list words and context fields), v0 and v1.
// Callee-saved registers are untouched; other caller-saved registers are scratch, as `difftest --abi` treats
// them.
#pragma once
#include "d012_natives_switch.hpp"

#include "psprecomp/corpus_abi.hpp"

#include <atomic>
#include <cstdint>

namespace d012 {


namespace gu {

struct Ram {
    psprecomp::AotFastView &m;
    [[nodiscard]] std::uint32_t u32(std::uint32_t base, std::int32_t offset) const noexcept {
        return psprecomp::aot_at_load32(psprecomp::aot_host(m.ram_base(), base), offset);
    }
    void w32(std::uint32_t base, std::int32_t offset, std::uint32_t value) const noexcept {
        psprecomp::aot_at_store32(psprecomp::aot_host(m.ram_base(), base), offset, value);
    }
};

// Cases that write a single command with the value OR'd into it: the table target and the command.
struct Simple {
    std::uint32_t target, command;
};
inline constexpr Simple kSimple[] = {
    {0x089A1324u, 0x22u}, {0x089A1340u, 0x23u}, {0x089A13E4u, 0x24u}, {0x089A13F0u, 0x21u}, {0x089A13FCu, 0x1Du},
    {0x089A1408u, 0x20u}, {0x089A1414u, 0x1Fu}, {0x089A1420u, 0x1Cu}, {0x089A142Cu, 0x1Eu}, {0x089A1438u, 0x17u},
    {0x089A1444u, 0x18u}, {0x089A1450u, 0x19u}, {0x089A145Cu, 0x1Au}, {0x089A1468u, 0x1Bu}, {0x089A1474u, 0x25u},
    {0x089A1480u, 0x26u}, {0x089A148Cu, 0x27u}, {0x089A1498u, 0x28u}, {0x089A14A4u, 0x51u}, {0x089A14B0u, 0x38u},
};

}  // namespace gu

// Returns false without writing anything for a jump table entry it doesn't know.
inline bool gu_state(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    using namespace gu;
    const Ram r{memory};
    const std::uint32_t context = ctx.gpr[4], state = ctx.gpr[5], value = ctx.gpr[6];
    if (state >= 22u) {   // past the table: return with v1 = 0
        ctx.gpr[3] = 0u;
        ctx.pc = ctx.gpr[31];
        return true;
    }
    const std::uint32_t table = 0x089D18F4u;
    const std::uint32_t target = r.u32(table + (state << 2u), 0);
    std::uint32_t v0 = table, v1 = target;
    if (target == 0x089A134Cu) {   // drawing region: corners 0xD4 / 0xD5, offset 0x15 / 0x16
        std::uint32_t low, high;
        if (value == 0u) {   // whole screen
            v0 = r.u32(context, 164);
            low = 0u;
            high = ((v0 - 1u) << 10u) | (r.u32(context, 160) - 1u);
            r.w32(context, 168, 0u);
            v1 = 0xD4000000u;
        } else {
            low = (r.u32(context, 176) << 10u) | r.u32(context, 172);
            high = (r.u32(context, 184) << 10u) | r.u32(context, 180);
            r.w32(context, 168, 1u);
        }
        const std::uint32_t list = r.u32(context, 8);
        r.w32(list, 0, 0xD4000000u | low);
        r.w32(context, 8, list + 16u);
        r.w32(list, 4, 0xD5000000u | high);
        r.w32(list, 8, 0x15000000u);
        r.w32(list, 12, 0x16000000u | high);
    } else if (target == 0x089A14BCu) {   // 0xC9 built from the flag and the values at +232 / +236
        r.w32(context, 228, value != 0u ? 1u : 0u);
        v0 = r.u32(context, 236);
        const std::uint32_t word = 0xC9000000u | (r.u32(context, 228) << 16u) | (v0 << 8u) | r.u32(context, 232);
        const std::uint32_t list = r.u32(context, 8);
        r.w32(list, 0, word);
        r.w32(context, 8, list + 4u);
    } else {
        std::uint32_t command = 0u;
        for (const Simple &s : kSimple)
            if (s.target == target) command = s.command;
        if (command == 0u) return false;   // the game changed the table: let the generated code handle it
        const std::uint32_t list = r.u32(context, 8);
        v0 = command << 24u;
        v1 = list;
        r.w32(list, 0, value | v0);
        r.w32(context, 8, list + 4u);
    }
    ctx.gpr[2] = v0;
    ctx.gpr[3] = v1;
    ctx.pc = ctx.gpr[31];
    return true;
}

// 0x089A12FC entered at its start.
inline bool native_089A12FC(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    if (!natives_on()) return false;
    return gu_state(ctx, memory);
}

}  // namespace d012
