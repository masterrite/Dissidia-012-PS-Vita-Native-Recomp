// 0x089B1994 rewritten by hand (the reviewer's step 3): the animation evaluator.
//
// What it does (see rewrite-089B1994/notes.md): advances the clip's time, then for each animation
// channel finds the bone, its blend weight, the keyframes around the time (from a cursor kept per
// channel), interpolates and blends the result into the bone. Channels of the other kind go to
// 0x089B9150.
//
// Equivalence (difftest --abi, against the generated code): what callers and callees can see under
// the PSP calling convention -- at the return v0, v1, s0-s7, gp, sp, fp, pc, f20-f31, at each call
// the arguments, sp, ra, gp, and memory outside the function's own dead stack frame. The guest's
// stack slots and scratch registers are kept in C++ locals and not written back; the extracted
// evaluation uses the context's VFPU registers, hi and lo as scratch, as the generated code does
// (callers cannot rely on them). Before a call, the native writes out the complete guest state the
// generated code expects at the call's return label (the frame, the loop's stack slots, every s
// register, fp, f20-f25), so that if the call does not come back -- a thread switch inside the
// callee, or the chain's depth limit -- the generated code takes over from there.
#pragma once

#include "d012_split.hpp"
#include "psprecomp/corpus_abi.hpp"

#include <bit>
#include <cstdint>
#include <cmath>
#include <cstring>

// The prefetch's switch (test 217): host/bench/pmu.cpp flips it every 5-second report, so its effect is
// measured in alternating windows of one session; absent (null) anywhere else: the prefetch runs.
extern "C" [[gnu::weak]] int d012_prefetch_on;
// The hand-written channel paths' switch (test 222): flipped by pmu.cpp every 5-second report, so their
// effect is measured in alternating windows; absent (null): on.
extern "C" [[gnu::weak]] int d012_fast_on;
// (test 229) Test 228 measured the two paths together as a loss on the map (0x089B1994: 84,932 cycles a
// call with them, 79,828 without; paired windows, +5,098 +- 200) with no fewer instructions (53,228 against
// 53,025): they are rarely taken. pmu.cpp now tries them one at a time (bit 0 the single key, bit 1 the
// slerp; d012_fast_mask, null: both) and these counters say how often each is reached and why it declines.
extern "C" [[gnu::weak]] int d012_fast_mask;
extern "C" [[gnu::weak]] unsigned int d012_anim_counts[8];

namespace d012::anim {

[[gnu::always_inline]] inline bool fast_path(int bit) {
    return &d012_fast_mask == nullptr || ((d012_fast_mask >> bit) & 1) != 0;
}
// 0 channels, 1 single key taken, 2-5 declined (2 not one half-float key of type 0, 3 weight below 1,
// 4 target kind 73/74, 5 VFPU prefixes pending), 6 slerps, 7 slerps taken.
[[gnu::always_inline]] inline void count(int which) {
    if (d012_anim_counts != nullptr) __atomic_fetch_add(&d012_anim_counts[which], 1u, __ATOMIC_RELAXED);   // (two threads: test 279)
}

using psprecomp::AllegrexContext;
using psprecomp::AotFastView;
using psprecomp::CorpusRuntime;

// Guest memory, exactly as the generated code reaches it (host addressing): a base register and the
// instruction's offset, the base masked into the RAM window and the offset added after -- as the guest
// instruction has them (lw a0, 200(s3) is (bone, 200), not (bone + 200, 0): at the window's edge the
// two differ, the one running into the guard zone, the other wrapping to RAM's start).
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

// 0x089B1960: a key time, half -> float (exponent + 112 unless +-0; no special cases).
[[gnu::always_inline]] inline float half_to_float(std::uint32_t h) {
    std::uint32_t e = (h >> 10u) & 0x1Fu;
    if ((h & 0x7FFFu) != 0u) e += 112u;
    return std::bit_cast<float>(((h & 0x8000u) << 16u) | ((h & 0x3FFu) << 13u) | (e << 23u));
}

// The loop's state, as the guest keeps it (registers and stack slots).
struct Loop {
    std::uint32_t object;   // fp
    std::uint32_t state;    // s0 (the animation state)
    std::uint32_t flags;    // sp+12
    std::uint32_t mode;     // sp+16 (the blend mode, a3 & 0xFF)
    std::uint32_t count;    // sp+20
    std::uint32_t i;        // sp+8
    std::uint32_t record;   // a2: this channel's 16-byte record
    std::uint32_t cursor;   // s5: this channel's key cursor (u16)
    float time;             // f23
    float weight_default;   // f24 (= the argument f13, the prologue's mov.s f24, f13)
    float one;              // f25 (0x089D21AC: 1.0)
    // The s registers the evaluation reuses as scratch: as the guest's, they carry from one channel to
    // the next (s0 starts as the state pointer, the others as the caller left them).
    std::uint32_t s0, s2, s4, s6, s7;
};

// Part 2: one channel's keys, interpolation and write into the bone (from L_089B1BD0 back to the
// loop's continuation). Its body is the generated code's own statements for that region
// (d012_native_089B1994_evaluate.inc, made by make_evaluate.py): the VFPU statements as generated,
// so exact by construction; the stack slots it uses (sp+4, sp+8, sp+16) as locals; the FPU condition
// a local. What it reads from before L_089B1BD0: a0 (the record's key format), s1 (the record's end),
// s3 (the bone), s5 (the cursor), f22 (the weight), f23 (the time), f25 (1.0), and the slots i, mode.
// Part 2a, hand-written (test 222): a channel with a single key of half floats, interpolation type 0,
// written whole (weight >= 1): about 70% of the channels evaluated on the map (737 of 1,018 a frame;
// all in blend mode 0, 979 of them plain writes). Its path: L_089B2374 (s0 = keys, fraction 0),
// L_089B1C9C, L_089B1CB0 (lwl/lwr the key's halves at +2..+9, mtv to S000/S010, vh2f to C000), then by
// target kind: 72 -> bone+80 (flags | 72, slot 1, bit 1); kinds below 76 other than 73/74 -> bone+96
// (flags | 2, slot 2, bit 2); 76 and up -> bone+112 (L_089B209C: flags bits 2-4 cleared, bone[66] bits
// 5-6 cleared, | 32/64 for 77/above; bit 4/8/16, slot 3); in blend mode 0 the weight into its slot and the
// bit into bone[200] (<< 16 as well above the constant at 0x089D21B0); sv.q C000 to the target. Exact:
// the conversion is the VFPU's own (vfpu_expand_half_bits), C000 is left as vh2f leaves it, and any
// other case (73/74, weight < 1, a pending VFPU prefix, several keys) takes the extracted statements.
[[gnu::always_inline]] inline bool evaluate_single_key(const Guest &g, Loop &l, std::uint32_t end, std::uint32_t bone,
                                                       float weight, AllegrexContext &ctx) {
    const std::uint32_t format = g.u16(end, -8);
    const std::uint32_t kind = g.u8(end, -3);
    if ((format & 0x80u) == 0u || g.u16(end, -6) >= 2u || (format & 0xFu) != 0u) return count(2), false;
    if (weight < l.one) return count(3), false;
    if (kind == 73u || kind == 74u) return count(4), false;
    if (!ctx.vfpu_prefixes_default()) return count(5), false;
    count(1);
    const std::uint32_t keys = g.u32(end, -12);
    const std::uint32_t first = g.u16(keys, 2) | (g.u16(keys, 4) << 16u);
    const std::uint32_t second = g.u16(keys, 6) | (g.u16(keys, 8) << 16u);
    const float value[4]{
        std::bit_cast<float>(psprecomp::AllegrexContext::vfpu_expand_half_bits(static_cast<std::uint16_t>(first))),
        std::bit_cast<float>(psprecomp::AllegrexContext::vfpu_expand_half_bits(static_cast<std::uint16_t>(first >> 16u))),
        std::bit_cast<float>(psprecomp::AllegrexContext::vfpu_expand_half_bits(static_cast<std::uint16_t>(second))),
        std::bit_cast<float>(psprecomp::AllegrexContext::vfpu_expand_half_bits(static_cast<std::uint16_t>(second >> 16u))),
    };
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
        const std::uint32_t cleared = flags & ~0x1Cu;        // ins v1, zero, 2, 3
        const std::uint32_t extra = g.u16(bone, 66) & 0xFF9Fu;
        if (kind < 77u) g.w16(bone, 66, extra);
        else g.w16(bone, 66, extra | (32u << (kind != 77u ? 1u : 0u)));
        g.w16(bone, 2, bit | cleared);                        // (bit is v0 at L_089B1CFC: 4, 8 or 16)
    }
    if (l.mode == 0u) {
        g.wf(bone, static_cast<std::int32_t>(204u + slot * 4u), weight);
        if (g.f32(0x089D0000u, 8624) < weight) bit |= bit << 16u;
        g.w32(bone, 200, g.u32(bone, 200) | bit);
    }
    for (std::uint32_t i = 0; i < 4u; ++i) g.w32(target, static_cast<std::int32_t>(4u * i), std::bit_cast<std::uint32_t>(value[i]));
    ctx.write_vfpu_vector_ct<0u, 4u>(value);
    l.s0 = keys;
    return true;
}

