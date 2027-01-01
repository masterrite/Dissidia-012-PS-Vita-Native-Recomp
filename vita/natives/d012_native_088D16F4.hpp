// 0x088D16F4 by hand: a battle object's sprite lists, drawn as quads.
//
// For each list on the object (a chain through +36): its parts are counted by 0x088DBE64, vertex memory for
// all of them is taken from the display list, and each part's quads (10-byte records: flags, texture rect,
// two corners) become four vertices each: texture coordinates from the rect (flipped by flags 1 and 2), a
// colour per corner, and the corners either offset and scaled or put through the part's 4x4 matrix
// (0x089A3F40, VTFM4). Quads are drawn in batches with 0x089A05F0 (sceGuDrawArrayN, triangle strips of 4);
// a batch ends when the blend mode changes or a part draws with flag 4. Test 7ee48b01's profile: 1.6 ms of
// the game thread a frame in Replay 23, most of it the quad loop.
//
// It matches the generated code in everything callers and callees can see: v0, v1, s0-s7, gp, sp, fp and
// f20-f31 at the return, the arguments at each call, the VFPU registers, and memory outside its own frame.
// The frame slots the code reads across a call are written as the game writes them, and the callee-saved
// registers are kept as the game keeps them, so a call that doesn't come back (a thread switch, or the call
// chain too deep) leaves a state the generated code carries on from.
//
// The quad loop is the hand-written part that counts. When a VFPU prefix is pending it runs the game's own
// statements for it instead (extracted from the generated code by make_sprite_quads.py at build time).
//
// Test 329's check (every element built both ways on the Vita, Replays 23 and 17): 2,257,111 quads, 0
// different. tests/sprites_test.sh runs the same comparison on random elements.
//
// Test 341 measured it with 0x088DBE64 (d012_native_088DBE64.hpp) on Replay 23, on/off/on: the game core's
// median cycles a frame over the fight's first 30 s 13.65 / 14.5 / 13.85 M.
#pragma once
#include "d012_natives_switch.hpp"

#include "psprecomp/corpus_abi.hpp"

#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace d012::sprites {

using psprecomp::AllegrexContext;
using psprecomp::AotFastView;
using psprecomp::CorpusRuntime;


// Guest memory accessed as the generated code does: base masked into the RAM window, offset added.
struct Guest {
    std::uint8_t *ram;
    [[nodiscard]] std::uint32_t u32(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_load32(psprecomp::aot_host(ram, b), o); }
    [[nodiscard]] std::uint32_t u16(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_load16(psprecomp::aot_host(ram, b), o); }
    [[nodiscard]] std::uint32_t s16(std::uint32_t b, std::int32_t o) const {
        return static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(u16(b, o))));
    }
    [[nodiscard]] std::uint32_t u8(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_load8(psprecomp::aot_host(ram, b), o); }
    [[nodiscard]] float f32(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_loadf(psprecomp::aot_host(ram, b), o); }
    void w32(std::uint32_t b, std::int32_t o, std::uint32_t v) const { psprecomp::aot_at_store32(psprecomp::aot_host(ram, b), o, v); }
    void w16(std::uint32_t b, std::int32_t o, std::uint32_t v) const { psprecomp::aot_at_store16(psprecomp::aot_host(ram, b), o, static_cast<std::uint16_t>(v)); }
    void w8(std::uint32_t b, std::int32_t o, std::uint32_t v) const { psprecomp::aot_at_store8(psprecomp::aot_host(ram, b), o, static_cast<std::uint8_t>(v)); }
    void wf(std::uint32_t b, std::int32_t o, float v) const { psprecomp::aot_at_storef(psprecomp::aot_host(ram, b), o, v); }
    [[nodiscard]] std::uint8_t *host(std::uint32_t b) const { return psprecomp::aot_host(ram, b); }
};

inline constexpr std::uint32_t kList = 0x09AF6830u;        // the GE list; its write pointer is at +8
inline constexpr std::uint32_t kBlend = 0x089CBDB0u;       // blend modes: three word tables, 12 bytes apart
inline constexpr std::uint32_t kTransform = 0x089D5EC0u;   // 0x08866DA8's second argument (a pointer there)
inline constexpr std::uint32_t kVertexType = 0x0080011Eu;  // through, 16-bit position and UV, 8888 colour

