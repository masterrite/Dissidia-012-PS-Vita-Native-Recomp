// 0x088DBE64 by hand, with everything it calls (0x088DB650 and seven GU/VFPU helpers): the sprite parts'
// animation, for 0x088D16F4 (d012_native_088D16F4.hpp).
//
// 0x088DBE64(object, part list, parent matrix, a3, time) walks the list's tracks from the last: each track's
// keys (a table of offsets) are searched for the one whose span holds the time (or a looping key, flag 8),
// the key's position within it eased (flags 64, 128, 1024; else by the key's two weights at +56/+60), and the
// part's matrix built by 0x088DB650 (or set straight from the key, flags 64 and 16). A track with a child
// list recurses with the matrix, multiplied by the parent's; one without takes an 80-byte record from the
// list at [0x089D7830] (at most 170) and the matrix goes there. It returns the vertices the records' quads
// need (4 a quad, 4 or 8 more for some rects), or 0 when the records ran out.
//
// 0x088DB650(matrix, key, time) eases the key's offset (+24..+34) and scale (+40..+52) by the time, adds a
// sine wobble (kinds 2, 3; 0x089A2C70), and rotates by three angles (0x089A40C8, 0x089A4180, 0x089A4124,
// one set of offsets for each of kinds 1, 8 and the rest).
//
// Nothing in the subtree calls out, so the native never hands over. The VFPU is used through the same
// context calls as the generated code, so its registers and prefixes end as the game's code leaves them;
// the rest is plain C++. The frames are the game's (the matrices the children read are on its stack).
// Checked on the PC against the generated code (test 331 in vita/CHANGELOG.md).
//
// Test 331's check (each call made both ways on the Vita, the native's writes undone): 968,107 calls over
// Replays 23, 20, 19, 17 and other fights, 0 different.
#pragma once
#include "d012_natives_switch.hpp"

#include "psprecomp/corpus_abi.hpp"

#include <bit>
#include <cmath>
#include <cstdint>

namespace d012::parts {

using psprecomp::AllegrexContext;
using psprecomp::AotFastView;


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
    void wf(std::uint32_t b, std::int32_t o, float v) const { psprecomp::aot_at_storef(psprecomp::aot_host(ram, b), o, v); }
};

inline constexpr std::uint32_t kRecords = 0x089D7830u;  // the record list: [+16] records, [+20] how many
inline constexpr std::uint32_t kDegrees = 0x089CC260u;  // a float the angles are scaled by (pi)

[[gnu::always_inline]] inline float to_float(std::uint32_t w) { return static_cast<float>(static_cast<std::int32_t>(w)); }
[[gnu::always_inline]] inline std::uint32_t bits(float v) { return std::bit_cast<std::uint32_t>(v); }
[[gnu::always_inline]] inline float mul(float a, float b) { return psprecomp::psprecomp_mul_s(a, b); }
// c.eq.s
[[gnu::always_inline]] inline bool same(float a, float b) { return !(std::isnan(a) || std::isnan(b)) && a == b; }

// The state the walk carries: the context (for the VFPU and the FPU condition), memory and v1.
struct Walk {
    AllegrexContext &ctx;
    AotFastView &mem;
    Guest g;
    std::uint32_t v1;

    // Stores.
    [[gnu::always_inline]] void st32(std::uint32_t b, std::int32_t o, std::uint32_t v) { g.w32(b, o, v); }
    [[gnu::always_inline]] void st16(std::uint32_t b, std::int32_t o, std::uint32_t v) { g.w16(b, o, v); }
    [[gnu::always_inline]] void stf(std::uint32_t b, std::int32_t o, float v) { g.wf(b, o, v); }
    [[gnu::always_inline]] void mst32(std::uint32_t a, std::uint32_t v) { mem.aot_store32(a, v); }

