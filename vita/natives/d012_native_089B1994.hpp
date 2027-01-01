// 0x089B1994 by hand: the animation evaluator.
//
// Advances the clip's time, then for each channel finds its bone and blend weight, finds the keyframes
// around the time (starting from a cursor saved per channel), interpolates, and blends the result into the
// bone. Channels of the other kind go to 0x089B9150.
//
// It has to match the generated code in everything callers and callees can see: v0, v1, s0-s7, gp, sp, fp,
// f20-f31 at the return, the arguments at each call, and memory outside its own stack frame. Stack slots and
// scratch registers live in locals. Before calling out, it writes the full guest state the generated code
// expects at that call's return label, so if the call doesn't come back (a thread switch, or the call chain
// getting too deep) the generated code can carry on from there.
#pragma once
#include "d012_natives_switch.hpp"

#include "d012_vfpu_local.hpp"
#include "psprecomp/corpus_abi.hpp"

#include <bit>
#include <cstdint>
#include <cmath>
#include <cstring>

namespace d012::anim {

using psprecomp::AllegrexContext;
using psprecomp::AotFastView;
using psprecomp::CorpusRuntime;

// Guest memory accessed the way the generated code does it: base register masked into the RAM window, then
// the offset added. lw a0, 200(s3) is (bone, 200), not (bone + 200, 0); the two differ at the window's edge.
struct Guest {
    std::uint8_t *ram;
    [[nodiscard]] std::uint32_t u32(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_load32(psprecomp::aot_host(ram, b), o); }
    [[nodiscard]] std::uint32_t u16(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_load16(psprecomp::aot_host(ram, b), o); }
    [[nodiscard]] std::uint32_t u8(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_load8(psprecomp::aot_host(ram, b), o); }
    [[nodiscard]] float f32(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_loadf(psprecomp::aot_host(ram, b), o); }
    void w32(std::uint32_t b, std::int32_t o, std::uint32_t v) const { psprecomp::aot_at_store32(psprecomp::aot_host(ram, b), o, v); }
    void w16(std::uint32_t b, std::int32_t o, std::uint32_t v) const { psprecomp::aot_at_store16(psprecomp::aot_host(ram, b), o, v); }
    void wf(std::uint32_t b, std::int32_t o, float v) const { psprecomp::aot_at_storef(psprecomp::aot_host(ram, b), o, v); }
};

// 0x089B1960: a key time from half to float. The game's version: exponent + 112 unless the value is +-0,
// no special cases.
[[gnu::always_inline]] inline float half_to_float(std::uint32_t h) {
    std::uint32_t e = (h >> 10u) & 0x1Fu;
    if ((h & 0x7FFFu) != 0u) e += 112u;
    return std::bit_cast<float>(((h & 0x8000u) << 16u) | ((h & 0x3FFu) << 13u) | (e << 23u));
}

// The loop's state. The comments say where the game keeps each value.
struct Loop {
    std::uint32_t object;   // fp
    std::uint32_t state;    // s0, the animation state
    std::uint32_t flags;    // sp+12
    std::uint32_t mode;     // sp+16, blend mode (a3 & 0xFF)
    std::uint32_t count;    // sp+20
    std::uint32_t i;        // sp+8
    std::uint32_t record;   // a2, this channel's 16-byte record
    std::uint32_t cursor;   // s5, this channel's key cursor (u16)
    float time;             // f23
    float weight_default;   // f24, copied from the f13 argument
    float one;              // f25, 1.0 from 0x089D21AC
    // s registers the evaluation uses as scratch. They carry over from one channel to the next like the
    // game's do: s0 starts as the state pointer, the rest as the caller left them.
    std::uint32_t s0, s2, s4, s6, s7;
};

// VFPU register lane indices, worked out at compile time.
struct VfpuLanes {
    std::size_t at[4];
};
constexpr VfpuLanes vfpu_lanes(std::uint32_t r, std::uint32_t n) {
    VfpuLanes l{};
    for (std::uint32_t i = 0; i < n; ++i) l.at[i] = psprecomp::AllegrexContext::vfpu_vector_lane_index(r, n, i);
    return l;
}
constexpr std::size_t vfpu_scalar(std::uint32_t r) { return psprecomp::AllegrexContext::vfpu_vector_lane_index(r, 1, 0); }

// Evaluating one channel, written from what the game computes.
//
// evaluate_native covers the common case: half-float keys, interpolation types 0, 1 and 4 (plus the types
// that leave C000 alone), any target kind except 73/74, plain or weighted writes. It keeps the 32 VFPU lanes
// it needs in a local array and writes back only the lanes the game's code would have written, with the same
// values. evaluate_rare covers the rest (float keys, cubic and type 3 keys, Euler angles, weighted
// quaternions) on a full local copy of lanes 0-31. Same float operations in the same order as the game's
// code. Both decline only when a VFPU prefix is pending; the generated statements run then.
// A key's four half-float values at +2..+9, converted the way vh2f does.
[[gnu::always_inline]] inline void half_values(const Guest &g, std::uint32_t key, float *out) {
    const auto *const p = psprecomp::aot_host(g.ram, key);
    const auto h = [](std::uint32_t x) {
        return std::bit_cast<float>(psprecomp::AllegrexContext::vfpu_expand_half_bits(static_cast<std::uint16_t>(x)));
    };
    out[0] = h(psprecomp::aot_at_load16(p, 2));
    out[1] = h(psprecomp::aot_at_load16(p, 4));
    out[2] = h(psprecomp::aot_at_load16(p, 6));
    out[3] = h(psprecomp::aot_at_load16(p, 8));
}

[[gnu::noinline]] inline bool evaluate_rare(const Guest &g, Loop &l, std::uint32_t end, std::uint32_t bone,
                                              float weight, AllegrexContext &ctx) {
    const std::uint32_t format = g.u16(end, -8);
    const std::uint32_t type = format & 0xFu;
    const std::uint32_t kind = g.u8(end, -3);
    const bool weighted = weight < l.one;   // c.lt.s: false for NaN
    if (!ctx.vfpu_prefixes_default()) return false;
    const bool half = (format & 0x80u) != 0u;   // half-float keys, otherwise floats
    // These need the whole local lane copy, read from the context first and written back whole.
    const bool rare = !half || type == 2u || type == 3u || kind == 73u || kind == 74u || (weighted && kind == 75u);

    // Find the keys around the time (L_089B1BD0 to L_089B1C9C).
    std::uint32_t key, second;
    float fraction = 0.0f;
    const std::uint32_t count = g.u16(end, -6);
    if (count < 2u) {   // L_089B2374 / L_089B2364: first key, fraction 0
        key = second = g.u32(end, -12);
        if (half) l.s0 = key;
    } else if (!half) {   // L_089B1E14: same search on float times, using caller-saved registers
        const std::uint32_t keys = g.u32(end, -12);
        // A key is its time followed by one value per component (three for type 2: value, in and out
        // tangent; five for type 3).
        const std::uint32_t n = g.u8(end, -4) * (type == 2u ? 3u : type == 3u ? 5u : 1u);
        const std::uint32_t stride = (n << 2u) + 4u;
        {
            const std::int64_t product = static_cast<std::int64_t>(static_cast<std::int32_t>(stride)) *
                                         static_cast<std::int64_t>(static_cast<std::int32_t>(count - 1u));
            const std::uint64_t result = ((static_cast<std::uint64_t>(ctx.hi) << 32u) | keys) + static_cast<std::uint64_t>(product);
            ctx.lo = static_cast<std::uint32_t>(result);
            ctx.hi = static_cast<std::uint32_t>(result >> 32u);
        }
        const std::uint32_t last = ctx.lo;
        const float t = l.time;
        std::uint32_t k0 = keys + g.u16(l.cursor, 0);
        if (k0 < last) k0 += stride;
        std::uint32_t step = stride;
        float upper = g.f32(k0, 0), lower = upper;
        if (upper <= t) {   // search forwards (L_089B1F8C)
            if (!(k0 < last)) {
                step = 0u;
            } else {
                for (;;) {
                    const float next = g.f32(k0 + step, 0);
                    upper = next;
                    if (t < next) break;
                    lower = next;
                    k0 += step;
                    if (!(k0 < last)) { step = 0u; break; }
                }
            }
        } else if (keys < k0) {   // search backwards (L_089B1E64)
            for (;;) {
                k0 -= step;
                lower = g.f32(k0, 0);
                if (lower <= t) break;
                upper = lower;
                if (!(keys < k0)) { step = 0u; break; }
            }
        } else {
            step = 0u;
        }
        g.w16(l.cursor, 0, k0 - keys);   // L_089B1E88
        second = k0;
        if (!(t == lower)) {
            second = step + k0;
            if (second != k0) fraction = (t - lower) / (upper - lower);
        }
        key = k0;
    } else {
        const std::uint32_t keys = g.u32(end, -12);
        const std::uint32_t n = g.u8(end, -4) * (type == 2u ? 3u : type == 3u ? 5u : 1u);
        const std::uint32_t stride = static_cast<std::uint32_t>(static_cast<std::int32_t>((n << 2u) + 4u) >> 1);
        {   // mtlo s7; madd s4, count - 1; mflo s6
            const std::int64_t product = static_cast<std::int64_t>(static_cast<std::int32_t>(stride)) *
                                         static_cast<std::int64_t>(static_cast<std::int32_t>(count - 1u));
            const std::uint64_t result = ((static_cast<std::uint64_t>(ctx.hi) << 32u) | keys) + static_cast<std::uint64_t>(product);
            ctx.lo = static_cast<std::uint32_t>(result);
            ctx.hi = static_cast<std::uint32_t>(result >> 32u);
        }
        const std::uint32_t last = ctx.lo;
        const float t = l.time;
        std::uint32_t s0 = keys + g.u16(l.cursor, 0);
        if (s0 < last) s0 += stride;
        std::uint32_t s2 = l.s2, s4 = stride;
        float f21 = half_to_float(g.u16(s0, 0)), f20 = f21;
        if (f21 <= t) {   // search forwards (L_089B2028)
            s2 = s0;
            if (!(s0 < last)) {
                s4 = 0u;
            } else {
                for (;;) {
                    s2 += s4;
                    f21 = half_to_float(g.u16(s2, 0));
                    if (t < f21) break;
                    f20 = f21;
                    s0 = s2;
                    if (!(s2 < last)) { s4 = 0u; break; }
                }
            }
        } else if (keys < s0) {   // search backwards (L_089B1FF4)
            for (;;) {
                s0 -= s4;
                f20 = half_to_float(g.u16(s0, 0));
                if (f20 <= t) break;
                f21 = f20;
                if (!(keys < s0)) { s4 = 0u; break; }
            }
        } else {
            s4 = 0u;
        }
        g.w16(l.cursor, 0, s0 - keys);   // L_089B1C70
        second = s0;
        if (!(t == f20)) {
            second = s4 + s0;
            if (second != s0) fraction = (t - f20) / (f21 - f20);
        }
        key = s0;
        l.s0 = s0, l.s2 = s2, l.s4 = s4, l.s6 = last, l.s7 = keys;
    }

    // The values (L_089B1C9C, L_089B2114), worked on a local copy of VFPU lanes 0-31.
    static constexpr VfpuLanes q0 = vfpu_lanes(0, 4), q4 = vfpu_lanes(4, 4), q5 = vfpu_lanes(5, 4), q6 = vfpu_lanes(6, 4),
                        q7 = vfpu_lanes(7, 4), q2 = vfpu_lanes(2, 4), q3 = vfpu_lanes(3, 4), p1 = vfpu_lanes(1, 2);
    static constexpr VfpuLanes p36 = vfpu_lanes(36, 2), p37 = vfpu_lanes(37, 2), p38 = vfpu_lanes(38, 2), p39 = vfpu_lanes(39, 2);
    static constexpr VfpuLanes q1 = vfpu_lanes(1, 4), p65 = vfpu_lanes(65, 2), p96 = vfpu_lanes(96, 2), p97 = vfpu_lanes(97, 2),
                        p98 = vfpu_lanes(98, 2), p103 = vfpu_lanes(103, 2), t0 = vfpu_lanes(0, 3), t2 = vfpu_lanes(2, 3),
                        t3 = vfpu_lanes(3, 3), t4 = vfpu_lanes(4, 3), t5 = vfpu_lanes(5, 3), t6 = vfpu_lanes(6, 3),
                        t7 = vfpu_lanes(7, 3);
    static constexpr std::size_t s0 = vfpu_scalar(0), s1 = vfpu_scalar(1), s2 = vfpu_scalar(2), s3 = vfpu_scalar(3),
                          s32 = vfpu_scalar(32), s33 = vfpu_scalar(33), s34 = vfpu_scalar(34), s35 = vfpu_scalar(35),
                          s64 = vfpu_scalar(64), s66 = vfpu_scalar(66), s67 = vfpu_scalar(67), s96 = vfpu_scalar(96);
    static_assert(q1.at[3] < 32 && p65.at[1] < 32 && p96.at[1] < 32 && p97.at[1] < 32 && p98.at[1] < 32 &&
                  p103.at[1] < 32 && t7.at[2] < 32 && s67 < 32 &&
                  psprecomp::AllegrexContext::vfpu_matrix_index(36u, 4u, 3u, 3u) < 32);
    static_assert(q0.at[3] < 32 && q4.at[3] < 32 && q5.at[3] < 32 && q6.at[3] < 32 && q7.at[3] < 32 && q2.at[3] < 32 &&
                  q3.at[3] < 32 && s66 < 32 && s96 < 32 && p36.at[1] < 32 && p39.at[1] < 32);
    float v[32];
    if (rare) {
        for (std::size_t i = 0; i < 32u; ++i) v[i] = ctx.vfpu[i];
    }
    enum : unsigned { kQ0 = 1u, kQ4 = 2u, kQ5 = 4u, kQ6 = 8u, kQ7 = 16u, kS1 = 32u, kSlerpA = 64u, kSlerpB = 128u };
    unsigned written = 0u;   // which lanes go back to the context
    std::uint32_t cc = ctx.vfpu_ctrl[3];
    bool prefixes_eaten = false;
    // A key's four values: half floats at +2..+9, or floats at +4..+19.
    const auto key_values = [&](std::uint32_t at, float *out) {
        if (half) {
            half_values(g, at, out);
        } else {
            for (int i = 0; i < 4; ++i) out[i] = g.f32(at, 4 + 4 * i);
        }
    };
    const auto vocp = [](float x) {   // 1 - x (the forced -S + ONE)
        const float source = -x;
        return std::isnan(source) ? std::fabs(source) : 1.0f + source;
    };
    // Slerp from quad 4 to quad 5 into quad 0 (L_089B212C for keys, L_089B2424 for weighted quaternions).
    // Leaves quads 6 and 7, the scratch scalars and the condition codes the way the game's code does.
    const auto slerp = [&](float fraction) {
            v[s35] = std::bit_cast<float>(0x3F3504F3u);   // vcst
            v[s3] = std::bit_cast<float>(0x3F7F8000u);    // vfim 15356
            v[s2] = psprecomp::vfpu_saturate_m1_1(vf::quad_dot(v, q4, q5));
            for (int i = 0; i < 4; ++i) {
                const float x = v[q5.at[i]], y = v[q4.at[i]];
                v[q6.at[i]] = x - y;
                v[q7.at[i]] = x + y;
            }
            {   // vcmp lt, quad 2 (S prefix 0x400) against quad 3 (T prefix 0x28010)
                float s[4], t[4];
                for (int i = 0; i < 4; ++i) s[i] = v[q2.at[i]], t[i] = v[q3.at[i]];
                ctx.apply_vfpu_source_prefix_ct<4u, 0u, 0x00000400u>(s);
                ctx.apply_vfpu_source_prefix_ct<4u, 1u, 0x00028010u>(t);
                const bool r0 = s[0] < t[0], r1 = s[1] < t[1], r2 = s[2] < t[2], r3 = s[3] < t[3];
                const std::uint32_t update = static_cast<std::uint32_t>(r0) | static_cast<std::uint32_t>(r1) << 1u |
                                             static_cast<std::uint32_t>(r2) << 2u | static_cast<std::uint32_t>(r3) << 3u |
                                             static_cast<std::uint32_t>(r0 || r1 || r2 || r3) << 4u |
                                             static_cast<std::uint32_t>(r0 && r1 && r2 && r3) << 5u;
                cc = (cc & ~0x3Fu) | update;
            }
            v[s33] = fraction;               // mtv t2, 33
            v[s66] = v[s2] * v[s2];          // vmul
            if (((cc >> 3u) & 1u) != 0u) {   // vcmov 5, 5 (S prefix: negate all), cc 3
                float s[4];
                for (int i = 0; i < 4; ++i) s[i] = v[q5.at[i]];
                ctx.apply_vfpu_source_prefix_ct<4u, 0u, 0x000F00E4u>(s);
                for (int i = 0; i < 4; ++i) v[q5.at[i]] = s[i];
            }
            {
                const float scale = v[s33];
                for (int i = 0; i < 4; ++i) v[q6.at[i]] *= scale;
                for (int i = 0; i < 4; ++i) v[q7.at[i]] *= scale;
            }
            const auto vocp = [](float x) {   // 1 - x (the forced -S + ONE)
                const float source = -x;
                return std::isnan(source) ? std::fabs(source) : 1.0f + source;
            };
            v[s66] = vocp(v[s66]);
            prefixes_eaten = true;
            written |= kQ0 | kQ4 | kQ5 | kQ6 | kQ7 | kSlerpA;
            for (int i = 0; i < 4; ++i) v[q0.at[i]] = v[q4.at[i]] + v[q6.at[i]];
            if (((cc >> 0u) & 1u) != 0u) {
                for (int i = 0; i < 4; ++i) v[q0.at[i]] = v[q4.at[i]] - v[q7.at[i]];
                if (((cc >> 1u) & 1u) == 0u) {   // L_089B21B8: the slerp itself
                    v[s34] = psprecomp::psp_maths::vasin(v[s2]);
                    v[s66] = psprecomp::psp_maths::vsqrt(v[s66]);
                    v[s1] = vocp(v[s33]);
                    {
                        float s[4]{v[s34]};
                        ctx.apply_vfpu_source_prefix_ct<1u, 0u, 0x00000100u>(s);
                        v[s34] = vocp(s[0]);
                    }
                    if (((cc >> 2u) & 1u) == 0u) v[s34] = psprecomp::psp_maths::vasin(v[s66]);
                    {
                        const float scale = v[s34];
                        v[p1.at[0]] *= scale;
                        v[p1.at[1]] *= scale;
                    }
                    v[s34] = psprecomp::psp_maths::vsin(v[s34]);
                    v[s1] = psprecomp::psp_maths::vsin(v[s1]);
                    v[s33] = psprecomp::psp_maths::vsin(v[s33]);
                    v[s34] = psprecomp::psp_maths::vrcp(v[s34]);
                    {
                        const float t0 = v[p1.at[0]], t1 = v[p1.at[1]];
                        const float r0 = psprecomp::psp_maths::vdot2(v[p36.at[0]], v[p36.at[1]], t0, t1);
                        const float r1 = psprecomp::psp_maths::vdot2(v[p37.at[0]], v[p37.at[1]], t0, t1);
                        const float r2 = psprecomp::psp_maths::vdot2(v[p38.at[0]], v[p38.at[1]], t0, t1);
                        const float r3 = psprecomp::psp_maths::vdot2(v[p39.at[0]], v[p39.at[1]], t0, t1);
                        v[s0] = r0, v[s32] = r1, v[s64] = r2, v[s96] = r3;
                    }
                    {
                        const float scale = v[s34];
                        for (int i = 0; i < 4; ++i) v[q0.at[i]] *= scale;
                    }
                    written |= kSlerpB;
                }
            }
    };
    if (type == 0u) {   // L_089B1CB0 / L_089B1EC8: the key's values as they are
        float a[4];
        key_values(key, a);
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = a[i];
        written = kQ0;
    } else if (type == 1u) {   // L_089B23D0 / L_089B2394: lerp, q4 + (q5 - q4) * fraction
        float a[4], b[4];
        key_values(key, a);
        key_values(second, b);
        for (int i = 0; i < 4; ++i) v[q4.at[i]] = a[i], v[q5.at[i]] = b[i] - a[i];
        v[s1] = fraction;
        for (int i = 0; i < 4; ++i) v[q5.at[i]] *= v[s1];
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = v[q4.at[i]] + v[q5.at[i]];
        written = kQ0 | kQ4 | kQ5 | kS1;
    } else if (type == 2u) {   // L_089B256C / L_089B24EC: cubic Bezier
        // Control points are key, key + out tangent, next + in tangent, next. The weights (1-t)^3, t^3,
        // 3t(1-t)^2 and 3t^2(1-t) are built in quad 1 and applied with vtfm4 by M_36.
        for (int c = 0; c < 4; ++c) {
            if (half) {
                const auto h = [&](std::uint32_t at, std::int32_t o) {
                    return std::bit_cast<float>(
                        psprecomp::AllegrexContext::vfpu_expand_half_bits(static_cast<std::uint16_t>(g.u16(at, o))));
                };
                v[q4.at[c]] = h(key, 2 + 6 * c);
                v[q5.at[c]] = h(second, 2 + 6 * c);
                v[q6.at[c]] = h(key, 6 + 6 * c);
                v[q7.at[c]] = h(second, 4 + 6 * c);
            } else {
                v[q4.at[c]] = g.f32(key, 4 + 12 * c);
                v[q5.at[c]] = g.f32(second, 4 + 12 * c);
                v[q6.at[c]] = g.f32(key, 12 + 12 * c);
                v[q7.at[c]] = g.f32(second, 8 + 12 * c);
            }
        }
        for (int i = 0; i < 4; ++i) v[q6.at[i]] = v[q6.at[i]] + v[q4.at[i]];
        for (int i = 0; i < 4; ++i) v[q7.at[i]] = v[q7.at[i]] + v[q5.at[i]];
        v[s33] = fraction;
        v[s1] = vocp(v[s33]);
        {   // vscl by the T prefix constant 0xFF00, which is 3 in every lane
            float k[4]{};
            ctx.apply_vfpu_source_prefix_ct<4u, 1u, 0x0000FF00u>(k);
            for (int i = 0; i < 4; ++i) v[q6.at[i]] = v[q6.at[i]] * k[i];
            for (int i = 0; i < 4; ++i) v[q7.at[i]] = v[q7.at[i]] * k[i];
        }
        {
            const float x = v[p1.at[0]], y = v[p1.at[1]];
            v[p65.at[0]] = x * x;
            v[p65.at[1]] = y * y;
        }
        {   // vmul quad 1 by itself with swizzles 0x14 and 0xEE
            float a[4], b[4];
            for (int i = 0; i < 4; ++i) a[i] = b[i] = v[q1.at[i]];
            ctx.apply_vfpu_source_prefix_ct<4u, 0u, 0x00000014u>(a);
            ctx.apply_vfpu_source_prefix_ct<4u, 1u, 0x000000EEu>(b);
            for (int i = 0; i < 4; ++i) v[q1.at[i]] = a[i] * b[i];
        }
        {   // vtfm4 C000 = M_36 x quad 1, each row summed from 0 in column order
            float m[16], t[4], r[4];
            for (std::uint32_t row = 0; row < 4u; ++row)
                for (std::uint32_t col = 0; col < 4u; ++col)
                    m[row * 4u + col] = v[psprecomp::AllegrexContext::vfpu_matrix_index(36u, 4u, row, col)];
            for (int i = 0; i < 4; ++i) t[i] = v[q1.at[i]];
            for (int row = 0; row < 4; ++row) r[row] = psprecomp::psp_maths::vdot<4u>(m + row * 4, t);
            for (int i = 0; i < 4; ++i) v[q0.at[i]] = r[i];
        }
        prefixes_eaten = true;
    } else if (type == 4u) {   // L_089B212C / L_089B221C: slerp
        float a[4], b[4];
        key_values(key, a);
        key_values(second, b);
        for (int i = 0; i < 4; ++i) v[q4.at[i]] = a[i], v[q5.at[i]] = b[i];
        slerp(fraction);
    } else {   // other types leave C000 as it is (L_089B2124 to L_089B1CD0)
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = ctx.vfpu[q0.at[i]];
    }

    // Write into the bone (L_089B1CD0 to L_089B1D4C). Kind 72 goes to bone+80, other kinds below 76 to
    // bone+96, 76 and up to bone+112. Flag bits and, in blend mode 0, the weight slots follow the game.
    const std::uint32_t flags = g.u16(bone, 2);
    std::uint32_t target, bit, slot;
    if (kind == 72u) {
        target = bone + 80u, bit = 1u, slot = 1u;
        g.w16(bone, 2, 72u | flags);
    } else if (kind < 76u) {
        target = bone + 96u, bit = 2u, slot = 2u;
        g.w16(bone, 2, 2u | flags);
    } else {
        target = bone + 112u, slot = 3u;
        bit = kind == 76u ? 4u : kind == 77u ? 8u : 16u;
        const std::uint32_t cleared = flags & ~0x1Cu;
        const std::uint32_t extra = g.u16(bone, 66) & 0xFF9Fu;
        if (kind < 77u) g.w16(bone, 66, extra);
        else g.w16(bone, 66, extra | (32u << (kind != 77u ? 1u : 0u)));
        g.w16(bone, 2, bit | cleared);
    }
    if (l.mode == 0u) {
        g.wf(bone, static_cast<std::int32_t>(204u + slot * 4u), weight);
        if (g.f32(0x089D0000u, 8624) < weight) bit |= bit << 16u;
        g.w32(bone, 200, g.u32(bone, 200) | bit);
    }
    if (kind == 73u || kind == 74u) {   // L_089B22EC: Euler angles to a quaternion, then treated as kind 75
        // Cosines and sines of the half angles, their products, and q0 = q6 + q7 with some lanes of q7
        // negated depending on the rotation order (T prefix 0x000500E4 for 73, 0x000600E4 for 74).
        v[s1] = std::bit_cast<float>(0x3EA2F983u);
        {
            const float k = v[s1];
            for (int i = 0; i < 3; ++i) v[t0.at[i]] = v[t0.at[i]] * k;
        }
        v[s2] = psprecomp::psp_maths::vcos(v[s0]);
        v[s3] = psprecomp::psp_maths::vsin(v[s0]);
        v[s34] = psprecomp::psp_maths::vcos(v[s32]);
        v[s35] = psprecomp::psp_maths::vsin(v[s32]);
        v[s66] = psprecomp::psp_maths::vcos(v[s64]);
        v[s67] = psprecomp::psp_maths::vsin(v[s64]);
        const auto pair_product = [&](const VfpuLanes &d, const VfpuLanes &a, const VfpuLanes &b) {
            const float x = v[a.at[0]] * v[b.at[0]], y = v[a.at[1]] * v[b.at[1]];
            v[d.at[0]] = x, v[d.at[1]] = y;
        };
        const auto rotate_product = [&](const VfpuLanes &d, const VfpuLanes &a) {   // y*z, z*x, x*y
            const float x = v[a.at[0]], y = v[a.at[1]], z = v[a.at[2]];
            const float r0 = y * z, r1 = z * x, r2 = x * y;
            v[d.at[0]] = r0, v[d.at[1]] = r1, v[d.at[2]] = r2;
        };
        const auto triple_product = [&](const VfpuLanes &d, const VfpuLanes &a, const VfpuLanes &b) {
            float r[3];
            for (int i = 0; i < 3; ++i) r[i] = v[a.at[i]] * v[b.at[i]];
            for (int i = 0; i < 3; ++i) v[d.at[i]] = r[i];
        };
        pair_product(p39, p96, p97);
        rotate_product(t4, t2);
        rotate_product(t5, t3);
        pair_product(p103, p39, p98);
        triple_product(t6, t4, t3);
        triple_product(t7, t5, t2);
        {
            float a[4], b[4];
            for (int i = 0; i < 4; ++i) a[i] = v[q6.at[i]], b[i] = v[q7.at[i]];
            if (kind == 74u) ctx.apply_vfpu_source_prefix_ct<4u, 1u, 0x000600E4u>(b);
            else ctx.apply_vfpu_source_prefix_ct<4u, 1u, 0x000500E4u>(b);
            for (int i = 0; i < 4; ++i) v[q0.at[i]] = a[i] + b[i];
        }
        prefixes_eaten = true;
    }
    const bool quaternion = kind == 73u || kind == 74u || kind == 75u;
    if (weighted && quaternion) {   // L_089B2424: slerp from the bone's quaternion by the weight
        for (int i = 0; i < 4; ++i) v[q4.at[i]] = g.f32(target, 4 * i);
        for (int i = 0; i < 4; ++i) v[q5.at[i]] = v[q0.at[i]];
        slerp(weight);
    } else if (weighted) {   // L_089B2064: bone + (value - bone) * weight
        for (int i = 0; i < 4; ++i) v[q4.at[i]] = g.f32(target, 4 * i);
        for (int i = 0; i < 4; ++i) v[q5.at[i]] = v[q0.at[i]];
        v[s1] = weight;
        for (int i = 0; i < 4; ++i) v[q5.at[i]] = v[q5.at[i]] - v[q4.at[i]];
        for (int i = 0; i < 4; ++i) v[q5.at[i]] *= v[s1];
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = v[q4.at[i]] + v[q5.at[i]];
        written |= kQ0 | kQ4 | kQ5 | kS1;
    }
    for (int i = 0; i < 4; ++i) g.w32(target, 4 * i, std::bit_cast<std::uint32_t>(v[q0.at[i]]));

    // Write back to the context the lanes the game's code would have written (all 32 on this path).
    float *const r = ctx.vfpu.data();
    if (rare) {
        for (std::size_t i = 0; i < 32u; ++i) r[i] = v[i];
        written = 0u;
    }
    const auto put4 = [&](const VfpuLanes &q) { for (int i = 0; i < 4; ++i) r[q.at[i]] = v[q.at[i]]; };
    if (written & kQ0) put4(q0);
    if (written & kQ4) put4(q4);
    if (written & kQ5) put4(q5);
    if (written & kQ6) put4(q6);
    if (written & kQ7) put4(q7);
    if (written & (kS1 | kSlerpB)) r[s1] = v[s1];
    if (written & kSlerpA) r[s2] = v[s2], r[s3] = v[s3], r[s33] = v[s33], r[s35] = v[s35], r[s66] = v[s66];
    if (written & kSlerpB) r[s34] = v[s34];
    if (prefixes_eaten) {
        ctx.vfpu_ctrl[0] = 0xE4u;
        ctx.vfpu_ctrl[1] = 0xE4u;
        ctx.vfpu_ctrl[2] = 0u;
        ctx.vfpu_ctrl[3] = cc;
    }
    return true;
}

[[gnu::noinline]] inline bool evaluate_native(const Guest &g, Loop &l, std::uint32_t end, std::uint32_t bone,
                                              float weight, AllegrexContext &ctx) {
    const std::uint32_t format = g.u16(end, -8);
    const std::uint32_t type = format & 0xFu;
    const std::uint32_t kind = g.u8(end, -3);
    const bool weighted = weight < l.one;   // c.lt.s: false for NaN
    if (!ctx.vfpu_prefixes_default()) return false;
    if ((format & 0x80u) == 0u || type == 2u || type == 3u || kind == 73u || kind == 74u || (weighted && kind == 75u))
        return evaluate_rare(g, l, end, bone, weight, ctx);

    // Find the keys around the time (L_089B1BD0 to L_089B1C9C).
    std::uint32_t key, second;
    float fraction = 0.0f;
    const std::uint32_t count = g.u16(end, -6);
    if (count < 2u) {   // L_089B2374: first key, fraction 0
        key = second = l.s0 = g.u32(end, -12);
    } else {
        const std::uint32_t keys = g.u32(end, -12);
        const std::uint32_t stride = static_cast<std::uint32_t>(static_cast<std::int32_t>((g.u8(end, -4) << 2u) + 4u) >> 1);
        {   // mtlo s7; madd s4, count - 1; mflo s6
            const std::int64_t product = static_cast<std::int64_t>(static_cast<std::int32_t>(stride)) *
                                         static_cast<std::int64_t>(static_cast<std::int32_t>(count - 1u));
            const std::uint64_t result = ((static_cast<std::uint64_t>(ctx.hi) << 32u) | keys) + static_cast<std::uint64_t>(product);
            ctx.lo = static_cast<std::uint32_t>(result);
            ctx.hi = static_cast<std::uint32_t>(result >> 32u);
        }
        const std::uint32_t last = ctx.lo;
        const float t = l.time;
        std::uint32_t s0 = keys + g.u16(l.cursor, 0);
        if (s0 < last) s0 += stride;
        std::uint32_t s2 = l.s2, s4 = stride;
        float f21 = half_to_float(g.u16(s0, 0)), f20 = f21;
        if (f21 <= t) {   // search forwards (L_089B2028)
            s2 = s0;
            if (!(s0 < last)) {
                s4 = 0u;
            } else {
                for (;;) {
                    s2 += s4;
                    f21 = half_to_float(g.u16(s2, 0));
                    if (t < f21) break;
                    f20 = f21;
                    s0 = s2;
                    if (!(s2 < last)) { s4 = 0u; break; }
                }
            }
        } else if (keys < s0) {   // search backwards (L_089B1FF4)
            for (;;) {
                s0 -= s4;
                f20 = half_to_float(g.u16(s0, 0));
                if (f20 <= t) break;
                f21 = f20;
                if (!(keys < s0)) { s4 = 0u; break; }
            }
        } else {
            s4 = 0u;
        }
        g.w16(l.cursor, 0, s0 - keys);   // L_089B1C70
        second = s0;
        if (!(t == f20)) {
            second = s4 + s0;
            if (second != s0) fraction = (t - f20) / (f21 - f20);
        }
        key = s0;
        l.s0 = s0, l.s2 = s2, l.s4 = s4, l.s6 = last, l.s7 = keys;
    }

    // The values (L_089B1C9C, L_089B2114), worked on a local copy of VFPU lanes 0-31.
    constexpr VfpuLanes q0 = vfpu_lanes(0, 4), q4 = vfpu_lanes(4, 4), q5 = vfpu_lanes(5, 4), q6 = vfpu_lanes(6, 4),
                        q7 = vfpu_lanes(7, 4), q2 = vfpu_lanes(2, 4), q3 = vfpu_lanes(3, 4), p1 = vfpu_lanes(1, 2);
    constexpr VfpuLanes p36 = vfpu_lanes(36, 2), p37 = vfpu_lanes(37, 2), p38 = vfpu_lanes(38, 2), p39 = vfpu_lanes(39, 2);
    constexpr std::size_t s0 = vfpu_scalar(0), s1 = vfpu_scalar(1), s2 = vfpu_scalar(2), s3 = vfpu_scalar(3),
                          s32 = vfpu_scalar(32), s33 = vfpu_scalar(33), s34 = vfpu_scalar(34), s35 = vfpu_scalar(35),
                          s64 = vfpu_scalar(64), s66 = vfpu_scalar(66), s96 = vfpu_scalar(96);
    static_assert(q0.at[3] < 32 && q4.at[3] < 32 && q5.at[3] < 32 && q6.at[3] < 32 && q7.at[3] < 32 && q2.at[3] < 32 &&
                  q3.at[3] < 32 && s66 < 32 && s96 < 32 && p36.at[1] < 32 && p39.at[1] < 32);
    float v[32];
    enum : unsigned { kQ0 = 1u, kQ4 = 2u, kQ5 = 4u, kQ6 = 8u, kQ7 = 16u, kS1 = 32u, kSlerpA = 64u, kSlerpB = 128u };
    unsigned written = 0u;   // which lanes go back to the context
    std::uint32_t cc = ctx.vfpu_ctrl[3];
    bool prefixes_eaten = false;
    if (type == 0u) {   // L_089B1CB0: the key's values as they are
        float a[4];
        half_values(g, key, a);
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = a[i];
        written = kQ0;
    } else if (type == 1u) {   // L_089B23D0: lerp, q4 + (q5 - q4) * fraction
        float a[4], b[4];
        half_values(g, key, a);
        half_values(g, second, b);
        for (int i = 0; i < 4; ++i) v[q4.at[i]] = a[i], v[q5.at[i]] = b[i] - a[i];
        v[s1] = fraction;
        for (int i = 0; i < 4; ++i) v[q5.at[i]] *= v[s1];
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = v[q4.at[i]] + v[q5.at[i]];
        written = kQ0 | kQ4 | kQ5 | kS1;
    } else if (type == 4u) {   // L_089B212C: slerp
        float a[4], b[4];
        half_values(g, key, a);
        half_values(g, second, b);
        for (int i = 0; i < 4; ++i) v[q4.at[i]] = a[i], v[q5.at[i]] = b[i];
        v[s35] = std::bit_cast<float>(0x3F3504F3u);   // vcst
        v[s3] = std::bit_cast<float>(0x3F7F8000u);    // vfim 15356
        v[s2] = psprecomp::vfpu_saturate_m1_1(vf::quad_dot(v, q4, q5));
        for (int i = 0; i < 4; ++i) {
            const float x = v[q5.at[i]], y = v[q4.at[i]];
            v[q6.at[i]] = x - y;
            v[q7.at[i]] = x + y;
        }
        {   // vcmp lt, quad 2 (S prefix 0x400) against quad 3 (T prefix 0x28010)
            float s[4], t[4];
            for (int i = 0; i < 4; ++i) s[i] = v[q2.at[i]], t[i] = v[q3.at[i]];
            ctx.apply_vfpu_source_prefix_ct<4u, 0u, 0x00000400u>(s);
            ctx.apply_vfpu_source_prefix_ct<4u, 1u, 0x00028010u>(t);
            const bool r0 = s[0] < t[0], r1 = s[1] < t[1], r2 = s[2] < t[2], r3 = s[3] < t[3];
            const std::uint32_t update = static_cast<std::uint32_t>(r0) | static_cast<std::uint32_t>(r1) << 1u |
                                         static_cast<std::uint32_t>(r2) << 2u | static_cast<std::uint32_t>(r3) << 3u |
                                         static_cast<std::uint32_t>(r0 || r1 || r2 || r3) << 4u |
                                         static_cast<std::uint32_t>(r0 && r1 && r2 && r3) << 5u;
            cc = (cc & ~0x3Fu) | update;
        }
        v[s33] = fraction;               // mtv t2, 33
        v[s66] = v[s2] * v[s2];          // vmul
        if (((cc >> 3u) & 1u) != 0u) {   // vcmov 5, 5 (S prefix: negate all), cc 3
            float s[4];
            for (int i = 0; i < 4; ++i) s[i] = v[q5.at[i]];
            ctx.apply_vfpu_source_prefix_ct<4u, 0u, 0x000F00E4u>(s);
            for (int i = 0; i < 4; ++i) v[q5.at[i]] = s[i];
        }
        {
            const float scale = v[s33];
            for (int i = 0; i < 4; ++i) v[q6.at[i]] *= scale;
            for (int i = 0; i < 4; ++i) v[q7.at[i]] *= scale;
        }
        const auto vocp = [](float x) {   // 1 - x (the forced -S + ONE)
            const float source = -x;
            return std::isnan(source) ? std::fabs(source) : 1.0f + source;
        };
        v[s66] = vocp(v[s66]);
        prefixes_eaten = true;
        written = kQ0 | kQ4 | kQ5 | kQ6 | kQ7 | kSlerpA;
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = v[q4.at[i]] + v[q6.at[i]];
        if (((cc >> 0u) & 1u) != 0u) {
            for (int i = 0; i < 4; ++i) v[q0.at[i]] = v[q4.at[i]] - v[q7.at[i]];
            if (((cc >> 1u) & 1u) == 0u) {   // L_089B21B8: the slerp itself
                v[s34] = psprecomp::psp_maths::vasin(v[s2]);
                v[s66] = psprecomp::psp_maths::vsqrt(v[s66]);
                v[s1] = vocp(v[s33]);
                {
                    float s[4]{v[s34]};
                    ctx.apply_vfpu_source_prefix_ct<1u, 0u, 0x00000100u>(s);
                    v[s34] = vocp(s[0]);
                }
                if (((cc >> 2u) & 1u) == 0u) v[s34] = psprecomp::psp_maths::vasin(v[s66]);
                {
                    const float scale = v[s34];
                    v[p1.at[0]] *= scale;
                    v[p1.at[1]] *= scale;
                }
                v[s34] = psprecomp::psp_maths::vsin(v[s34]);
                v[s1] = psprecomp::psp_maths::vsin(v[s1]);
                v[s33] = psprecomp::psp_maths::vsin(v[s33]);
                v[s34] = psprecomp::psp_maths::vrcp(v[s34]);
                {
                    const float t0 = v[p1.at[0]], t1 = v[p1.at[1]];
                    const float r0 = psprecomp::psp_maths::vdot2(v[p36.at[0]], v[p36.at[1]], t0, t1);
                    const float r1 = psprecomp::psp_maths::vdot2(v[p37.at[0]], v[p37.at[1]], t0, t1);
                    const float r2 = psprecomp::psp_maths::vdot2(v[p38.at[0]], v[p38.at[1]], t0, t1);
                    const float r3 = psprecomp::psp_maths::vdot2(v[p39.at[0]], v[p39.at[1]], t0, t1);
                    v[s0] = r0, v[s32] = r1, v[s64] = r2, v[s96] = r3;
                }
                {
                    const float scale = v[s34];
                    for (int i = 0; i < 4; ++i) v[q0.at[i]] *= scale;
                }
                written |= kSlerpB;
            }
        }
    } else {   // other types leave C000 as it is (L_089B2124 to L_089B1CD0)
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = ctx.vfpu[q0.at[i]];
    }

    // Write into the bone (L_089B1CD0 to L_089B1D4C). Kind 72 goes to bone+80, other kinds below 76 to
    // bone+96, 76 and up to bone+112. Flag bits and, in blend mode 0, the weight slots follow the game.
    const std::uint32_t flags = g.u16(bone, 2);
    std::uint32_t target, bit, slot;
    if (kind == 72u) {
        target = bone + 80u, bit = 1u, slot = 1u;
        g.w16(bone, 2, 72u | flags);
    } else if (kind < 76u) {
        target = bone + 96u, bit = 2u, slot = 2u;
        g.w16(bone, 2, 2u | flags);
    } else {
        target = bone + 112u, slot = 3u;
        bit = kind == 76u ? 4u : kind == 77u ? 8u : 16u;
        const std::uint32_t cleared = flags & ~0x1Cu;
        const std::uint32_t extra = g.u16(bone, 66) & 0xFF9Fu;
        if (kind < 77u) g.w16(bone, 66, extra);
        else g.w16(bone, 66, extra | (32u << (kind != 77u ? 1u : 0u)));
        g.w16(bone, 2, bit | cleared);
    }
    if (l.mode == 0u) {
        g.wf(bone, static_cast<std::int32_t>(204u + slot * 4u), weight);
        if (g.f32(0x089D0000u, 8624) < weight) bit |= bit << 16u;
        g.w32(bone, 200, g.u32(bone, 200) | bit);
    }
    if (weighted) {   // L_089B2064: bone + (value - bone) * weight
        for (int i = 0; i < 4; ++i) v[q4.at[i]] = g.f32(target, 4 * i);
        for (int i = 0; i < 4; ++i) v[q5.at[i]] = v[q0.at[i]];
        v[s1] = weight;
        for (int i = 0; i < 4; ++i) v[q5.at[i]] = v[q5.at[i]] - v[q4.at[i]];
        for (int i = 0; i < 4; ++i) v[q5.at[i]] *= v[s1];
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = v[q4.at[i]] + v[q5.at[i]];
        written |= kQ0 | kQ4 | kQ5 | kS1;
    }
    for (int i = 0; i < 4; ++i) g.w32(target, 4 * i, std::bit_cast<std::uint32_t>(v[q0.at[i]]));

    // Write back to the context the lanes the game's code would have written.
    float *const r = ctx.vfpu.data();
    const auto put4 = [&](const VfpuLanes &q) { for (int i = 0; i < 4; ++i) r[q.at[i]] = v[q.at[i]]; };
    if (written & kQ0) put4(q0);
    if (written & kQ4) put4(q4);
    if (written & kQ5) put4(q5);
    if (written & kQ6) put4(q6);
    if (written & kQ7) put4(q7);
    if (written & (kS1 | kSlerpB)) r[s1] = v[s1];
    if (written & kSlerpA) r[s2] = v[s2], r[s3] = v[s3], r[s33] = v[s33], r[s35] = v[s35], r[s66] = v[s66];
    if (written & kSlerpB) r[s34] = v[s34];
    if (prefixes_eaten) {
        ctx.vfpu_ctrl[0] = 0xE4u;
        ctx.vfpu_ctrl[1] = 0xE4u;
        ctx.vfpu_ctrl[2] = 0u;
        ctx.vfpu_ctrl[3] = cc;
    }
    return true;
}

// The game's own statements for one channel, extracted from the generated code by make_evaluate.py.
[[gnu::noinline]] inline void evaluate_statements(const Guest &g, Loop &l, std::uint32_t end, std::uint32_t bone,
                                                  float weight, AllegrexContext &ctx, AotFastView &aot_mem) {
    std::uint8_t *const aot_ram = g.ram;
    std::uint32_t g2 = 0, g3 = 0, g5 = 0, g6 = 0, g7 = 0, g8 = 0, g9 = 0, g10 = 0, g11 = 0, g12 = 0, g13 = 0;
    std::uint32_t g16 = l.s0, g18 = l.s2, g20 = l.s4, g22 = l.s6, g23 = l.s7, g31 = 0;
    std::uint32_t g4 = g.u16(end, -8), g17 = end, g19 = bone, g21 = l.cursor;
    float fr0 = 0.0f, fr1 = 0.0f, fr2 = 0.0f, fr20 = 0.0f, fr21 = 0.0f;
    float fr22 = weight, fr23 = l.time, fr25 = l.one;
    bool fcc = false;
    std::uint32_t sp_4 = 0, sp_8 = l.i, sp_16 = l.mode;
    (void)g31; (void)sp_4; (void)sp_8; (void)sp_16; (void)fcc;
#include "d012_native_089B1994_evaluate.inc"
    l.s0 = g16;
    l.s2 = g18;
    l.s4 = g20;
    l.s6 = g22;
    l.s7 = g23;
}

// One channel: by hand, or with the game's statements when a VFPU prefix is pending.
inline void evaluate_channel(const Guest &g, Loop &l, std::uint32_t end, std::uint32_t bone, float weight,
                             AllegrexContext &ctx, AotFastView &aot_mem) {
    if (!evaluate_native(g, l, end, bone, weight, ctx)) evaluate_statements(g, l, end, bone, weight, ctx, aot_mem);
}

// What to do with a channel (skip it, evaluate it at L_1BD0, or call 0x089B9150 at L_1F14) and its weight.
// In blend modes other than 0 this also updates the bone's weight slots (bone[200], bone + 204 + slot * 4).
enum class Do { skip, evaluate, call };
struct Head {
    Do what;
    float weight;   // f22
};
inline Head channel_head(const Guest &g, const Loop &l, std::uint32_t end, std::uint32_t bone, std::uint32_t index,
                         std::uint32_t bones) {
    Do what = Do::skip;
    float weight = 0.0f;   // f22
    bool check = false;    // go through the zero-weight check at L_1BA8
    if (index < bones) {
        const std::uint32_t active = g.u32(bone, 196);
        if (l.mode == 0u) {
            weight = l.weight_default;   // delay slot at 0x089B1AE0
            if (active == 0u) check = true;
            else if ((l.flags & 0x1000u) != 0u) {   // L_1EFC: weight 1.0, skip the zero-weight check
                weight = l.one;
                what = (g.u16(end, -14) & 1u) != 0u ? Do::evaluate : Do::call;
            }
        } else {
            // L_1B14
            weight = l.weight_default;
            if (active != 0u && (l.flags & 0x1000u) != 0u) weight = 0.0f;
            // L_1B30: pick the slot by target kind
            const std::uint32_t kind = g.u8(end, -3);
            std::uint32_t bit, slot, clear, high;
            if (kind == 72u) { bit = 1u; slot = 1u; clear = 0xFFFFFFFEu; high = 0x00010000u; }
            else if (static_cast<std::int32_t>(kind) < 76) { bit = 2u; slot = 2u; clear = 0xFFFFFFFDu; high = 0x00020000u; }
            else if (kind == 76u) { bit = 4u; slot = 3u; clear = 0xFFFFFFFBu; high = 0x00040000u; }   // L_233C
            else if (kind == 77u) { bit = 8u; slot = 3u; clear = 0xFFFFFFF7u; high = 0x00080000u; }   // L_2384
            else { bit = 16u; slot = 3u; clear = 0xFFFFFFEFu; high = 0x00100000u; }
            // L_1B5C
            std::uint32_t slots = g.u32(bone, 200);
            if ((bit & slots) != 0u && (high & slots) == 0u) weight = l.one - g.f32(bone + slot * 4u, 204);
            slots &= clear;
            slots = (slots | static_cast<std::uint32_t>(static_cast<std::int32_t>(high & slots) >> 16)) & ~high;
            g.w32(bone + slot * 4u, 204, 0u);
            g.w32(bone, 200, slots);
            check = true;
        }
        if (check && weight != 0.0f)   // L_1BA8; c.eq.s treats +-0 as equal and NaN as not
            what = (g.u16(end, -14) & 1u) != 0u ? Do::evaluate : Do::call;
    }
    return Head{what, weight};
}

} // namespace d012::anim