// cvt.s.w
[[gnu::always_inline]] inline float to_float(std::uint32_t w) { return static_cast<float>(static_cast<std::int32_t>(w)); }
// 0x089A2C58: round.w.s.
[[gnu::always_inline]] inline std::uint32_t round_word(const AllegrexContext &ctx, float x) {
    return ctx.fpu_float_to_word_ct<0u>(x);
}
// trunc.w.s as the runtime does it: the usual range cast directly.
[[gnu::always_inline]] inline std::uint32_t trunc_word(const AllegrexContext &ctx, float x) {
    if (x > -2147483648.0f && x < 2147483648.0f) return static_cast<std::uint32_t>(static_cast<std::int32_t>(x));
    return ctx.fpu_float_to_word_ct<1u>(x);
}

// The registers the game keeps across calls, by their names in the code.
struct Regs {
    std::uint32_t s0;   // vertex memory: the start of the batch being filled
    std::uint32_t s1;   // the object (a0)
    std::uint32_t s2;   // the part
    std::uint32_t s3;   // the element's material
    std::uint32_t s4;   // a depth counter, or the element's matrix (element record + 16) while one is drawn
    std::uint32_t s5;   // quads in the batch
    std::uint32_t s6;   // the element's depth (z)
    std::uint32_t s7;   // the sprite list
    std::uint32_t fp;   // the element index
    float f20, f22;
};

// What the quad loop leaves.
struct QuadsOut {
    std::uint32_t s5;
    std::uint32_t count;       // sp+304, vertices in the batch
    std::uint8_t colours[16];  // sp+144..159
    bool transformed;          // a VTFM ran: the last one's matrix and vector
    float matrix[16];
    float x, y;
    bool scaled_offsets;       // f20 and f22 were loaded (the offset-and-scale path)
    float f20, f22;
};