    // lv.q / sv.q
    template <std::uint32_t R> void lvq(std::uint32_t a, std::int32_t o = 0) { ctx.load_vfpu_quad_ct<R>(mem, a, o); }
    template <std::uint32_t R> void svq(std::uint32_t a, std::int32_t o = 0) { ctx.store_vfpu_quad_ct<R>(mem, a, o); }
    // 0x089A3EBC: the identity at m (and in M000).
    void identity(std::uint32_t m) {
        ctx.execute_vfpu_matrix_init_ct<32u, 4u, 3u>();
        svq<0u>(m);
        svq<1u>(m, 16);
        svq<2u>(m, 32);
        svq<3u>(m, 48);
    }
    // 0x089A3FB8: d = a times b.
    void multiply(std::uint32_t d, std::uint32_t a, std::uint32_t b) {
        lvq<4u>(a);
        lvq<5u>(a, 16);
        lvq<6u>(a, 32);
        lvq<7u>(a, 48);
        lvq<8u>(b);
        lvq<9u>(b, 16);
        lvq<10u>(b, 32);
        lvq<11u>(b, 48);
        ctx.execute_vfpu_vmmul_ct<32u, 8u, 36u, 4u>();
        svq<0u>(d);
        svq<1u>(d, 16);
        svq<2u>(d, 32);
        svq<3u>(d, 48);
    }
    // The start of 0x089A40C8, 0x089A4180 and 0x089A4124: the angle, times 2/pi, in S100.
    void angle(float a) {
        ctx.set_vfpu_scalar_bits_ct<4u>(bits(a));
        const float c = std::bit_cast<float>(0x3F22F983u);
        const float vc[4]{c, c, c, c};
        ctx.write_vfpu_vector_with_destination_prefix_ct<36u, 1u>(vc);
        float s[4]{}, t[4]{}, d[4]{};
        ctx.read_vfpu_vector_ct<4u, 1u>(s);
        ctx.read_vfpu_vector_ct<36u, 1u>(t);
        d[0] = s[0] * t[0];
        ctx.write_vfpu_vector_ct<4u, 1u>(d);
    }
    // Their end: d = s times the rotation in M000 (s is never 0 here, kept as the game has it).
    void rotate_end(std::uint32_t d, std::uint32_t s) {
        if (s == 0u) {
            ctx.execute_vfpu_vmmov_ct<40u, 32u, 4u>();
        } else {
            lvq<4u>(s);
            lvq<5u>(s, 16);
            lvq<6u>(s, 32);
            lvq<7u>(s, 48);
            ctx.execute_vfpu_vmmul_ct<40u, 4u, 32u, 4u>();
        }
        svq<8u>(d);
        svq<9u>(d, 16);
        svq<10u>(d, 32);
        svq<11u>(d, 48);
    }
    void rotate_40C8(std::uint32_t m, float a) {   // 0x089A40C8
        angle(a);
        const auto turn = ctx.vfpu_turn_ct<4u>();
        ctx.execute_vfpu_vrot_ct<0u, 4u, 4u, 4u>(turn);
        ctx.execute_vfpu_vrot_ct<1u, 4u, 4u, 17u>(turn);
        ctx.set_vfpu_unit_ct<2u, 4u, 2u>();
        ctx.set_vfpu_unit_ct<3u, 4u, 3u>();
        rotate_end(m, m);
    }
    void rotate_4180(std::uint32_t m, float a) {   // 0x089A4180
        angle(a);
        ctx.set_vfpu_unit_ct<0u, 4u, 0u>();
        const auto turn = ctx.vfpu_turn_ct<4u>();
        ctx.execute_vfpu_vrot_ct<1u, 4u, 4u, 9u>(turn);
        ctx.execute_vfpu_vrot_ct<2u, 4u, 4u, 22u>(turn);
        ctx.set_vfpu_unit_ct<3u, 4u, 3u>();
        rotate_end(m, m);
    }
    void rotate_4124(std::uint32_t m, float a) {   // 0x089A4124
        angle(a);
        const auto turn = ctx.vfpu_turn_ct<4u>();
        ctx.execute_vfpu_vrot_ct<0u, 4u, 4u, 24u>(turn);
        ctx.set_vfpu_unit_ct<1u, 4u, 1u>();
        ctx.execute_vfpu_vrot_ct<2u, 4u, 4u, 2u>(turn);
        ctx.set_vfpu_unit_ct<3u, 4u, 3u>();
        rotate_end(m, m);
    }
    // 0x089A44AC, in place: the rotation part's rows crossed and normalized.
    void orthonormal(std::uint32_t m) {
        lvq<4u>(m);
        lvq<1u>(m, 16);
        lvq<6u>(m, 32);
        lvq<7u>(m, 48);
        {
            float v[4]{};
            ctx.write_vfpu_vector_with_destination_prefix_ct<35u, 3u>(v);
        }
        ctx.execute_vfpu_cross_quat_ct<2u, 4u, 1u, 3u>();
        ctx.execute_vfpu_cross_quat_ct<0u, 1u, 2u, 3u>();
        ctx.execute_vfpu_vdot_ct<4u, 0u, 0u, 3u, 228u, 228u, 0u>();
        ctx.execute_vfpu_vdot_ct<36u, 1u, 1u, 3u, 228u, 228u, 0u>();
        ctx.execute_vfpu_vdot_ct<68u, 2u, 2u, 3u, 228u, 228u, 0u>();
        {
            float s[4]{}, d[4]{};
            ctx.read_vfpu_vector_ct<4u, 3u>(s);
            for (std::uint32_t i = 0; i < 3u; ++i) d[i] = psprecomp::psp_maths::vrsq(s[i]);
            ctx.write_vfpu_vector_ct<5u, 3u>(d);
        }
        ctx.execute_vfpu_vscl_ct<0u, 0u, 5u, 3u, 228u, 228u, 0u>();
        ctx.execute_vfpu_vscl_ct<1u, 1u, 37u, 3u, 228u, 228u, 0u>();
        ctx.execute_vfpu_vscl_ct<2u, 2u, 69u, 3u, 228u, 228u, 0u>();
        svq<0u>(m);
        svq<1u>(m, 16);
        svq<2u>(m, 32);
        svq<7u>(m, 48);
    }

