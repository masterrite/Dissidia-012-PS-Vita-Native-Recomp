// 0x088CBDFC by hand, with the two lookups it calls in its loops (0x088B7A88, 0x088B7AB8): a search over an
// object's slot table, 12 single slots and then 6 groups of 3, for the first one that holds an entry.
//
// a0 = object, a1 = a counter (int*), a2 = row, a3 = the only slot or group to look at (negative: all).
// The table is at object + 16 + 198 * (signed byte at object + 1907); each row is 30 bytes from there: 12
// single slots, then 6 groups of 3 (from +12). A slot holds 255 for empty, otherwise an index; its result is
// (signed byte at table + 182) << 8 | index.
//
// If the counter is 0 or less, every slot looked at bumps the counter first, and the first non-empty one is
// the result. Otherwise the counter is a position: the slots looked at are numbered from 1, and only the one
// whose number equals the counter is looked at (the counter then goes up by one); so successive calls step
// through the entries. No entry: -1.
//
// The stack frame and the callees' return-address words are written like the generated code writes them.
//
// kCheck (D012_SLOTS_CHECK, off unless built with 1; test 351 had it on: 69,615 calls compared, 0 different): every call is made both ways and the generated code's
// result is kept. The native's writes (the counter, the frame, the lookup's return-address word) are undone,
// the generated code runs from the same registers, and v0 and every word the native wrote are compared. The log
// gets a [slots-check] line every 4,096 calls and a line for each of the first five differences.
#pragma once
#include "d012_natives_switch.hpp"

#include "psprecomp/corpus_abi.hpp"
#include "psprecomp/log_printf.hpp"

#include <atomic>
#include <cstdint>

namespace d012 {
}

namespace d012::slots {

#if !defined(D012_SLOTS_CHECK)
#define D012_SLOTS_CHECK 0
#endif
inline constexpr bool kCheck = D012_SLOTS_CHECK != 0;

struct Mem {
    std::uint8_t *ram;
    [[nodiscard]] std::uint32_t u8(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_load8(psprecomp::aot_host(ram, b), o); }
    [[nodiscard]] std::int32_t s8(std::uint32_t b, std::int32_t o) const { return static_cast<std::int8_t>(u8(b, o)); }
    [[nodiscard]] std::uint32_t u16(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_load16(psprecomp::aot_host(ram, b), o); }
    [[nodiscard]] std::uint32_t u32(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_load32(psprecomp::aot_host(ram, b), o); }
    void w32(std::uint32_t b, std::int32_t o, std::uint32_t v) const { psprecomp::aot_at_store32(psprecomp::aot_host(ram, b), o, v); }
};

// 0x088B7A88 (single slot) and 0x088B7AB8 (slot j of group i), as the generated code computes them.
inline std::uint32_t entry(const Mem &m, std::uint32_t table, std::uint32_t row, std::uint32_t offset) {
    const std::uint32_t at = table + row * 30u + offset;
    const std::uint32_t index = m.u8(at, 0);
    if (index == 255u) return 0xFFFFFFFFu;
    return (static_cast<std::uint32_t>(m.s8(table, 182)) << 8u) | index;
}

// The whole search, as 0x088CBDFC does it when called with sp and ra: its frame (the caller's s0-s6 and ra) and
// the last lookup's return-address word are written like the generated code writes them. Returns v0.
inline std::uint32_t search(const Mem &m, std::uint32_t sp, std::uint32_t ra, const std::uint32_t *saved_s0_s6,
                            std::uint32_t object, std::uint32_t counter, std::uint32_t row, std::int32_t only) {
    const std::uint32_t frame = sp - 32u;
    m.w32(frame, 12, saved_s0_s6[3]);
    m.w32(frame, 0, saved_s0_s6[0]);
    m.w32(frame, 4, saved_s0_s6[1]);
    m.w32(frame, 16, saved_s0_s6[4]);
    m.w32(frame, 8, saved_s0_s6[2]);
    m.w32(frame, 20, saved_s0_s6[5]);
    m.w32(frame, 24, saved_s0_s6[6]);
    m.w32(frame, 28, ra);
    const std::int32_t which = m.s8(object + 16u, 1891);
    const std::uint32_t table = object + 16u + static_cast<std::uint32_t>(which) * 198u;
    std::uint32_t result = 0xFFFFFFFFu;
    std::uint32_t last_return = 0u;   // the return address the last lookup saved at frame - 16
    const auto look = [&](std::uint32_t offset, std::uint32_t back) {
        last_return = back;
        result = entry(m, table, row, offset);
        return static_cast<std::int32_t>(result) >= 0;
    };
    bool found = false;
    if (static_cast<std::int32_t>(m.u32(counter, 0)) <= 0) {
        for (std::int32_t i = 0; i < 12 && !found; ++i) {
            if (only >= 0 && i != only) continue;
            m.w32(counter, 0, m.u32(counter, 0) + 1u);
            found = look(static_cast<std::uint32_t>(i), 0x088CBE90u);
        }
        for (std::int32_t i = 0; i < 6 && !found; ++i) {
            if (only >= 0 && i != only) continue;
            for (std::uint32_t j = 0; j < 3u && !found; ++j) {
                m.w32(counter, 0, m.u32(counter, 0) + 1u);
                found = look(12u + 3u * static_cast<std::uint32_t>(i) + j, 0x088CBEF0u);
            }
        }
    } else {
        std::uint32_t number = 0u;
        for (std::int32_t i = 0; i < 12 && !found; ++i) {
            if (only >= 0 && i != only) continue;
            const std::uint32_t at = m.u32(counter, 0);
            if (at != ++number) continue;
            m.w32(counter, 0, at + 1u);
            found = look(static_cast<std::uint32_t>(i), 0x088CBF6Cu);
        }
        for (std::int32_t i = 0; i < 6 && !found; ++i) {
            if (only >= 0 && i != only) continue;
            for (std::uint32_t j = 0; j < 3u && !found; ++j) {
                const std::uint32_t at = m.u32(counter, 0);
                if (at != ++number) continue;
                m.w32(counter, 0, at + 1u);
                found = look(12u + 3u * static_cast<std::uint32_t>(i) + j, 0x088CBFD8u);
            }
        }
    }
    if (last_return != 0u) m.w32(frame - 16u, 0, last_return);
    return found ? result : 0xFFFFFFFFu;
}

}  // namespace d012::slots