// The quad loop (L_088D1F20 to L_088D27AC) by hand. Reads the frame, writes the vertices; the frame slots it
// changes are left to the caller (`out`).
[[gnu::noinline]] inline void quads_native(const Guest &g, const AllegrexContext &ctx, std::uint32_t f, const Regs &r,
                                           std::int32_t last, QuadsOut &out) {
    const std::uint32_t table = g.u32(f, 300);
    const std::int32_t rects = static_cast<std::int32_t>(g.u32(table, 32));
    const std::uint32_t rect_base = g.u32(table, 0);
    const std::uint32_t quads = g.u32(g.u32(f, 320), 4);
    const std::uint32_t flags = g.u16(r.s3, 6);
    const bool fixed_colours = (flags & 4u) != 0u;
    std::uint8_t col[16];
    std::memcpy(col, g.host(f) + 144, 16);
    const std::uint32_t c0 = g.u32(f, 0), c1 = g.u32(f, 4), c2 = g.u32(f, 8), c3 = g.u32(f, 12);
    const float off_x = g.f32(f, 208), off_y = g.f32(f, 212);
    // Which corner path (L_2304): offset (and scale) without the matrix, or through it.
    const bool flat = (flags & 16u) != 0u && g.u8(f, 324) == 0u;
    const bool unit = g.u8(f, 316) != 0u;
    const float add_x = g.f32(f, 224), add_y = g.f32(f, 228);
    const float scale_x = g.f32(f, 232), scale_y = g.f32(f, 236);
    const float move_x = g.f32(r.s4, 48), move_y = g.f32(r.s4, 52);
    const bool unscaled = (g.u16(r.s2, 32) & 1024u) != 0u;
    const float part_x = g.f32(r.s2, 24), part_y = g.f32(r.s2, 28);
    float m[16]{};
    if (!flat)
        for (int k = 0; k < 16; ++k) m[k] = g.f32(r.s4, 4 * k);
    std::uint32_t count = g.u32(f, 304), s5 = r.s5;
    float last_x = 0.0f, last_y = 0.0f;
    // VTFM4 with the vector (x, y, 0, 1), x and y of the result: sums from 0 in column order, as the runtime.
    // With the z column finite, 0 + m0 x and + m8 * 0 change only the sign of a zero, which rounding to an
    // integer loses: left out.
    const bool finite_z = !flat && std::isfinite(m[8]) && std::isfinite(m[9]);
    const auto tf = [&](float x, float y, float &rx, float &ry) {
        if (finite_z) {
            float a = m[0] * x;
            a += m[4] * y;
            a += m[12];
            float b = m[1] * x;
            b += m[5] * y;
            b += m[13];
            rx = a;
            ry = b;
            return;
        }
        float a = 0.0f;
        a += m[0] * x;
        a += m[4] * y;
        a += m[8] * 0.0f;
        a += m[12] * 1.0f;
        float b = 0.0f;
        b += m[1] * x;
        b += m[5] * y;
        b += m[9] * 0.0f;
        b += m[13] * 1.0f;
        rx = a;
        ry = b;
    };
    const auto place = [&](float v, float off) { return trunc_word(ctx, to_float(round_word(ctx, v)) + off); };
    for (std::int32_t q = last; q >= 0; --q) {
        const std::uint32_t rec = quads + static_cast<std::uint32_t>(q) * 10u;
        const std::uint32_t qflags = g.u8(rec, 0), ti = g.u8(rec, 1);
        std::uint32_t rect = 0u;
        if (static_cast<std::int32_t>(ti) < rects) rect = rect_base + g.s16(rect_base + (ti << 2u), 2);
        const std::uint32_t v = r.s0 + (count << 4u);
        if (!fixed_colours) {
            if ((qflags & 4u) != 0u) {
                for (int k = 0; k < 4; ++k) {
                    col[4 * k + 0] = static_cast<std::uint8_t>(c0);
                    col[4 * k + 1] = static_cast<std::uint8_t>(c1);
                    col[4 * k + 2] = static_cast<std::uint8_t>(c2);
                    col[4 * k + 3] = static_cast<std::uint8_t>(c3);
                }
            } else {
                const auto mix = [](std::uint32_t c, std::uint32_t t, unsigned shift) {
                    const std::int32_t x = static_cast<std::int32_t>(c * t) >> shift;
                    return static_cast<std::uint8_t>(x < 256 ? static_cast<std::uint32_t>(x) : 255u);
                };
                for (int k = 3; k >= 0; --k) {
                    const std::uint32_t at = rect + static_cast<std::uint32_t>(k) * 4u;
                    col[4 * k + 3] = mix(c3, g.u8(at, 11), 8u);
                    col[4 * k + 2] = mix(c2, g.u8(at, 10), 7u);
                    col[4 * k + 1] = mix(c1, g.u8(at, 9), 7u);
                    col[4 * k + 0] = mix(c0, g.u8(at, 8), 7u);
                }
            }
        }
        // Texture coordinates and colours: corner j takes rect corner j ^ flips.
        const std::uint32_t flip = ((qflags & 1u) != 0u ? 1u : 0u) | ((qflags & 2u) != 0u ? 2u : 0u);
        const std::uint32_t u0 = g.u16(rect, 0), v0 = g.u16(rect, 2), u1 = g.u16(rect, 4), v1 = g.u16(rect, 6);
        const std::uint32_t ul = (flip & 1u) ? u1 : u0, ur = (flip & 1u) ? u0 : u1;
        const std::uint32_t vt = (flip & 2u) ? v1 : v0, vb = (flip & 2u) ? v0 : v1;
        g.w16(v, 0, ul);
        g.w16(v, 16, ur);
        g.w16(v, 32, ul);
        g.w16(v, 48, ur);
        g.w16(v, 2, vt);
        g.w16(v, 18, vt);
        g.w16(v, 34, vb);
        g.w16(v, 50, vb);
        for (std::uint32_t j = 0; j < 4u; ++j) {
            std::uint32_t w;
            std::memcpy(&w, col + 4u * (j ^ flip), 4);
            g.w32(v + 16u * j + 4u, 0, w);
        }
        // Corners: (x0, y0), (x1, y0), (x0, y1), (x1, y1).
        const std::uint32_t qx0 = g.s16(rec, 2), qy0 = g.s16(rec, 4), qx1 = g.s16(rec, 6), qy1 = g.s16(rec, 8);
        std::uint32_t x0, x1, y0, y1, x2, y2, x3, y3;
        if (flat && unit) {
            x0 = x2 = trunc_word(ctx, to_float(qx0) + add_x);
            x1 = x3 = trunc_word(ctx, to_float(qx1) + add_x);
            y0 = y1 = trunc_word(ctx, to_float(qy0) + add_y);
            y2 = y3 = trunc_word(ctx, to_float(qy1) + add_y);
        } else if (flat) {
            out.scaled_offsets = true;
            x0 = x2 = place(psprecomp::psprecomp_mul_s(to_float(qx0), scale_x) + move_x, off_x);
            x1 = x3 = place(psprecomp::psprecomp_mul_s(to_float(qx1), scale_x) + move_x, off_x);
            y0 = y1 = place(psprecomp::psprecomp_mul_s(to_float(qy0), scale_y) + move_y, off_y);
            y2 = y3 = place(psprecomp::psprecomp_mul_s(to_float(qy1), scale_y) + move_y, off_y);
        } else {
            float ax0 = to_float(qx0), ay0 = to_float(qy0), ax1 = to_float(qx1), ay1 = to_float(qy1);
            if (!unscaled) {
                ax0 = psprecomp::psprecomp_mul_s(ax0, part_x);
                ay0 = psprecomp::psprecomp_mul_s(ay0, part_y);
                ax1 = psprecomp::psprecomp_mul_s(ax1, part_x);
                ay1 = psprecomp::psprecomp_mul_s(ay1, part_y);
            }
            float rx, ry;
            tf(ax1, ay1, rx, ry);
            x3 = place(rx, off_x);
            y3 = place(ry, off_y);
            tf(ax0, ay1, rx, ry);
            x2 = place(rx, off_x);
            y2 = place(ry, off_y);
            tf(ax1, ay0, rx, ry);
            x1 = place(rx, off_x);
            y1 = place(ry, off_y);
            tf(ax0, ay0, rx, ry);
            x0 = place(rx, off_x);
            y0 = place(ry, off_y);
            last_x = ax0;
            last_y = ay0;
            out.transformed = true;
        }
        g.w16(v, 8, x0);
        g.w16(v, 10, y0);
        g.w16(v, 24, x1);
        g.w16(v, 26, y1);
        g.w16(v, 40, x2);
        g.w16(v, 42, y2);
        g.w16(v, 56, x3);
        g.w16(v, 58, y3);
        g.w16(v, 12, r.s6);
        g.w16(v, 28, r.s6);
        g.w16(v, 44, r.s6);
        g.w16(v, 60, r.s6);
        count += 4u;
        ++s5;
    }
    out.s5 = s5;
    out.count = count;
    std::memcpy(out.colours, col, 16);
    if (out.transformed) {
        std::memcpy(out.matrix, m, sizeof m);
        out.x = last_x;
        out.y = last_y;
    }
    if (out.scaled_offsets) {
        out.f20 = scale_x;
        out.f22 = scale_y;
    }
}