    // 0x089A2C70: sine, by range reduction and two polynomials. Leaves v1 as the game's code does.
    float sine(float x) {
        std::uint32_t sign = bits(x);
        float a = std::bit_cast<float>(sign & 0x7FFFFFFFu);
        float k = std::bit_cast<float>(0x40C90FDBu);   // 2 pi
        bool c = k < a;
        ctx.set_fpu_condition(c);
        if (c) {
            const float q = a / k;
            const float n = to_float(ctx.fpu_float_to_word_ct<1u>(q));
            a = a - mul(n, k);
        }
        k = std::bit_cast<float>(0x40490FDBu);   // pi
        c = k < a;
        ctx.set_fpu_condition(c);
        if (c) {
            a = a - k;
            sign = 0u - sign;
        }
        const float half = std::bit_cast<float>(0x3FC90FDBu);   // pi / 2
        c = half < a;
        ctx.set_fpu_condition(c);
        if (c) a = k - a;
        c = std::bit_cast<float>(0x3F6AD720u) < a;
        ctx.set_fpu_condition(c);
        float r;
        if (!c) {
            const float a2 = mul(a, a);
            const float p = mul(a2, std::bit_cast<float>(0xB94B9F27u)) + std::bit_cast<float>(0x3C08801Cu);
            const float q = mul(p, a2) + std::bit_cast<float>(0xBE2AAA98u);
            r = mul(mul(q, a2), a) + a;
        } else {
            const float b = half - a;
            const float b2 = mul(b, b);
            const float p = mul(b2, std::bit_cast<float>(0xBAB3D431u)) + std::bit_cast<float>(0x3D2AA6FBu);
            const float q = mul(p, b2) + std::bit_cast<float>(0xBEFFFFF9u);
            r = mul(q, b2) + 1.0f;
        }
        const std::uint32_t m = bits(r);
        v1 = m;
        sign &= ~0x7FFFFFFFu;
        if (m == 0u) return r;
        return std::bit_cast<float>(m | sign);
    }

    // a + (b - a) t, from two halfwords.
    float ease16(std::uint32_t n, std::int32_t from, std::int32_t to, float t) const {
        const std::uint32_t a = g.s16(n, from);
        return to_float(a) + mul(to_float(g.s16(n, to) - a), t);
    }
    // One of 0x088DB650's angles: (360 turns + end - start) t + start, times [kDegrees], over 180.
    float turn(std::uint32_t n, std::int32_t turns, std::int32_t end, std::int32_t start, float t) const {
        const std::uint32_t s = g.s16(n, start);
        const std::uint32_t whole = g.s16(n, turns) * 360u + g.s16(n, end) - s;
        const float x = mul(t, to_float(whole)) + to_float(s);
        return mul(x, g.f32(kDegrees, 0)) / std::bit_cast<float>(0x43340000u);
    }