namespace d012 {

inline bool native_088CBDFC(psprecomp::CorpusRuntime &rt, psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    if (!natives_on()) return false;
    const slots::Mem m{memory.ram_base()};
    const std::uint32_t ra = ctx.gpr[31], sp = ctx.gpr[29];
    const std::uint32_t saved[7]{ctx.gpr[16], ctx.gpr[17], ctx.gpr[18], ctx.gpr[19], ctx.gpr[20], ctx.gpr[21], ctx.gpr[22]};
    const auto run = [&] {
        return slots::search(m, sp, ra, saved, ctx.gpr[4], ctx.gpr[5], ctx.gpr[6], static_cast<std::int32_t>(ctx.gpr[7]));
    };
    if constexpr (!slots::kCheck) {
        ctx.gpr[2] = run();
        ctx.pc = ra;
        return true;
    } else {
        struct State {
            std::uint32_t calls = 0, compared = 0, different = 0;
            bool inside = false;   // the generated code is running for the comparison: decline
        };
        static State s;
        if (s.inside) return false;
        if ((++s.calls & 4095u) == 0u)
            ::portablekit::log_printf("[slots-check] %u calls: %u compared, %u different\n", s.calls, s.compared, s.different);
        // Every word the native may write: the counter, the frame (sp - 32 .. sp - 4), the lookup's word (sp - 48).
        std::uint32_t at[10], before[10], after[10];
        at[0] = ctx.gpr[5];
        for (std::uint32_t i = 0; i < 8u; ++i) at[1u + i] = sp - 32u + 4u * i;
        at[9] = sp - 48u;
        for (std::uint32_t i = 0; i < 10u; ++i) before[i] = m.u32(at[i], 0);
        const psprecomp::AllegrexContext entry = ctx;
        const std::uint32_t v0 = run();
        for (std::uint32_t i = 0; i < 10u; ++i) after[i] = m.u32(at[i], 0);
        for (std::uint32_t i = 10u; i-- > 0u;) m.w32(at[i], 0, before[i]);
        ctx = entry;
        ctx.pc = 0x088CBDFCu;
        s.inside = true;
        const bool ok = rt.invoke_chained_call(ctx, &memory) && ctx.pc == ra;
        s.inside = false;
        if (!ok) return true;
        ++s.compared;
        const char *what = ctx.gpr[2] != v0 ? "v0" : nullptr;
        for (std::uint32_t i = 0; i < 10u && what == nullptr; ++i)
            if (after[i] != before[i] && m.u32(at[i], 0) != after[i]) what = i == 0u ? "the counter" : "the stack";
        if (what != nullptr && ++s.different <= 5u)
            ::portablekit::log_printf("[slots-check] call %u: %s differ (v0 %08X, the game's %08X)\n", s.calls, what, v0,
                                      ctx.gpr[2]);
        return true;
    }
}

}  // namespace d012