// The VFPU as the last VTFM leaves it: the matrix in C100-C130, the vector in C200, the result in C000.
inline void leave_vfpu(AllegrexContext &c, const QuadsOut &o) {
    const float vector[4]{o.x, o.y, 0.0f, 1.0f};
    c.write_vfpu_vector_ct<4u, 4u>(o.matrix);
    c.write_vfpu_vector_ct<5u, 4u>(o.matrix + 4);
    c.write_vfpu_vector_ct<6u, 4u>(o.matrix + 8);
    c.write_vfpu_vector_ct<7u, 4u>(o.matrix + 12);
    c.write_vfpu_vector_ct<8u, 4u>(vector);
    c.execute_vfpu_vtfm_ct<0u, 36u, 8u, 4u, 4u, 4u>();
}

// The game's statements for the quad loop, on the game's frame. Updates s5, f20 and f22 as the code does.
#define D012_SPRITE_REGS(X) X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) X(11) X(12) X(13) X(14) X(15) \
    X(16) X(17) X(18) X(19) X(20) X(21) X(22) X(23) X(24) X(25) X(26) X(27) X(28) X(29) X(30) X(31)
[[gnu::noinline]] inline void quads_statements(AllegrexContext &ctx, AotFastView &aot_mem, std::uint32_t f, Regs &r,
                                               std::int32_t last) {
    using namespace psprecomp;
    std::uint8_t *const aot_ram = aot_mem.ram_base();
#define D012_G(n) [[maybe_unused]] std::uint32_t g##n = 0u;
#define D012_F(n) [[maybe_unused]] float fr##n = 0.0f;
    D012_SPRITE_REGS(D012_G)
    D012_SPRITE_REGS(D012_F)
#undef D012_G
#undef D012_F
    g16 = r.s0;
    g17 = r.s1;
    g18 = r.s2;
    g19 = r.s3;
    g20 = r.s4;
    g21 = r.s5;
    g22 = r.s6;
    g23 = r.s7;
    g29 = f;
    g30 = static_cast<std::uint32_t>(last);
    fr20 = r.f20;
    fr22 = r.f22;
#include "d012_native_088D16F4_quads.inc"
    r.s5 = g21;
    r.f20 = fr20;
    r.f22 = fr22;
}
#undef D012_SPRITE_REGS