    // 0x088DB650.
    void part_matrix(std::uint32_t m, std::uint32_t n, float t) {
        identity(m);
        std::uint32_t x = g.s16(n, 24), y = g.s16(n, 26);
        bool flag32;
        if ((g.u16(n, 6) & 512u) != 0u) {
            st16(n, 12, x);
            flag32 = (g.u16(n, 6) & 32u) != 0u;
            st16(n, 14, y);
        } else {
            const std::uint32_t x1 = g.s16(n, 32), y1 = g.s16(n, 34);
            const float fx = to_float(x) + mul(to_float(x1 - x), t);
            const float fy = to_float(y) + mul(to_float(y1 - y), t);
            flag32 = (g.u16(n, 6) & 32u) != 0u;
            st16(n, 12, ctx.fpu_float_to_word_ct<1u>(fx));
            st16(n, 14, ctx.fpu_float_to_word_ct<1u>(fy));
        }
        if (!flag32) {
            float a = g.f32(n, 40);
            stf(m, 0, a + mul(g.f32(n, 48) - a, t));
            a = g.f32(n, 44);
            stf(m, 20, a + mul(g.f32(n, 52) - a, t));
        }
        const std::uint32_t kind = g.u8(n, 5);
        if (kind == 2u || kind == 3u) {   // the wobble
            for (int axis = 0; axis < 2; ++axis) {
                const std::uint32_t amount = g.s16(n, 64 + 2 * axis);
                if (amount == 0u) continue;
                const float size = ease16(n, 72 + 2 * axis, 76 + 2 * axis, t);
                const float k = g.f32(kDegrees, 0);
                const float phase = mul(to_float(g.s16(n, 68 + 2 * axis)), k);
                const float at = mul(mul(to_float(amount + amount), t), k) + mul(phase, std::bit_cast<float>(0x3F000000u));
                const float base = to_float(g.s16(n, 12 + 2 * axis));
                const float s = sine(at);
                st16(n, 12 + 2 * axis, ctx.fpu_float_to_word_ct<1u>(base + mul(size, s)));
            }
        }
        if ((g.u16(n, 6) & 16u) != 0u) {   // set from the key
            stf(m, 48, to_float(g.s16(n, 12)));
            stf(m, 52, to_float(g.s16(n, 14)));
            stf(n, 8, t);
            stf(n, 16, g.f32(m, 0));
            stf(n, 20, g.f32(m, 20));
            return;
        }
        // Move and three angles; where they are by kind.
        std::int32_t move, a1, a2, a3;   // the move's first halfword, and each angle's turns
        const std::uint32_t k2 = g.u8(n, 5);
        if (k2 == 1u) {
            move = 82;
            a1 = 68;
        } else if (k2 == 8u) {
            move = 74;
            a1 = 60;
        } else {
            move = 98;
            a1 = 84;
        }
        a2 = a1 - 4;
        a3 = a1 - 2;
        stf(m, 48, ease16(n, move, move + 4, t));
        stf(m, 52, ease16(n, move + 2, move + 6, t));
        // Each angle: turns at a, end at a + 12, start at a + 6.
        float r = turn(n, a1, a1 + 12, a1 + 6, t);
        bool zero = same(r, 0.0f);
        ctx.set_fpu_condition(zero);
        if (!zero) rotate_40C8(m, r);
        r = turn(n, a2, a2 + 12, a2 + 6, t);
        zero = same(r, 0.0f);
        ctx.set_fpu_condition(zero);
        if (!zero) rotate_4180(m, r);
        r = turn(n, a3, a3 + 12, a3 + 6, t);
        zero = same(r, 0.0f);
        ctx.set_fpu_condition(zero);
        if (!zero) rotate_4124(m, r);
        const float mx = g.f32(m, 48) + to_float(g.s16(n, 12));
        const float my = g.f32(m, 52);
        stf(m, 48, mx);
        stf(m, 52, my + to_float(g.s16(n, 14)));
    }