namespace d012 {

// 0x089B1994, entered at its start.
inline bool native_089B1994(psprecomp::CorpusRuntime &rt, psprecomp::AllegrexContext &ctx,
                            psprecomp::AotFastView &memory) {
    if (!natives_on()) return false;
    using namespace anim;
    const Guest g{memory.ram_base()};
    const std::uint32_t sp = ctx.gpr[29], ra = ctx.gpr[31], frame = sp - 112u;
    // Callee-saved registers as they were at entry. Restored on the way out, and written into the frame
    // (where the game's prologue saves them) before any call out.
    std::uint32_t saved_s[8];
    for (int k = 0; k < 8; ++k) saved_s[k] = ctx.gpr[16 + k];
    const std::uint32_t saved_fp = ctx.gpr[30];
    float saved_f[6];
    for (int k = 0; k < 6; ++k) saved_f[k] = ctx.fpr[20 + k];
    Loop l{};
    l.object = ctx.gpr[4];
    l.state = ctx.gpr[5];
    l.flags = ctx.gpr[6];
    l.mode = ctx.gpr[7] & 0xFFu;
    l.weight_default = ctx.fpr[13];
    l.s0 = l.state;
    l.s2 = ctx.gpr[18];
    l.s4 = ctx.gpr[20];
    l.s6 = ctx.gpr[22];
    l.s7 = ctx.gpr[23];
    const auto leave = [&](std::uint32_t v0, std::uint32_t v1) {
        for (int k = 0; k < 8; ++k) ctx.gpr[16 + k] = saved_s[k];
        ctx.gpr[30] = saved_fp;
        for (int k = 0; k < 6; ++k) ctx.fpr[20 + k] = saved_f[k];
        ctx.gpr[29] = sp;
        ctx.gpr[2] = v0;
        ctx.gpr[3] = v1;
        ctx.pc = ra;
        return true;
    };
    // Call another game function the way the game does: frame filled in as the prologue would have, plus
    // the stack slots the generated code reads after the call. Returns false if the call didn't come back
    // to `back` (thread switch, or chain too deep); the generated code then resumes at `back` from the
    // state written here, and this function has to return.
    const auto call = [&](std::uint32_t target, std::uint32_t back) {
        g.w32(frame, 12, l.flags);
        g.w32(frame, 16, l.mode);
        for (int k = 0; k < 8; ++k) g.w32(frame, 32 + 4 * k, saved_s[k]);
        g.w32(frame, 64, saved_fp);
        g.w32(frame, 68, ra);
        for (int k = 0; k < 6; ++k) g.wf(frame, 80 + 4 * k, saved_f[k]);
        ctx.gpr[29] = frame;
        ctx.gpr[31] = back;
        ctx.pc = target;
        const bool ok = rt.invoke_chained_call(ctx, &memory);
        return ok && ctx.pc == back;
    };

    // Advance the time if flags & 1: t = state[28] + state[24] * dt, against [start, end] = state[16],
    // state[20].
    if ((l.flags & 1u) != 0u) {
        const float speed = g.f32(l.state, 24), old_time = g.f32(l.state, 28), end = g.f32(l.state, 20);
        const float start = g.f32(l.state, 16);
        const float time = old_time + speed * ctx.fpr[12];
        const std::uint32_t wrap = g.u16(l.state, 14);
        bool past_end = end <= time;
        if (past_end && (!(old_time <= end) || old_time == time)) past_end = false;   // L_1F30 -> L_1A20
        if (past_end) {
            if (wrap != 0u) {
                // L_24D0: a looping clip ran past its end. Clear the cursors with 0x08935828(cursors, 0,
                // count * 2) and go back to the start.
                ctx.gpr[4] = g.u32(l.state, 8);
                ctx.gpr[5] = 0u;
                ctx.gpr[6] = g.u16(l.state, 12) << 1u;
                // Registers the generated code reads from 0x089B24E0 on. The other s registers and f21-f25
                // still hold the caller's values, same as in ctx.
                ctx.gpr[16] = l.state;
                ctx.gpr[30] = l.object;
                ctx.fpr[24] = l.weight_default;
                ctx.fpr[20] = start;
                ctx.fpr[12] = time;
                if (!call(0x08935828u, 0x089B24E0u)) return true;
                g.wf(l.state, 28, start);
            } else {
                g.wf(l.state, 28, end);   // L_1F58
            }
        } else if (!(time <= start) || !(start <= old_time) || old_time == time) {
            g.wf(l.state, 28, time);
        } else {
            g.wf(l.state, 28, wrap != 0u ? end : start);   // L_1F58 / L_1A58
        }
    }
    // L_1A5C
    if ((l.flags & 2u) == 0u) return leave(l.flags & 2u, l.flags);
    if (l.state == 0u) return leave(l.flags & 2u, l.flags);
    l.time = g.f32(l.state, 28);
    if ((g.u32(l.object, 48) & 4u) == 0u)   // L_1F74: snap to whole frames
        l.time = static_cast<float>(static_cast<std::int32_t>(
            ctx.fpu_float_to_word_ct<3u>(l.time + g.f32(0x089D0000u, 8616))));
    // L_1A84
    l.count = g.u16(l.state, 12);
    l.record = g.u32(l.state, 4);
    l.cursor = g.u32(l.state, 8);
    if (static_cast<std::int32_t>(l.count - 1u) < 0) return leave(l.count - 1u, 0x089D0000u);
    l.one = g.f32(0x089D0000u, 8620);
    l.i = 0u;
    // A layer at zero weight changes nothing: in blend mode 0 without flag 0x1000, every channel is skipped
    // and a skipped channel writes nothing. Leave the way the loop's end would (v0 = v1 = count).
    if (l.mode == 0u && (l.flags & 0x1000u) == 0u && l.weight_default == 0.0f) return leave(l.count, l.count);
    for (;;) {
        // L_1AA8
        const std::uint32_t end = l.record + 16u;
        const std::uint32_t index = g.u16(end, -2);
        const std::uint32_t bones = g.u16(l.object, 32);
        const std::uint32_t bone = g.u32(l.object, 12) + (index << 8u);
        const std::uint32_t next_cursor = l.cursor + 2u;
        // Prefetch the next channel's bone and keys. Bones are 256-byte records reached by index in no
        // particular order, keys are read at a different place for every channel, and this loop spends a lot
        // of its time waiting on memory. Lines 0, 32 and 192 of the bone are the ones read below; the keys
        // are read from where the channel's cursor points, which is where the key search starts.
        if (l.i + 1u < l.count) {
            const std::uint32_t next_index = g.u16(end + 16u, -2);
            if (next_index < bones) {
                const std::uint8_t *next = psprecomp::aot_host(g.ram, g.u32(l.object, 12) + (next_index << 8u));
                __builtin_prefetch(next + 192);
                __builtin_prefetch(next);
                __builtin_prefetch(next + 32);
            }
            const std::uint8_t *key = psprecomp::aot_host(g.ram, g.u32(end + 16u, -12) + g.u16(next_cursor, 0));
            __builtin_prefetch(key);
            __builtin_prefetch(key + 32);
        }
        const Head head = channel_head(g, l, end, bone, index, bones);
        const Do what = head.what;
        const float weight = head.weight;
        const bool calls = what == Do::call, skip = what == Do::skip;
        if (calls) {
            // L_1F14: 0x089B9150(record, cursor, object, f12 = time, f13 = weight), returning to 0x089B1F28.
            // The generated code reads sp+8 (i), sp+20 (count), sp+0 (next cursor), s1, fp, f23 and f25 there.
            g.w32(frame, 0, next_cursor);
            g.w32(frame, 8, l.i);
            g.w32(frame, 20, l.count);
            ctx.gpr[4] = l.record;
            ctx.gpr[5] = l.cursor;
            ctx.gpr[6] = l.object;
            ctx.fpr[12] = l.time;
            ctx.fpr[13] = weight;
            // Every s register as the game has it here, including the evaluation's scratch ones, in case the
            // call doesn't come back and the generated code carries on from them.
            ctx.gpr[16] = l.s0;
            ctx.gpr[17] = end;
            ctx.gpr[18] = l.s2;
            ctx.gpr[19] = bone;
            ctx.gpr[20] = l.s4;
            ctx.gpr[21] = l.cursor;
            ctx.gpr[22] = l.s6;
            ctx.gpr[23] = l.s7;
            ctx.gpr[30] = l.object;
            ctx.fpr[23] = l.time;
            ctx.fpr[24] = l.weight_default;
            ctx.fpr[25] = l.one;
            if (!call(0x089B9150u, 0x089B1F28u)) return true;
        }
        else if (!skip) evaluate_channel(g, l, end, bone, weight, ctx, memory);
        // L_1AF8
        ++l.i;
        if (l.i == l.count) return leave(l.count, l.i);
        l.cursor = next_cursor;
        l.record = end;
    }
}

} // namespace d012