// One element's quads (the caller has checked there is at least one). Leaves the frame and the VFPU as the
// game's code would.
inline void element_quads(const Guest &g, AllegrexContext &ctx, AotFastView &memory, std::uint32_t f, Regs &r,
                          std::int32_t last, bool flat) {
    if (!flat && !ctx.vfpu_prefixes_default()) {
        quads_statements(ctx, memory, f, r, last);
        return;
    }
    QuadsOut o{};
    quads_native(g, ctx, f, r, last, o);
    r.s5 = o.s5;
    g.w32(f, 304, o.count);
    std::memcpy(g.host(f) + 144, o.colours, 16);
    if (o.transformed) leave_vfpu(ctx, o);
    if (o.scaled_offsets) {
        r.f20 = o.f20;
        r.f22 = o.f22;
    }
}

} // namespace d012::sprites

namespace d012 {

// 0x088D16F4, entered at its start.
inline bool native_088D16F4(psprecomp::CorpusRuntime &rt, psprecomp::AllegrexContext &ctx,
                            psprecomp::AotFastView &memory) {
    if (!natives_on()) return false;
    using namespace sprites;
    const Guest g{memory.ram_base()};
    const std::uint32_t sp = ctx.gpr[29], ra = ctx.gpr[31], f = sp - 384u;
    std::uint32_t saved_s[8];
    for (int k = 0; k < 8; ++k) saved_s[k] = ctx.gpr[16 + k];
    const std::uint32_t saved_fp = ctx.gpr[30];
    const float saved_f20 = ctx.fpr[20], saved_f22 = ctx.fpr[22];
    std::uint32_t v0 = ctx.gpr[2], v1 = ctx.gpr[3];

    // The prologue: frame slots, then the saved registers.
    g.w8(f, 308, 0u);
    g.w32(f, 88, 0u);
    g.w16(f, 318, 0u);
    g.w32(f, 92, 0x3F800000u);
    g.w32(f, 104, 0u);
    g.w32(f, 108, 0x3F800000u);
    g.w32(f, 120, 0u);
    g.w32(f, 124, 0x3F800000u);
    g.w32(f, 136, 0u);
    g.w32(f, 140, 0x3F800000u);
    for (int k = 0; k < 8; ++k) g.w32(f, 336 + 4 * k, saved_s[k]);
    g.wf(f, 328, saved_f20);
    g.wf(f, 332, saved_f22);
    g.w32(f, 368, saved_fp);
    g.w32(f, 372, ra);

    Regs r{saved_s[0], ctx.gpr[4], saved_s[2], saved_s[3], 0u, saved_s[5], saved_s[6], g.u32(ctx.gpr[5], 0), saved_fp,
           saved_f20, saved_f22};

    // A call as the game makes it. False if it didn't come back to `back`: the generated code carries on from
    // the state left in ctx, and this function returns.
    const auto call = [&](std::uint32_t target, std::uint32_t back) {
        ctx.gpr[16] = r.s0;
        ctx.gpr[17] = r.s1;
        ctx.gpr[18] = r.s2;
        ctx.gpr[19] = r.s3;
        ctx.gpr[20] = r.s4;
        ctx.gpr[21] = r.s5;
        ctx.gpr[22] = r.s6;
        ctx.gpr[23] = r.s7;
        ctx.gpr[30] = r.fp;
        ctx.fpr[20] = r.f20;
        ctx.fpr[22] = r.f22;
        ctx.gpr[2] = v0;
        ctx.gpr[3] = v1;
        ctx.gpr[29] = f;
        ctx.gpr[31] = back;
        ctx.pc = target;
        const bool ok = rt.invoke_chained_call(ctx, &memory) && ctx.pc == back;
        if (ok) {
            v0 = ctx.gpr[2];
            v1 = ctx.gpr[3];
        }
        return ok;
    };
    const auto draw = [&](std::uint32_t back) {   // 0x089A05F0: sceGuDrawArrayN(4, type, 4, s5, 0, s0)
        ctx.gpr[4] = 4u;
        ctx.gpr[5] = kVertexType;
        ctx.gpr[6] = 4u;
        ctx.gpr[7] = r.s5;
        ctx.gpr[8] = 0u;
        ctx.gpr[9] = r.s0;
        return call(0x089A05F0u, back);
    };
    // The GE helpers the game's code has inlined: each writes its commands at the list's write pointer.
    const auto blend = [&](std::uint32_t mode) {   // 0x089A12A4 with the blend table's entry
        const std::uint32_t a0 = g.u32(kBlend + (mode << 2u), 0), a2 = g.u32(kBlend + 12u + (mode << 2u), 0);
        const std::uint32_t t0 = g.u32(kBlend + 24u + (mode << 2u), 0);
        const std::uint32_t list = g.u32(kList, 0), p = g.u32(list, 8);
        g.w32(p, 0, (a0 << 8u) | (a2 << 4u) | 2u | 0xDF000000u);
        g.w32(list, 8, p + 12u);
        g.w32(p + 4u, 0, 0xE0000000u);
        g.w32(p + 4u, 4, (t0 & 0x00FFFFFFu) | 0xE1000000u);
        v0 = 0xE1000000u;
        v1 = p + 12u;
    };
    const auto e8 = [&](std::uint32_t a0) {   // 0x089A11C0
        const std::uint32_t list = g.u32(kList, 0), p = g.u32(list, 8);
        g.w32(p, 0, (a0 & 0x00FFFFFFu) | 0xE8000000u);
        g.w32(list, 8, p + 8u);
        g.w32(p + 4u, 0, (a0 >> 24u) | 0xE9000000u);
        v0 = p + 8u;
        v1 = a0 >> 24u;
    };
    const auto leave = [&]() {
        for (int k = 0; k < 8; ++k) ctx.gpr[16 + k] = saved_s[k];
        ctx.gpr[30] = saved_fp;
        ctx.fpr[20] = saved_f20;
        ctx.fpr[22] = saved_f22;
        ctx.gpr[29] = sp;
        ctx.gpr[31] = ra;
        ctx.gpr[2] = v0;
        ctx.gpr[3] = v1;
        ctx.pc = ra;
        return true;
    };

    for (; r.s7 != 0u; r.s7 = g.u32(r.s7, 36)) {   // L_088D1774 .. L_088D293C
        if (g.u8(r.s7, 23) != 0u) continue;
        if ((g.u8(r.s7, 20) & 1u) == 0u || (g.u8(r.s7, 20) & 12u) != 0u || (g.u8(r.s7, 20) & 32u) != 0u) continue;
        if (g.u32(r.s7, 16) == 0u) {
            if (g.u32(r.s7, 28) != 0u) {
                ctx.gpr[4] = r.s7;
                ctx.gpr[5] = r.s4;
                if (!call(0x088DB318u, 0x088D17F4u)) return true;
            }
        } else {
            // L_088D17FC: count the parts.
            g.w32(r.s1, 20, 0u);
            g.w32(r.s1, 24, 0u);
            g.w32(f, 300, g.u32(r.s7, 12));
            for (r.s2 = g.u32(r.s7, 0); r.s2 != 0u; r.s2 = g.u32(r.s2, 60)) {
                if ((g.u16(r.s2, 32) & 0x8000u) == 0u) continue;
                const std::uint32_t table = g.u32(f, 300), index = g.s16(r.s2, 12);
                std::uint32_t entry = 0u;
                if (static_cast<std::int32_t>(index) < static_cast<std::int32_t>(g.u32(table, 44)))
                    entry = g.u32(table, 12) + ((index << 5u) - (index << 2u));
                ctx.fpr[12] = g.f32(r.s2, 0);
                ctx.gpr[4] = r.s7;
                ctx.gpr[5] = entry;
                ctx.gpr[6] = g.u32(r.s2, 44);
                ctx.gpr[7] = r.s2;
                if (!call(0x088DBE64u, 0x088D1874u)) return true;
                g.w32(r.s1, 24, g.u32(r.s1, 24) + v0);
            }
            if (g.u32(r.s1, 24) != 0u) {
                ctx.gpr[4] = g.u32(g.u32(r.s7, 16), 0);
                if (!call(0x0899D2F8u, 0x088D18ACu)) return true;
                {   // 0x089A0E60(1, 1)
                    const std::uint32_t list = g.u32(kList, 0), p = g.u32(list, 8);
                    g.w32(p, 0, 0xC7000101u);
                    g.w32(list, 8, p + 4u);
                    v0 = p + 4u;
                    v1 = 0xC7000101u;
                }
                {   // 0x089A00F4: vertex memory from the list, jumped over
                    const std::uint32_t size = ((g.u32(r.s1, 24) << 4u) + 3u) & ~3u;
                    const std::uint32_t list = g.u32(kList, 0), p = g.u32(list, 8), next = p + size + 8u;
                    g.w32(list, 8, next);
                    g.w32(p, 0, (((next >> 24u) & 0xFu) << 16u) | 0x10000000u);
                    g.w32(p, 4, (next & 0x00FFFFFFu) | 0x08000000u);
                    v0 = p + 8u;
                    v1 = ((next >> 24u) & 0xFu) << 16u;
                }
                // L_088D18C4: the elements.
                g.w32(f, 304, 0u);
                g.w8(f, 324, 0u);
                r.fp = 0u;
                r.s0 = v0;
                r.s5 = 0u;
                for (; static_cast<std::int32_t>(r.fp) < static_cast<std::int32_t>(g.u32(r.s1, 20)); ++r.fp) {
                    const std::uint32_t rec = g.u32(r.s1, 16) + (r.fp << 6u) + (r.fp << 4u);
                    g.w16(f, 326, r.s4);
                    if (r.s2 != g.u32(rec, 8)) {
                        r.s2 = g.u32(rec, 8);
                        g.w8(f, 324, g.u32(r.s2, 44) != 0u ? 1u : 0u);
                    }
                    r.s3 = g.u32(rec, 4);
                    r.s4 = rec + 16u;
                    r.s6 = g.s16(f, 326);
                    if ((g.u16(r.s3, 6) & 4u) != 0u) {   // L_088D196C
                        blend(g.u8(f, 308));
                        if (r.s5 != 0u) {
                            if (!draw(0x088D19DCu)) return true;
                            r.s0 += r.s5 << 6u;
                            r.s5 = 0u;
                            g.w32(f, 304, 0u);
                        }
                        r.s6 = g.s16(f, 318) + 1u;
                        r.s6 = static_cast<std::uint32_t>(static_cast<std::int32_t>(r.s6 << 16u) >> 16);
                        g.w16(f, 318, r.s6);
                    }
                    if (g.u8(r.s3, 4) != g.u8(f, 308)) {   // L_088D1A14
                        blend(g.u8(f, 308));
                        if (r.s5 != 0u) {
                            if (!draw(0x088D1A84u)) return true;
                            r.s0 += r.s5 << 6u;
                            r.s5 = 0u;
                            g.w32(f, 304, 0u);
                        }
                        g.w8(f, 308, g.u8(r.s3, 4));
                    }
                    // L_088D1AA0: the element's colour.
                    const std::uint32_t mflags = g.u16(r.s3, 6);
                    if ((mflags & 4u) != 0u) {
                        g.w8(f, 147, 255u);
                        g.w8(f, 151, 255u);
                        g.w8(f, 155, 255u);
                        g.w8(f, 159, 255u);
                    } else {
                        std::uint32_t c[4];
                        if ((mflags & 64u) != 0u) {
                            if (g.u8(r.s3, 5) == 6u) {
                                c[3] = 255u;
                                c[2] = c[1] = c[0] = 128u;
                            } else {
                                for (int k = 0; k < 4; ++k) c[k] = g.u8(r.s3, 24 + k);
                            }
                        } else if ((mflags & 256u) != 0u) {
                            for (int k = 0; k < 4; ++k) c[k] = g.u8(r.s3, 28 + k);
                        } else {
                            const float t = g.f32(rec, 12);
                            for (int k = 3; k >= 0; --k) {
                                const std::uint32_t from = g.u8(r.s3, 28 + k), to = g.u8(r.s3, 36 + k);
                                c[k] = trunc_word(ctx, to_float(from) + psprecomp::psprecomp_mul_s(to_float(to - from), t));
                            }
                        }
                        if ((g.u16(r.s2, 32) & 512u) == 0u) {   // L_088D1C68
                            c[3] = static_cast<std::uint32_t>(static_cast<std::int32_t>(g.u8(r.s2, 43) * c[3]) >> 8);
                            c[2] = static_cast<std::uint32_t>(static_cast<std::int32_t>(g.u8(r.s2, 42) * c[2]) >> 7);
                            c[1] = static_cast<std::uint32_t>(static_cast<std::int32_t>(g.u8(r.s2, 41) * c[1]) >> 7);
                            c[0] = static_cast<std::uint32_t>(static_cast<std::int32_t>(g.u8(r.s2, 40) * c[0]) >> 7);
                        }
                        for (int k = 0; k < 4; ++k) g.w32(f, 4 * k, c[k]);
                    }
                    // L_088D1CCC: the element's quad list.
                    {
                        const std::uint32_t table = g.u32(f, 300);
                        const std::uint32_t index = g.u8(g.u32(g.u32(r.s1, 16) + (r.fp << 6u) + (r.fp << 4u), 0), 0);
                        std::uint32_t list = 0u;
                        if (static_cast<std::int32_t>(index) < static_cast<std::int32_t>(g.u32(table, 36)))
                            list = g.u32(table, 4) + (index << 3u);
                        g.w32(f, 320, list);
                    }
                    if ((g.u16(r.s2, 32) & 1024u) == 0u) {   // L_088D1D24: the part's scale into the matrix's move
                        const float mx = g.f32(r.s4, 48), sx = g.f32(r.s2, 24), my = g.f32(r.s4, 52);
                        g.wf(r.s4, 48, psprecomp::psprecomp_mul_s(mx, sx));
                        g.wf(r.s4, 52, psprecomp::psprecomp_mul_s(my, g.f32(r.s2, 28)));
                    }
                    if ((g.u16(r.s2, 32) & 2048u) != 0u) {   // L_088D1D5C: the offset through 0x08866DA8
                        g.w32(f, 256, g.u32(r.s2, 16));
                        g.w32(f, 264, 0u);
                        g.w32(f, 260, g.u32(r.s2, 20));
                        g.w32(f, 268, 0x3F800000u);
                        ctx.gpr[4] = f + 272u;
                        ctx.gpr[5] = g.u32(kTransform, 0);
                        ctx.gpr[6] = f + 256u;
                        if (!call(0x08866DA8u, 0x088D1D94u)) return true;
                        for (int k = 0; k < 4; ++k) g.w32(f, 240 + 4 * k, g.u32(f, 272 + 4 * k));
                        for (int k = 0; k < 4; ++k) g.w32(f, 208 + 4 * k, g.u32(f, 240 + 4 * k));
                        v0 = f + 208u;
                    } else {
                        g.w32(f, 208, g.u32(r.s2, 16));
                        g.w32(f, 212, g.u32(r.s2, 20));
                    }
                    // L_088D1DE8
                    const std::uint32_t flags = g.u16(r.s3, 6), part = g.u16(r.s2, 32);
                    std::uint32_t unit = 0u;
                    if ((part & 1024u) != 0u) {
                        if ((flags & 32u) != 0u) {
                            unit = 1u;
                        } else {   // c.eq.s, and the condition bit left as the game's code leaves it
                            bool same = g.f32(r.s4, 0) == 1.0f;
                            ctx.set_fpu_condition(same);
                            if (same) {
                                same = g.f32(r.s4, 20) == 1.0f;
                                ctx.set_fpu_condition(same);
                            }
                            unit = same ? 1u : 0u;
                        }
                    }
                    g.w32(f, 296, r.fp);
                    g.w8(f, 316, unit);
                    const bool flat = (flags & 16u) != 0u && g.u8(f, 324) == 0u;
                    if (flat) {
                        if (unit != 0u) {
                            g.wf(f, 224, to_float(round_word(ctx, g.f32(r.s4, 48))) + g.f32(f, 208));
                            g.wf(f, 228, to_float(round_word(ctx, g.f32(r.s4, 52))) + g.f32(f, 212));
                        } else {
                            g.wf(f, 232, psprecomp::psprecomp_mul_s(g.f32(r.s2, 24), g.f32(r.s4, 0)));
                            g.wf(f, 236, psprecomp::psprecomp_mul_s(g.f32(r.s2, 28), g.f32(r.s4, 20)));
                        }
                    }
                    // L_088D1F08: the quads.
                    g.w32(f, 292, r.s1);
                    const std::int32_t last = static_cast<std::int32_t>(g.u32(g.u32(f, 320), 0) - 1u);
                    if (last >= 0) element_quads(g, ctx, memory, f, r, last, flat);
                    // L_088D27AC
                    r.fp = g.u32(f, 296);
                    r.s4 = g.s16(f, 326);
                    if ((g.u16(r.s3, 6) & 4u) != 0u) {
                        if (r.s5 != 0u) {
                            e8(0xFFFFFFFFu);
                            if (!draw(0x088D27F8u)) return true;
                            e8(0u);
                            r.s0 += r.s5 << 6u;
                        }
                        r.s5 = 0u;
                        g.w32(f, 304, 0u);
                    } else {
                        r.s4 = g.s16(f, 318) + 1u;
                        r.s4 = static_cast<std::uint32_t>(static_cast<std::int32_t>(r.s4 << 16u) >> 16);
                        g.w16(f, 318, r.s4);
                    }
                }
                // L_088D2840
                if (r.s5 != 0u) {
                    blend(g.u8(f, 308));
                    if (!draw(0x088D28B0u)) return true;
                }
            }
        }
        // L_088D28B4
        g.w8(f, 308, 0u);
        blend(0u);
        for (r.s0 = g.u32(r.s7, 0); r.s0 != 0u; r.s0 = g.u32(r.s0, 60)) {
            if (g.u32(r.s0, 48) == 0u) continue;
            ctx.gpr[4] = r.s0;
            ctx.gpr[5] = r.s4;
            if (!call(0x088D9E48u, 0x088D2930u)) return true;
        }
    }
    return leave();
}

} // namespace d012
