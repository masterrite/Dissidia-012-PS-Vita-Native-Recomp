// 0x088BF4CC by hand: looks up an object's value for a key in two sorted tables. The battle overlay calls it
// from 274 places, and each call used to cross into the main program through the runtime's dispatcher
// (about 220 times a frame on the map).
//
// 0x088BF4CC(a0 = object, a1 = key). First 0x088BF52C searches the table at +1496 (count at +1500) of 8-byte
// entries (+0 key as a word, +4 value) with 0x088BEFE0; a found, non-zero value is the answer. Otherwise
// 0x088BD640: if the key's bit is set in the bitmap at +8, it searches the table at +0 (count at +4) of
// 8-byte entries keyed by a halfword at +0 (the key cut to 16 bits) with 0x088BD2F0. Returns the value in
// v0, or 0.
//
// Both searches are the same binary search: last index = (byte length / 8, rounded toward zero) - 1, middle
// rounded toward zero, go down on a larger key and up on a smaller one, stop at the first equal key. This
// uses the same signed arithmetic, so an unsorted or oddly sized table gives the same answer as the game.
//
// Callers see the same results as with the generated code: v0, with v1 and memory untouched. Callee-saved
// registers are untouched; other caller-saved registers are scratch. The game's stack frames below sp
// (including the key it passes by address) aren't written.
#pragma once
#include "d012_natives_switch.hpp"

#include "psprecomp/corpus_abi.hpp"

#include <atomic>
#include <cstdint>

namespace d012 {


namespace lookup {

// Guest memory, addressed like the generated code does. Each read also checks whether it lands in the 32 bytes
// below the caller's sp. The game keeps its stack frames there during the search (saved registers, the key
// passed by address), so a read there would see different data; such a call is left to the generated code.
// The game's own tables never point into the stack.
struct Ram {
    std::uint8_t *ram;
    std::int64_t frame;   // (sp & mask) - 32
    mutable bool in_frame = false;
    void note(std::uint32_t base, std::int32_t offset) const noexcept {
        const std::int64_t at = static_cast<std::int64_t>(base & PSPRECOMP_AOT_RAM_MASK) + offset;
        if (at + 4 > frame && at < frame + 32) in_frame = true;
    }
    [[nodiscard]] std::uint32_t u32(std::uint32_t base, std::int32_t offset) const noexcept {
        note(base, offset);
        return psprecomp::aot_at_load32(psprecomp::aot_host(ram, base), offset);
    }
    [[nodiscard]] std::int32_t s16(std::uint32_t base, std::int32_t offset) const noexcept {
        note(base, offset);
        return static_cast<std::int16_t>(psprecomp::aot_at_load16(psprecomp::aot_host(ram, base), offset));
    }
};
[[nodiscard]] inline Ram ram_for(psprecomp::AotFastView &memory, std::uint32_t sp) noexcept {
    return Ram{memory.ram_base(), static_cast<std::int64_t>(sp & PSPRECOMP_AOT_RAM_MASK) - 32};
}

// 0x088BEFE0 / 0x088BD2F0: the entry with the key in [first, end), 8 bytes each, or 0. With `Half` the keys
// are halfwords.
template <bool Half>
[[gnu::always_inline]] inline std::uint32_t search(const Ram &r, std::uint32_t first, std::uint32_t end,
                                                   std::int32_t key) {
    const std::int32_t bytes = static_cast<std::int32_t>(end - first);
    std::int32_t high = bytes / 8 - 1, low = 0;
    if (high < 0) return 0u;
    for (;;) {
        const std::int32_t middle = (low + high) / 2;
        const std::uint32_t entry = first + (static_cast<std::uint32_t>(middle) << 3u);
        const std::int32_t at = Half ? r.s16(entry, 0) : static_cast<std::int32_t>(r.u32(entry, 0));
        if (at == key) return entry;
        if (at < key) low = middle + 1;
        else high = middle - 1;
        if (high < low) return 0u;
    }
}

// 0x088BF4CC's body; returns v0.
[[gnu::always_inline]] inline std::uint32_t value(const Ram &r, std::uint32_t object, std::uint32_t key) {
    // 0x088BF52C
    if (const std::uint32_t table = r.u32(object, 1496); table != 0u) {
        const std::uint32_t end = table + (r.u32(object, 1500) << 3u);
        if (const std::uint32_t entry = search<false>(r, table, end, static_cast<std::int32_t>(key)); entry != 0u)
            if (const std::uint32_t v = r.u32(entry, 4); v != 0u) return v;
    }
    // 0x088BD640
    if ((r.u32(object + 8u + ((key >> 5u) << 2u), 0) & (1u << (key & 31u))) == 0u) return 0u;
    const std::uint32_t table = r.u32(object, 0);
    const std::uint32_t end = table + (r.u32(object, 4) << 3u);
    if (const std::uint32_t entry = search<true>(r, table, end, static_cast<std::int16_t>(key)); entry != 0u)
        return r.u32(entry, 4);
    return 0u;
}

}  // namespace lookup

// 0x088BF4CC entered at its start.
inline bool native_088BF4CC(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    if (!natives_on()) return false;
    const lookup::Ram r = lookup::ram_for(memory, ctx.gpr[29]);
    const std::uint32_t v0 = lookup::value(r, ctx.gpr[4], ctx.gpr[5]);
    if (r.in_frame) return false;
    ctx.gpr[2] = v0;
    ctx.pc = ctx.gpr[31];
    return true;
}

}  // namespace d012