// The slerp of two half-float keys, hand-written (test 226): the statements of L_089B212C to L_089B21FC,
// on the context's VFPU registers in place (its own lane mapping, constant indices), arithmetic done
// directly (about 2,000 instructions a channel in the statements, test 223). (Test 226 copied the 512-byte
// register file in and out on every channel: +14% for the function, test 227 measured.) Exact: each statement's arithmetic in
// the helpers' own order and form; the prefixes constant in this code through the context's own prefix
// function; registers, condition codes and prefixes left as the statements leave them. Called from the
// statements at L_089B212C (with default prefixes), which then go on at L_089B21FC.
// Lane indices of VFPU registers, at compile time (the context's own mapping).
struct VfpuLanes {
    std::size_t at[4];
};
constexpr VfpuLanes vfpu_lanes(std::uint32_t r, std::uint32_t n) {
    VfpuLanes l{};
    for (std::uint32_t i = 0; i < n; ++i) l.at[i] = psprecomp::AllegrexContext::vfpu_vector_lane_index(r, n, i);
    return l;
}
constexpr std::size_t vfpu_scalar(std::uint32_t r) { return psprecomp::AllegrexContext::vfpu_vector_lane_index(r, 1, 0); }

[[gnu::always_inline]] inline void slerp_keys(const Guest &g, std::uint32_t key0, std::uint32_t key1, float fraction,
                                              AllegrexContext &ctx, std::uint32_t &t2, std::uint32_t &t3,
                                              std::uint32_t &t4, std::uint32_t &t5) {
    using C = psprecomp::AllegrexContext;
    constexpr VfpuLanes p4 = vfpu_lanes(4, 2), p5 = vfpu_lanes(5, 2), p1 = vfpu_lanes(1, 2);
    constexpr VfpuLanes q0 = vfpu_lanes(0, 4), q2 = vfpu_lanes(2, 4), q3 = vfpu_lanes(3, 4), q4 = vfpu_lanes(4, 4),
                        q5 = vfpu_lanes(5, 4), q6 = vfpu_lanes(6, 4), q7 = vfpu_lanes(7, 4);
    constexpr VfpuLanes p36 = vfpu_lanes(36, 2), p37 = vfpu_lanes(37, 2), p38 = vfpu_lanes(38, 2), p39 = vfpu_lanes(39, 2);
    constexpr std::size_t s0 = vfpu_scalar(0), s1 = vfpu_scalar(1), s2 = vfpu_scalar(2), s3 = vfpu_scalar(3),
                          s4 = vfpu_scalar(4), s5 = vfpu_scalar(5), s32 = vfpu_scalar(32), s33 = vfpu_scalar(33),
                          s34 = vfpu_scalar(34), s35 = vfpu_scalar(35), s36 = vfpu_scalar(36), s37 = vfpu_scalar(37),
                          s64 = vfpu_scalar(64), s66 = vfpu_scalar(66), s96 = vfpu_scalar(96);
    float *const v = ctx.vfpu.data();
    const auto half = [](std::uint32_t h) { return std::bit_cast<float>(C::vfpu_expand_half_bits(static_cast<std::uint16_t>(h))); };
    // lwl/lwr: the two keys' halves at +2..+9; mtv to 4, 36, 5, 37
    t2 = g.u16(key0, 2) | (g.u16(key0, 4) << 16u);
    t3 = g.u16(key0, 6) | (g.u16(key0, 8) << 16u);
    t4 = g.u16(key1, 2) | (g.u16(key1, 4) << 16u);
    t5 = g.u16(key1, 6) | (g.u16(key1, 8) << 16u);
    v[s4] = std::bit_cast<float>(t2);
    v[s36] = std::bit_cast<float>(t3);
    v[s5] = std::bit_cast<float>(t4);
    v[s37] = std::bit_cast<float>(t5);
    {   // vh2f 4 (pair) -> quad 4; vh2f 5 -> quad 5
        const std::uint32_t a = std::bit_cast<std::uint32_t>(v[p4.at[0]]), b = std::bit_cast<std::uint32_t>(v[p4.at[1]]);
        const float r[4]{half(a), half(a >> 16u), half(b), half(b >> 16u)};
        for (int i = 0; i < 4; ++i) v[q4.at[i]] = r[i];
    }
    {
        const std::uint32_t a = std::bit_cast<std::uint32_t>(v[p5.at[0]]), b = std::bit_cast<std::uint32_t>(v[p5.at[1]]);
        const float r[4]{half(a), half(a >> 16u), half(b), half(b >> 16u)};
        for (int i = 0; i < 4; ++i) v[q5.at[i]] = r[i];
    }
    v[s35] = std::bit_cast<float>(0x3F3504F3u);   // vcst
    v[s3] = std::bit_cast<float>(0x3F7F8000u);    // vfim 15356
    // vdot 2 = quad 4 . quad 5, destination prefix 3: [-1, 1]
    v[s2] = psprecomp::vfpu_saturate_m1_1(v[q4.at[0]] * v[q5.at[0]] + v[q4.at[1]] * v[q5.at[1]] +
                                          v[q4.at[2]] * v[q5.at[2]] + v[q4.at[3]] * v[q5.at[3]]);
    t2 = std::bit_cast<std::uint32_t>(fraction);   // mfc1 t2, f0
    {
        float a[4], b[4];
        for (int i = 0; i < 4; ++i) a[i] = v[q5.at[i]], b[i] = v[q4.at[i]];
        for (int i = 0; i < 4; ++i) v[q6.at[i]] = a[i] - b[i];
        for (int i = 0; i < 4; ++i) v[q7.at[i]] = a[i] + b[i];
    }
    // vcmp lt, quad 2 (S prefix 0x400) against quad 3 (T prefix 0x28010)
    std::uint32_t cc = ctx.vfpu_ctrl[3];
    {
        float s[4], t[4];
        for (int i = 0; i < 4; ++i) s[i] = v[q2.at[i]], t[i] = v[q3.at[i]];
        ctx.apply_vfpu_source_prefix_ct<4u, 0u, 0x00000400u>(s);
        ctx.apply_vfpu_source_prefix_ct<4u, 1u, 0x00028010u>(t);
        const bool r0 = s[0] < t[0], r1 = s[1] < t[1], r2 = s[2] < t[2], r3 = s[3] < t[3];
        const std::uint32_t lanes = static_cast<std::uint32_t>(r0) | static_cast<std::uint32_t>(r1) << 1u |
                                    static_cast<std::uint32_t>(r2) << 2u | static_cast<std::uint32_t>(r3) << 3u;
        const bool any = r0 || r1 || r2 || r3, all = r0 && r1 && r2 && r3;
        constexpr std::uint32_t affected = 0xFu | (1u << 4u) | (1u << 5u);
        const std::uint32_t update = lanes | (static_cast<std::uint32_t>(any) << 4u) | (static_cast<std::uint32_t>(all) << 5u);
        cc = (cc & ~affected) | (update & affected);
    }
    v[s33] = std::bit_cast<float>(t2);   // mtv t2, 33
    v[s66] = v[s2] * v[s2];              // vmul
    if (((cc >> 3u) & 1u) != 0u) {       // vcmov 5, 5 (S prefix: negate all), cc 3
        float s[4];
        for (int i = 0; i < 4; ++i) s[i] = v[q5.at[i]];
        ctx.apply_vfpu_source_prefix_ct<4u, 0u, 0x000F00E4u>(s);
        for (int i = 0; i < 4; ++i) v[q5.at[i]] = s[i];
    }
    {   // vscl 6, 7 by 33
        const float scale = v[s33];
        for (int i = 0; i < 4; ++i) v[q6.at[i]] *= scale;
        for (int i = 0; i < 4; ++i) v[q7.at[i]] *= scale;
    }
    const auto vocp = [](float x) {      // 1 - x (the forced -S + ONE)
        const float source = -x;
        return std::isnan(source) ? std::fabs(source) : 1.0f + source;
    };
    v[s66] = vocp(v[s66]);
    const auto finish = [&] {
        ctx.vfpu_ctrl[0] = 0xE4u;
        ctx.vfpu_ctrl[1] = 0xE4u;
        ctx.vfpu_ctrl[2] = 0u;
        ctx.vfpu_ctrl[3] = cc;
    };
    for (int i = 0; i < 4; ++i) v[q0.at[i]] = v[q4.at[i]] + v[q6.at[i]];
    if (((cc >> 0u) & 1u) == 0u) return finish();   // (nearly the same key: q4 + q6)
    for (int i = 0; i < 4; ++i) v[q0.at[i]] = v[q4.at[i]] - v[q7.at[i]];
    if (((cc >> 1u) & 1u) != 0u) return finish();   // (nearly opposite: q4 - q7)
    // L_089B21B8: the slerp
    v[s34] = std::asin(v[s2]) * 0.63661977236758134308f;
    v[s66] = std::fabs(std::sqrt(v[s66]));
    v[s1] = vocp(v[s33]);
    {
        float s[4]{v[s34]};
        ctx.apply_vfpu_source_prefix_ct<1u, 0u, 0x00000100u>(s);   // (S prefix 0x100: abs, before vocp's negation)
        v[s34] = vocp(s[0]);
    }
    if (((cc >> 2u) & 1u) == 0u) v[s34] = std::asin(v[s66]) * 0.63661977236758134308f;   // L_089B21D0
    // L_089B21D4
    {
        const float scale = v[s34];
        v[p1.at[0]] *= scale;
        v[p1.at[1]] *= scale;
    }
    v[s34] = std::sin(v[s34] * 1.57079632679489661923f);
    v[s1] = std::sin(v[s1] * 1.57079632679489661923f);
    v[s33] = std::sin(v[s33] * 1.57079632679489661923f);
    v[s34] = 1.0f / v[s34];
    {
        const float t0 = v[p1.at[0]], t1 = v[p1.at[1]];
        v[s0] = v[p36.at[0]] * t0 + v[p36.at[1]] * t1 + 0.0f * 0.0f + 0.0f * 0.0f;
        v[s32] = v[p37.at[0]] * t0 + v[p37.at[1]] * t1 + 0.0f * 0.0f + 0.0f * 0.0f;
        v[s64] = v[p38.at[0]] * t0 + v[p38.at[1]] * t1 + 0.0f * 0.0f + 0.0f * 0.0f;
        v[s96] = v[p39.at[0]] * t0 + v[p39.at[1]] * t1 + 0.0f * 0.0f + 0.0f * 0.0f;
    }
    {
        const float scale = v[s34];
        for (int i = 0; i < 4; ++i) v[q0.at[i]] *= scale;
    }
    finish();
}