    // The easing of a key's position u (flags 128 and 64 leave it; 1024: 0.3 and 0.7 weights; else the key's).
    float ease(std::uint32_t n, float u) const {
        const std::uint32_t f = g.u16(n, 6);
        if ((f & 128u) != 0u || (f & 64u) != 0u) return u;
        const float v = 1.0f - u;
        const float three = std::bit_cast<float>(0x40400000u);
        float w1, w2;
        if ((f & 1024u) != 0u) {
            w1 = std::bit_cast<float>(0x3E99999Au);
            w2 = std::bit_cast<float>(0x3F333333u);
        } else {
            w1 = g.f32(n, 56);
            w2 = g.f32(n, 60);
        }
        const float a = mul(mul(mul(u, three), v), v);
        const float b = mul(mul(mul(v, three), u), u);
        return (mul(a, w1) + mul(b, w2)) + mul(mul(u, u), u);
    }
    // Flags 64, or 16 with the key's time at +8 equal to u: the matrix straight from the key.
    bool from_key(std::uint32_t n, float u) {
        if ((g.u16(n, 6) & 64u) != 0u) return true;
        if ((g.u16(n, 6) & 16u) == 0u) return false;
        const bool e = same(g.f32(n, 8), u);
        ctx.set_fpu_condition(e);
        return e;
    }
    void key_matrix(std::uint32_t m, std::uint32_t n) {
        identity(m);
        stf(m, 0, g.f32(n, 16));
        stf(m, 20, g.f32(n, 20));
        stf(m, 48, to_float(g.s16(n, 12)));
        stf(m, 52, to_float(g.s16(n, 14)));
    }
    // A record from the list, or 0.
    std::uint32_t record() {
        const std::uint32_t list = g.u32(kRecords, 0);
        const std::uint32_t used = g.u32(list, 20);
        if (static_cast<std::int32_t>(used) >= 170) return 0u;
        const std::uint32_t r = g.u32(list, 16) + (used << 6u) + (used << 4u);
        st32(list, 20, used + 1u);
        return r;
    }