// Part 2c, the evaluation written from what it computes (test 251; REWRITE_089B1994.md). Half-float keys,
// interpolation types 0, 1, 4 and the types that keep C000 (all but 2 and 3), every target kind but 73/74,
// the plain write and the weighted one (kind 75's weighted slerp excepted). The key search on plain
// integers and floats; the VFPU's registers as a local file of the 32 lanes these paths use (matrices 0
// and 1; constant indices, so the compiler keeps them in registers), written back to the context once, only
// the lanes the statements write, with the values they leave; prefixes and condition codes as they leave
// them. Same float operations in the same order as the statements; vh2f by the VFPU's own conversion.
// Declines (false, before any write) for anything else: the statements then run.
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

// Part 2d (test 277): the channels part 2c leaves, written the same way: float keys (their search on float
// times, in caller-saved registers: the s registers keep what they had), the cubic keys of type 2 (per
// component a value and two tangents: a Bezier through key, key + out, next + in, next with the weights through
// quad 1 and vtfm4 of M_36), type 3's keys (five words a component; the value stays C000), the Euler angles of
// kinds 73/74 (to a quaternion, then as kind 75) and the weighted quaternion of kind 75 (the slerp from the
// bone's quaternion by the weight). The rarer channels work on the whole local file of lanes 0-31, read from the
// context first and written back whole. Only a VFPU prefix pending at the start declines (the statements run).
[[gnu::noinline]] inline bool evaluate_rare(const Guest &g, Loop &l, std::uint32_t end, std::uint32_t bone,
                                              float weight, AllegrexContext &ctx) {
    const std::uint32_t format = g.u16(end, -8);
    const std::uint32_t type = format & 0xFu;
    const std::uint32_t kind = g.u8(end, -3);
    const bool weighted = weight < l.one;   // (c.lt.s f22, f25: false for NaN)
    if (!ctx.vfpu_prefixes_default()) return false;
    const bool half = (format & 0x80u) != 0u;   // half-float keys (else floats)
    // The rarer channels work on the whole local file, read from the context first and written back whole.
    const bool rare = !half || type == 2u || type == 3u || kind == 73u || kind == 74u || (weighted && kind == 75u);

    // The keys around the time (L_089B1BD0 .. L_089B1C9C).
    std::uint32_t key, second;
    float fraction = 0.0f;
    const std::uint32_t count = g.u16(end, -6);
    if (count < 2u) {   // L_089B2374 (floats: L_089B2364): the first key, fraction 0
        key = second = g.u32(end, -12);
        if (half) l.s0 = key;
    } else if (!half) {   // floats (L_089B1E14): the same search on float times, in the caller-saved registers
        const std::uint32_t keys = g.u32(end, -12);
        // A key: its time, then per component a value (a value, an in and an out tangent for type 2; five
        // words for type 3).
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
        if (upper <= t) {   // forwards (L_089B1F8C)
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
        } else if (keys < k0) {   // backwards (L_089B1E64)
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
        if (f21 <= t) {   // forwards (L_089B2028)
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
        } else if (keys < s0) {   // backwards (L_089B1FF4)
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

    // The values (L_089B1C9C, L_089B2114): a local file of the VFPU lanes 0-31.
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
    if (rare) {   // (the rarer channels: the whole local file from the context)
        for (std::size_t i = 0; i < 32u; ++i) v[i] = ctx.vfpu[i];
    }
    enum : unsigned { kQ0 = 1u, kQ4 = 2u, kQ5 = 4u, kQ6 = 8u, kQ7 = 16u, kS1 = 32u, kSlerpA = 64u, kSlerpB = 128u };
    unsigned written = 0u;   // what goes back to the context
    std::uint32_t cc = ctx.vfpu_ctrl[3];
    bool prefixes_eaten = false;
    // A key's four values: half floats at +2..+9 (vh2f), or floats at +4..+19.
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
    // The slerp from quad 4 to quad 5 by t (L_089B212C for keys, L_089B2424 for the weighted quaternion), into
    // quad 0; quads 6 and 7, S002/S003, S021, S022, S023 and the condition codes as it leaves them.
    const auto slerp = [&](float fraction) {
            v[s35] = std::bit_cast<float>(0x3F3504F3u);   // vcst
            v[s3] = std::bit_cast<float>(0x3F7F8000u);    // vfim 15356
            v[s2] = psprecomp::vfpu_saturate_m1_1(v[q4.at[0]] * v[q5.at[0]] + v[q4.at[1]] * v[q5.at[1]] +
                                                  v[q4.at[2]] * v[q5.at[2]] + v[q4.at[3]] * v[q5.at[3]]);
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
                    v[s34] = std::asin(v[s2]) * 0.63661977236758134308f;
                    v[s66] = std::fabs(std::sqrt(v[s66]));
                    v[s1] = vocp(v[s33]);
                    {
                        float s[4]{v[s34]};
                        ctx.apply_vfpu_source_prefix_ct<1u, 0u, 0x00000100u>(s);
                        v[s34] = vocp(s[0]);
                    }
                    if (((cc >> 2u) & 1u) == 0u) v[s34] = std::asin(v[s66]) * 0.63661977236758134308f;
                    {
                        const float scale = v[s34];
                        v[p1.at[0]] *= scale;
                        v[p1.at[1]] *= scale;
                    }
                    v[s34] = std::sin(v[s34] * 1.57079632679489661923f);
                    v[s1] = std::sin(v[s1] * 1.57079632679489661923f);
                    v[s33] = std::sin(v[s33] * 1.57079632679489661923f);
                    v[s34] = 1.0f / v[s34];
                    {
                        const float t0 = v[p1.at[0]], t1 = v[p1.at[1]];
                        const float r0 = v[p36.at[0]] * t0 + v[p36.at[1]] * t1 + 0.0f * 0.0f + 0.0f * 0.0f;
                        const float r1 = v[p37.at[0]] * t0 + v[p37.at[1]] * t1 + 0.0f * 0.0f + 0.0f * 0.0f;
                        const float r2 = v[p38.at[0]] * t0 + v[p38.at[1]] * t1 + 0.0f * 0.0f + 0.0f * 0.0f;
                        const float r3 = v[p39.at[0]] * t0 + v[p39.at[1]] * t1 + 0.0f * 0.0f + 0.0f * 0.0f;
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
    if (type == 0u) {   // L_089B1CB0 (floats: L_089B1EC8): the key's own values
        float a[4];
        key_values(key, a);
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = a[i];
        written = kQ0;
    } else if (type == 1u) {   // L_089B23D0 (floats: L_089B2394): q4 + (q5 - q4) * fraction
        float a[4], b[4];
        key_values(key, a);
        key_values(second, b);
        for (int i = 0; i < 4; ++i) v[q4.at[i]] = a[i], v[q5.at[i]] = b[i] - a[i];
        v[s1] = fraction;
        for (int i = 0; i < 4; ++i) v[q5.at[i]] *= v[s1];
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = v[q4.at[i]] + v[q5.at[i]];
        written = kQ0 | kQ4 | kQ5 | kS1;
    } else if (type == 2u) {   // L_089B256C (floats: L_089B24EC): a cubic Bezier through the tangents
        // Per component: the value, the in tangent and the out tangent. Control points: key, key + out,
        // next + in, next; the weights (1-t)^3, t^3, 3t(1-t)^2, 3t^2(1-t) through quad 1 and vtfm4 of M_36.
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
        {   // vscl by the T prefix's constant (0xFF00: three in every lane)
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
        {   // vmul quad 1 by itself through the swizzles 0x14 and 0xEE
            float a[4], b[4];
            for (int i = 0; i < 4; ++i) a[i] = b[i] = v[q1.at[i]];
            ctx.apply_vfpu_source_prefix_ct<4u, 0u, 0x00000014u>(a);
            ctx.apply_vfpu_source_prefix_ct<4u, 1u, 0x000000EEu>(b);
            for (int i = 0; i < 4; ++i) v[q1.at[i]] = a[i] * b[i];
        }
        {   // vtfm4 C000 = M_36 x quad 1: each row summed from 0 in column order
            float m[16], t[4], r[4];
            for (std::uint32_t row = 0; row < 4u; ++row)
                for (std::uint32_t col = 0; col < 4u; ++col)
                    m[row * 4u + col] = v[psprecomp::AllegrexContext::vfpu_matrix_index(36u, 4u, row, col)];
            for (int i = 0; i < 4; ++i) t[i] = v[q1.at[i]];
            for (int row = 0; row < 4; ++row) {
                float sum = 0.0f;
                for (int col = 0; col < 4; ++col) sum += m[row * 4 + col] * t[col];
                r[row] = sum;
            }
            for (int i = 0; i < 4; ++i) v[q0.at[i]] = r[i];
        }
        prefixes_eaten = true;
    } else if (type == 4u) {   // L_089B212C (floats: L_089B221C): the slerp
        float a[4], b[4];
        key_values(key, a);
        key_values(second, b);
        for (int i = 0; i < 4; ++i) v[q4.at[i]] = a[i], v[q5.at[i]] = b[i];
        slerp(fraction);
    } else {   // other types: C000 as it is (L_089B2124 to L_089B1CD0)
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = ctx.vfpu[q0.at[i]];
    }

    // The target (L_089B1CD0 .. L_089B1D4C), as evaluate_single_key.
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
    if (kind == 73u || kind == 74u) {   // L_089B22EC: Euler angles to a quaternion, then as kind 75
        // The half angles' cosines and sines (the angles times 1/pi, through vcos/vsin's quarter turns), their
        // products in pairs and threes, and q0 = q6 + q7 with lanes of q7 negated by the order (T prefix
        // 0x000500E4 for 73, 0x000600E4 for 74).
        constexpr float kQuarter = 1.57079632679489661923f;
        v[s1] = std::bit_cast<float>(0x3EA2F983u);
        {
            const float k = v[s1];
            for (int i = 0; i < 3; ++i) v[t0.at[i]] = v[t0.at[i]] * k;
        }
        v[s2] = std::cos(v[s0] * kQuarter);
        v[s3] = std::sin(v[s0] * kQuarter);
        v[s34] = std::cos(v[s32] * kQuarter);
        v[s35] = std::sin(v[s32] * kQuarter);
        v[s66] = std::cos(v[s64] * kQuarter);
        v[s67] = std::sin(v[s64] * kQuarter);
        const auto pair_product = [&](const VfpuLanes &d, const VfpuLanes &a, const VfpuLanes &b) {
            const float x = v[a.at[0]] * v[b.at[0]], y = v[a.at[1]] * v[b.at[1]];
            v[d.at[0]] = x, v[d.at[1]] = y;
        };
        const auto rotate_product = [&](const VfpuLanes &d, const VfpuLanes &a) {   // (y z, z x, x y)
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
    if (weighted && quaternion) {   // L_089B2424: from the bone's quaternion to the value by the weight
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

    // Back to the context: the lanes the statements wrote, as they leave them (the rarer channels: all 32).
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
    const bool weighted = weight < l.one;   // (c.lt.s f22, f25: false for NaN)
    if (!ctx.vfpu_prefixes_default()) return false;
    if ((format & 0x80u) == 0u || type == 2u || type == 3u || kind == 73u || kind == 74u || (weighted && kind == 75u))
        return evaluate_rare(g, l, end, bone, weight, ctx);   // (test 277: part 2d)

    // The keys around the time (L_089B1BD0 .. L_089B1C9C).
    std::uint32_t key, second;
    float fraction = 0.0f;
    const std::uint32_t count = g.u16(end, -6);
    if (count < 2u) {   // L_089B2374: the first key, fraction 0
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
        if (f21 <= t) {   // forwards (L_089B2028)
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
        } else if (keys < s0) {   // backwards (L_089B1FF4)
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

    // The values (L_089B1C9C, L_089B2114): a local file of the VFPU lanes 0-31.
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
    unsigned written = 0u;   // what goes back to the context
    std::uint32_t cc = ctx.vfpu_ctrl[3];
    bool prefixes_eaten = false;
    if (type == 0u) {   // L_089B1CB0: the key's own values
        float a[4];
        half_values(g, key, a);
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = a[i];
        written = kQ0;
    } else if (type == 1u) {   // L_089B23D0: q4 + (q5 - q4) * fraction
        float a[4], b[4];
        half_values(g, key, a);
        half_values(g, second, b);
        for (int i = 0; i < 4; ++i) v[q4.at[i]] = a[i], v[q5.at[i]] = b[i] - a[i];
        v[s1] = fraction;
        for (int i = 0; i < 4; ++i) v[q5.at[i]] *= v[s1];
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = v[q4.at[i]] + v[q5.at[i]];
        written = kQ0 | kQ4 | kQ5 | kS1;
    } else if (type == 4u) {   // L_089B212C: the slerp (as slerp_keys, on the local file)
        float a[4], b[4];
        half_values(g, key, a);
        half_values(g, second, b);
        for (int i = 0; i < 4; ++i) v[q4.at[i]] = a[i], v[q5.at[i]] = b[i];
        v[s35] = std::bit_cast<float>(0x3F3504F3u);   // vcst
        v[s3] = std::bit_cast<float>(0x3F7F8000u);    // vfim 15356
        v[s2] = psprecomp::vfpu_saturate_m1_1(v[q4.at[0]] * v[q5.at[0]] + v[q4.at[1]] * v[q5.at[1]] +
                                              v[q4.at[2]] * v[q5.at[2]] + v[q4.at[3]] * v[q5.at[3]]);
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
                v[s34] = std::asin(v[s2]) * 0.63661977236758134308f;
                v[s66] = std::fabs(std::sqrt(v[s66]));
                v[s1] = vocp(v[s33]);
                {
                    float s[4]{v[s34]};
                    ctx.apply_vfpu_source_prefix_ct<1u, 0u, 0x00000100u>(s);
                    v[s34] = vocp(s[0]);
                }
                if (((cc >> 2u) & 1u) == 0u) v[s34] = std::asin(v[s66]) * 0.63661977236758134308f;
                {
                    const float scale = v[s34];
                    v[p1.at[0]] *= scale;
                    v[p1.at[1]] *= scale;
                }
                v[s34] = std::sin(v[s34] * 1.57079632679489661923f);
                v[s1] = std::sin(v[s1] * 1.57079632679489661923f);
                v[s33] = std::sin(v[s33] * 1.57079632679489661923f);
                v[s34] = 1.0f / v[s34];
                {
                    const float t0 = v[p1.at[0]], t1 = v[p1.at[1]];
                    const float r0 = v[p36.at[0]] * t0 + v[p36.at[1]] * t1 + 0.0f * 0.0f + 0.0f * 0.0f;
                    const float r1 = v[p37.at[0]] * t0 + v[p37.at[1]] * t1 + 0.0f * 0.0f + 0.0f * 0.0f;
                    const float r2 = v[p38.at[0]] * t0 + v[p38.at[1]] * t1 + 0.0f * 0.0f + 0.0f * 0.0f;
                    const float r3 = v[p39.at[0]] * t0 + v[p39.at[1]] * t1 + 0.0f * 0.0f + 0.0f * 0.0f;
                    v[s0] = r0, v[s32] = r1, v[s64] = r2, v[s96] = r3;
                }
                {
                    const float scale = v[s34];
                    for (int i = 0; i < 4; ++i) v[q0.at[i]] *= scale;
                }
                written |= kSlerpB;
            }
        }
    } else {   // other types: C000 as it is (L_089B2124 to L_089B1CD0)
        for (int i = 0; i < 4; ++i) v[q0.at[i]] = ctx.vfpu[q0.at[i]];
    }

    // The target (L_089B1CD0 .. L_089B1D4C), as evaluate_single_key.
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

    // Back to the context: the lanes the statements wrote, as they leave them.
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

[[gnu::noinline]] inline void evaluate_channel(const Guest &g, Loop &l, std::uint32_t end, std::uint32_t bone,
                                               float weight, AllegrexContext &ctx, AotFastView &aot_mem) {
    count(0);
    if (fast_path(3)) {   // (counts 1 and 2 as test 251's [anim] line reads them; bits 0 and 1 off there)
        if (evaluate_native(g, l, end, bone, weight, ctx)) return count(1);
        count(2);
    }
    if (fast_path(0) && evaluate_single_key(g, l, end, bone, weight, ctx)) return;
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

// What a channel does: nothing (skip), evaluate (L_1BD0) or call 0x089B9150 (L_1F14), and its weight; in
// blend modes other than 0 it also updates the bone's slots (bone[200], bone + 204 + slot * 4) on the way.
enum class Do { skip, evaluate, call };
struct Head {
    Do what;
    float weight;   // f22
};
inline Head channel_head(const Guest &g, const Loop &l, std::uint32_t end, std::uint32_t bone, std::uint32_t index,
                         std::uint32_t bones) {
    Do what = Do::skip;
    float weight = 0.0f;   // f22
    bool check = false;    // through L_1BA8 (the zero-weight check)
    if (index < bones) {
        const std::uint32_t active = g.u32(bone, 196);
        if (l.mode == 0u) {
            weight = l.weight_default;   // (the delay slot at 0x089B1AE0)
            if (active == 0u) check = true;
            else if ((l.flags & 0x1000u) != 0u) {   // L_1EFC: weight 1.0, no zero-weight check
                weight = l.one;
                what = (g.u16(end, -14) & 1u) != 0u ? Do::evaluate : Do::call;
            }
        } else {
            // L_1B14
            weight = l.weight_default;
            if (active != 0u && (l.flags & 0x1000u) != 0u) weight = 0.0f;
            // L_1B30: the slot by the target kind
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
        if (check && weight != 0.0f)   // L_1BA8 (c.eq.s: +-0 equal, NaN not)
            what = (g.u16(end, -14) & 1u) != 0u ? Do::evaluate : Do::call;
    }
    return Head{what, weight};
}


// The channel loop shared with the worker (test 279, PLAN_CORES.md; "Second core: animation"). A call qualifies
// when its channels are all of interpolation types 0, 1, 2 or 4 and none of them can call out (the record's bit 0 at end - 14 set for every channel of a bone in
// range: those channels evaluate or skip, never call 0x089B9150, whose calls could stop short and hand the
// loop to the generated code). Its channels are grouped by bone (in blend modes other than 0 a channel
// updates its bone's slots, so a bone's channels run in order, on one thread); bones are distinct 256-byte
// records and each channel writes only its bone and its own cursor slot, so the groups are independent.
// The game thread runs its groups on ctx, the worker on its own copy of it made here. Results in memory are
// the sequential run's. What is not: the scratch the calling convention does not keep across the call -- the
// VFPU registers, hi:lo and the FPU condition -- which hold the game thread's last channel, not the last
// channel's; and the loop's carried scratch s registers, put back at the exit as before.
struct SplitData {
    const Guest *g;
    const Loop *base;
    AotFastView *memory;
    AllegrexContext *game;     // the game thread's context
    AllegrexContext worker;    // the worker's copy
    std::uint32_t bones, bone_base;
    std::uint32_t first[256];  // each group's first channel
    std::uint16_t next[1024];  // the next channel of the same group (0xFFFF: none)
};
inline constexpr std::uint32_t kSplitMinChannels = 8u;

inline void run_split_group(const void *data, std::uint32_t group, bool worker) {
    const SplitData &d = *static_cast<const SplitData *>(data);
    AllegrexContext &c = worker ? const_cast<AllegrexContext &>(d.worker) : *d.game;
    Loop l = *d.base;
    for (std::uint32_t ch = d.first[group]; ch != 0xFFFFu; ch = d.next[ch]) {
        l.i = ch;
        l.record = d.base->record + 16u * ch;
        l.cursor = d.base->cursor + 2u * ch;
        const std::uint32_t end = l.record + 16u;
        const std::uint32_t index = d.g->u16(end, -2);
        const std::uint32_t bone = d.bone_base + (index << 8u);
        const Head head = channel_head(*d.g, l, end, bone, index, d.bones);
        if (head.what == Do::evaluate) evaluate_channel(*d.g, l, end, bone, head.weight, c, *d.memory);
    }
}

// True when the loop was run this way (every channel done); false to run it as before (nothing changed).
inline bool split_channels(const Guest &g, const Loop &l, AllegrexContext &ctx, AotFastView &memory) {
    if (!g_anim_split_on.load(std::memory_order_relaxed)) return false;
    const std::uint32_t bones = g.u16(l.object, 32);
    if (l.count < kSplitMinChannels || l.count > 1024u || bones > 4096u) {
        split::tally(5);
        return false;
    }
    static SplitData d;   // (the game thread's only; the worker reads it while the job is open)
    static std::uint16_t group_of[4096];
    static std::uint16_t last_of[256];
    static std::uint16_t touched[1024];
    std::uint32_t groups = 0, ntouched = 0;
    bool ok = true;
    for (std::uint32_t ch = 0; ch < l.count; ++ch) {
        const std::uint32_t end = l.record + 16u * (ch + 1u);
        const std::uint32_t index = g.u16(end, -2);
        d.next[ch] = 0xFFFFu;
        if (index >= bones) continue;   // (skipped: nothing read or written)
        if ((g.u16(end, -14) & 1u) == 0u) { ok = false; split::tally(3); break; }   // (could call 0x089B9150)
        // Interpolation types 0, 1, 2 and 4 only: a type-3 channel (and the types above 4, which the game's data
        // does not use) reads what an earlier channel left (test 279: their results change with the order),
        // so a call with one runs in order as before.
        if (const std::uint32_t type = g.u16(end, -8) & 0xFu; type == 3u || type > 4u) {
            ok = false;
            split::tally(4);
            break;
        }
        std::uint32_t grp = group_of[index];
        if (grp == 0u) {   // (0: not seen in this call; stored as group + 1)
            if (groups == 256u) { ok = false; break; }
            grp = ++groups;
            group_of[index] = static_cast<std::uint16_t>(grp);
            touched[ntouched++] = static_cast<std::uint16_t>(index);
            d.first[grp - 1u] = ch;
        } else {
            d.next[last_of[grp - 1u]] = static_cast<std::uint16_t>(ch);
        }
        last_of[grp - 1u] = static_cast<std::uint16_t>(ch);
    }
    for (std::uint32_t k = 0; k < ntouched; ++k) group_of[touched[k]] = 0u;
    if (!ok) return false;
    if (groups < 2u) {
        split::tally(5);
        return false;
    }
    d.g = &g;
    d.base = &l;
    d.memory = &memory;
    d.game = &ctx;
    d.worker = ctx;
    d.bones = bones;
    d.bone_base = g.u32(l.object, 12);
    split::Job job;
    job.run = run_split_group;
    job.data = &d;
    job.groups = groups;
    split::run(job);
    return true;
}

} // namespace d012::anim

namespace d012 {

// The hand-written 0x089B1994 (entered at its start; "Hand-written functions" on).
inline bool native_089B1994(psprecomp::CorpusRuntime &rt, psprecomp::AllegrexContext &ctx,
                            psprecomp::AotFastView &memory) {
    psprecomp::count_call(0u, 0x089B1994u);   // (the [calls] line; counted with the switch off too)
    if (!g_natives_on.load(std::memory_order_relaxed)) return false;
    using namespace anim;
    const Guest g{memory.ram_base()};
    const std::uint32_t sp = ctx.gpr[29], ra = ctx.gpr[31], frame = sp - 112u;
    // What the calling convention preserves, as it was at entry: put back at the exits, and written into
    // the frame (where the guest's prologue saved them) before a call.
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
    l.s7 = ctx.gpr[23];   // (the prologue's mov.s f24, f13 at 0x089B19B4: the argument)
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
    // A call to another game function, as the guest makes it: the frame as its prologue wrote it (and
    // the stack slots the generated code reads after the call), sp, ra, and the target; false when it
    // did not come back to `back` -- a thread switch inside it, or the chain's depth limit -- and the
    // generated code takes over at `back` from the state written out here (the native then returns).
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

    // The time (flags & 1): t = state[28] + state[24] * dt, against [start, end] = state[16], state[20].
    if ((l.flags & 1u) != 0u) {
        const float speed = g.f32(l.state, 24), old_time = g.f32(l.state, 28), end = g.f32(l.state, 20);
        const float start = g.f32(l.state, 16);
        const float time = old_time + speed * ctx.fpr[12];
        const std::uint32_t wrap = g.u16(l.state, 14);
        bool past_end = end <= time;
        if (past_end && (!(old_time <= end) || old_time == time)) past_end = false;   // L_1F30 -> L_1A20
        if (past_end) {
            if (wrap != 0u) {
                // L_24D0: past the end of a looping clip: the cursors cleared (0x08935828(cursors, 0,
                // count * 2)), the time back to the start.
                ctx.gpr[4] = g.u32(l.state, 8);
                ctx.gpr[5] = 0u;
                ctx.gpr[6] = g.u16(l.state, 12) << 1u;
                // (what the guest has set by now and the generated code reads from 0x089B24E0 on: s0 = the
                // state, fp = the object, f24 = the default weight -- the prologue's -- and f20 = the start;
                // the other s registers and f21-f25 are still the caller's, as in ctx)
                ctx.gpr[16] = l.state;
                ctx.gpr[30] = l.object;
                ctx.fpr[24] = l.weight_default;
                ctx.fpr[20] = start;
                ctx.fpr[12] = time;      // (as the guest leaves it: the new time)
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
    if ((g.u32(l.object, 48) & 4u) == 0u)   // L_1F74: snapped to whole frames
        l.time = static_cast<float>(static_cast<std::int32_t>(
            ctx.fpu_float_to_word_ct<3u>(l.time + g.f32(0x089D0000u, 8616))));
    // L_1A84
    l.count = g.u16(l.state, 12);
    l.record = g.u32(l.state, 4);
    l.cursor = g.u32(l.state, 8);
    if (static_cast<std::int32_t>(l.count - 1u) < 0) return leave(l.count - 1u, 0x089D0000u);
    l.one = g.f32(0x089D0000u, 8620);
    l.i = 0u;
    if (split_channels(g, l, ctx, memory)) return leave(l.count, l.count);   // (the loop's exit at L_1AF8)
    for (;;) {
        // L_1AA8
        const std::uint32_t end = l.record + 16u;
        const std::uint32_t index = g.u16(end, -2);
        const std::uint32_t bones = g.u16(l.object, 32);
        const std::uint32_t bone = g.u32(l.object, 12) + (index << 8u);
        const std::uint32_t next_cursor = l.cursor + 2u;
        // The next channel's bone, asked for now (test 217): this code stalls on the data cache for a
        // quarter to a third of its cycles (test 215's counters), and the bones are 256-byte records
        // reached by index, out of order. Its first two lines and the one at 192 (196-215, read
        // below). A prefetch changes no result and never faults.
        if (l.i + 1u < l.count && (&d012_prefetch_on == nullptr || d012_prefetch_on != 0)) {
            const std::uint32_t next_index = g.u16(end + 16u, -2);
            if (next_index < bones) {
                const std::uint8_t *next = psprecomp::aot_host(g.ram, g.u32(l.object, 12) + (next_index << 8u));
                __builtin_prefetch(next + 192);
                __builtin_prefetch(next);
                __builtin_prefetch(next + 32);
            }
        }
        const Head head = channel_head(g, l, end, bone, index, bones);
        const Do what = head.what;
        const float weight = head.weight;
        const bool calls = what == Do::call, skip = what == Do::skip;
        if (calls) {
            // L_1F14: 0x089B9150(record, cursor, object; f12 = time, f13 = weight), back at 0x089B1F28,
            // where the generated code reads sp+8 (i), sp+20 (count), sp+0 (the next cursor), s1 (the
            // record's end), fp, f23 (the time), f25 (1.0).
            g.w32(frame, 0, next_cursor);
            g.w32(frame, 8, l.i);
            g.w32(frame, 20, l.count);
            ctx.gpr[4] = l.record;
            ctx.gpr[5] = l.cursor;
            ctx.gpr[6] = l.object;
            ctx.fpr[12] = l.time;
            ctx.fpr[13] = weight;
            // (every s register as the guest has it here: if the call does not come back, the generated
            // code continues from them -- the evaluation's carried s0, s2, s4, s6, s7 included; the
            // reviewer, test 208)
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
        else if (!skip) evaluate_channel(g, l, end, bone, weight, ctx, memory);   // (a call or an evaluation)
        // L_1AF8
        ++l.i;
        if (l.i == l.count) return leave(l.count, l.i);
        l.cursor = next_cursor;
        l.record = end;
    }
}

} // namespace d012