    // 0x088DBE64. sp is the caller's; returns v0.
    std::uint32_t walk(std::uint32_t object, std::uint32_t parts, std::uint32_t parent, std::uint32_t a3, float time,
                       std::uint32_t sp) {
        const std::uint32_t frame = sp - 176u;
        std::uint32_t count = 0u;
        for (std::int32_t track = static_cast<std::int32_t>(g.u8(parts, 0)) - 1; track >= 0; --track) {
            const std::uint32_t entry = g.u32(parts, 12) + (static_cast<std::uint32_t>(track) << 3u);
            if (g.u8(entry, 0) == 255u) continue;
            {
                const std::uint32_t keys = g.u32(entry, 4);
                if ((g.u16(keys + g.s16(keys, 0), 6) & 1u) != 0u) continue;
            }
            // The track's child list, if it has one.
            std::uint32_t child = 0u;
            if (!(static_cast<std::int32_t>(g.u8(entry, 0)) < static_cast<std::int32_t>(g.s16(object, 24)))) {
                const std::uint32_t table = g.u32(object, 12);
                const std::uint32_t i = g.u8(entry, 0) - g.s16(object, 24);
                if (static_cast<std::int32_t>(i) < static_cast<std::int32_t>(g.u32(table, 44)))
                    child = g.u32(table, 12) + ((i << 5u) - (i << 2u));
            }
            for (std::uint32_t k = 0; static_cast<std::int32_t>(k) < static_cast<std::int32_t>(g.u8(entry, 1)); ++k) {
                const std::uint32_t base = g.u32(entry, 4);
                const std::uint32_t n = base + g.s16(base + k + k, 0);
                float u;
                bool looped;
                if ((g.u16(n, 6) & 8u) != 0u) {   // looping
                    looped = true;
                    if ((g.u16(n, 6) & 64u) != 0u) {
                        u = 0.0f;
                    } else {
                        const std::uint32_t whole = ctx.fpu_float_to_word_ct<1u>(time);
                        const std::int32_t period = static_cast<std::int32_t>(g.s16(n, 2));
                        const std::int32_t w = static_cast<std::int32_t>(whole);
                        std::int32_t rest;
                        if (period == 0) rest = w;
                        else if (w == static_cast<std::int32_t>(0x80000000u) && period == -1) rest = 0;
                        else rest = w % period;
                        const float p = to_float(static_cast<std::uint32_t>(period));
                        u = ((time - to_float(whole)) + to_float(static_cast<std::uint32_t>(rest))) / p;
                        u = ease(n, u);
                    }
                } else {
                    looped = false;
                    float at = to_float(g.s16(n, 0));
                    bool c = at <= time;
                    ctx.set_fpu_condition(c);
                    if (!c) break;
                    at = to_float(g.s16(n, 2));
                    c = at < time;
                    ctx.set_fpu_condition(c);
                    if (c) continue;   // past this key
                    if ((g.u16(n, 6) & 64u) != 0u) {
                        u = 0.0f;
                    } else {
                        const std::uint32_t span = g.s16(n, 2) - g.s16(n, 0);
                        if (span == 0u) {
                            u = 0.0f;
                        } else {
                            const std::uint32_t s = g.s16(n, 0);
                            u = (time - to_float(s)) / to_float(g.s16(n, 2) - s);
                        }
                        u = ease(n, u);
                    }
                }
                const std::uint32_t local = looped ? frame : frame + 64u;
                if (child != 0u) {
                    if (from_key(n, u)) key_matrix(local, n);
                    else part_matrix(local, n, u);
                    if (parent != 0u) multiply(local, local, parent);
                    const float t = mul(to_float(g.s16(child, 2)), u);
                    count += walk(object, child, local, a3, t, frame);
                    break;
                }
                const std::uint32_t r = record();
                if (r == 0u) return 0u;
                st32(r, 0, entry);
                st32(r, 4, n);
                stf(r, 12, u);
                st32(r, 8, a3);
                if (looped) {
                    if (from_key(n, u)) key_matrix(r + 16u, n);
                    else part_matrix(r + 16u, n, u);
                    if (parent != 0u) multiply(r + 16u, r + 16u, parent);
                    break;
                }
                // The vertices the element's quads will need.
                {
                    const std::uint32_t table = g.u32(object, 12);
                    const std::uint32_t list_index = g.u8(entry, 0);
                    std::uint32_t list = 0u;
                    if (static_cast<std::int32_t>(list_index) < static_cast<std::int32_t>(g.u32(table, 36)))
                        list = g.u32(table, 4) + (list_index << 3u);
                    for (std::uint32_t q = 0; static_cast<std::int32_t>(q) < static_cast<std::int32_t>(g.u32(list, 0)); ++q) {
                        const std::uint32_t ti = g.u8(g.u32(list, 4) + q * 10u, 1);
                        std::uint32_t rect = 0u;
                        if (static_cast<std::int32_t>(ti) < static_cast<std::int32_t>(g.u32(table, 32)) &&
                            g.s16(g.u32(table, 0) + (ti << 2u), 0) == 1u)
                            rect = g.u32(table, 0) + g.s16(g.u32(table, 0) + (ti << 2u), 2);
                        if (rect != 0u) {
                            bool c = same(g.f32(rect, 24), 0.0f);
                            ctx.set_fpu_condition(c);
                            if (!c) count += 4u;
                            c = same(g.f32(rect, 28), 0.0f);
                            ctx.set_fpu_condition(c);
                            if (!c) {
                                c = same(g.f32(rect, 24), 0.0f);
                                ctx.set_fpu_condition(c);
                                count += 4u;
                                if (!c) count += 4u;
                            }
                        }
                        count += 4u;
                    }
                }
                if (from_key(n, u)) key_matrix(r + 16u, n);
                else part_matrix(r + 16u, n, u);
                if (parent != 0u) {
                    multiply(r + 16u, r + 16u, parent);
                    orthonormal(r + 16u);
                }
                break;
            }
        }
        return count;
    }
};

} // namespace d012::parts

namespace d012 {

// 0x088DBE64, entered at its start.
inline bool native_088DBE64(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    if (!natives_on()) return false;
    parts::Walk w{ctx, memory, parts::Guest{memory.ram_base()}, ctx.gpr[3]};
    const std::uint32_t v0 = w.walk(ctx.gpr[4], ctx.gpr[5], ctx.gpr[6], ctx.gpr[7], ctx.fpr[12], ctx.gpr[29]);
    ctx.gpr[2] = v0;
    ctx.gpr[3] = w.v1;
    ctx.pc = ctx.gpr[31];
    return true;
}

} // namespace d012
