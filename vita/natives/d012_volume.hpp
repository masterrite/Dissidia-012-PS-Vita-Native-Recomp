// The game's PCM volume loop, hand-written (test 228): EBOOT 0x08992E30-0x08992E9C, inside 0x08992C28.
//
//   for (i = a0; i < s0; ++i) { L[s1+i] = trunc(L[s1+i] * vol); R[s1+i] = trunc(R[s1+i] * vol); }
//
// on interleaved 16-bit stereo at *(s2+52), vol = *(float *)(s2+40), the result's low 16 bits stored.
// The generated loop reloads the buffer pointer and vol after every store (they could alias) and runs
// 29 guest instructions a frame; here eight frames go through NEON at a time.
//
// Exact, to the bit, guest memory and registers: the same single-precision products (int16 -> float
// is exact; the multiply rounds the same way; NEON's flush-to-zero only touches products below 2^-126,
// which truncate to 0 either way), truncation toward zero saturating at int32 (vcvt.s32.f32, as the
// generated fpu_float_to_word_ct<1> for every finite product), and the low 16 bits stored (vmovn).
// At the end a0..a3, $f12-$f14 hold what the generated loop leaves. It declines (returns 0: the
// generated loop runs) when vol is not finite (the NaN/infinity products differ), when the frames
// would overlap s2+40..s2+55 (vol or the pointer would change mid-loop), when the buffer is not
// 2-aligned or would wrap the guest address space. vita/natives/tests/volume_test.cpp checks it.
#pragma once

#include "psprecomp/corpus_abi.hpp"

#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

// (test 229) Test 228 measured it on the map: 0x08992C28 7,118 cycles a call against 26,544 (paired
// windows: -19,424 +- 5), 298,000 cycles a frame less; the frame -259,000 +- 44,000 cycles. Now always on
// (with "Hand-written functions"). What it has left is mostly waiting for the buffer (data stalls 48% of
// its cycles): bit 2 of pmu.cpp's d012_fast_mask (null: on) prefetches 128 bytes ahead.
extern "C" [[gnu::weak]] int d012_fast_mask;

namespace d012 {
[[gnu::weak]] extern std::atomic<bool> g_natives_on;

[[gnu::always_inline]] inline bool volume_on() noexcept {
    return &g_natives_on == nullptr || g_natives_on.load(std::memory_order_relaxed);
}

namespace volume_detail {
constexpr std::uint32_t kMask = PSPRECOMP_AOT_RAM_MASK;
[[gnu::always_inline]] inline std::int16_t scale(std::int16_t s, float vol, const psprecomp::AllegrexContext &ctx) noexcept {
    return static_cast<std::int16_t>(ctx.fpu_float_to_word_ct<1u>(psprecomp::psprecomp_mul_s(static_cast<float>(s), vol)));
}
}  // namespace volume_detail

// The replace hook at 0x08992E30 (vita/perf/hooks.txt): 1 = done, continue at 0x08992EA0; 0 = declined.
[[gnu::hot]] inline int volume_loop_hook(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &aot_mem) noexcept {
    using namespace volume_detail;
    std::uint8_t *const ram = aot_mem.ram_base();
    const std::uint32_t s0 = ctx.gpr[16], s1 = ctx.gpr[17], s2 = ctx.gpr[18], i0 = ctx.gpr[4];
    if (!(static_cast<std::int32_t>(i0) < static_cast<std::int32_t>(s0))) return 0;
    float vol;
    std::uint32_t buf;
    const std::uint32_t hdr = s2 & kMask;                      // (as the generated code: base masked, then +40)
    std::memcpy(&vol, ram + hdr + 40u, 4);
    std::memcpy(&buf, ram + hdr + 52u, 4);
    if (!std::isfinite(vol)) return 0;
    const std::uint32_t count = s0 - i0;                       // frames (1 .. 2^32-1)
    const std::uint32_t start = (buf + 4u * (s1 + i0)) & kMask;
    if ((start & 1u) != 0u || count > (kMask + 1u) / 4u || start + 4ull * count > kMask + 1ull) return 0;
    if (hdr + 40ull < start + 4ull * count && start < hdr + 56ull) return 0;   // (vol and the pointer: +40 .. +55)

    std::uint8_t *p = ram + start;
    std::int16_t last_right;
    std::memcpy(&last_right, p + 4u * (count - 1u) + 2u, 2);   // (before anything is stored)
    std::uint32_t k = 0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    const float32x4_t v = vdupq_n_f32(vol);
    const bool prefetch = &d012_fast_mask == nullptr || ((d012_fast_mask >> 2) & 1) != 0;
    const auto lane = [&v](int16x8_t s) {
        const int32x4_t lo = vcvtq_s32_f32(vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(s))), v));
        const int32x4_t hi = vcvtq_s32_f32(vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(s))), v));
        return vcombine_s16(vmovn_s32(lo), vmovn_s32(hi));
    };
    // (pld: the first 128 bytes, then 128 ahead of the loop; a prefetch never faults)
    if (prefetch)
        for (std::uint32_t ahead = 0; ahead < 128u; ahead += 32u) __builtin_prefetch(p + ahead, 1);
    for (; k + 8u <= count; k += 8u, p += 32) {
        if (prefetch) __builtin_prefetch(p + 128, 1);
        int16x8x2_t s = vld2q_s16(reinterpret_cast<const std::int16_t *>(p));
        s.val[0] = lane(s.val[0]);
        s.val[1] = lane(s.val[1]);
        vst2q_s16(reinterpret_cast<std::int16_t *>(p), s);
    }
#endif
    for (; k < count; ++k, p += 4) {
        std::int16_t s[2];
        std::memcpy(s, p, 4);
        s[0] = scale(s[0], vol, ctx);
        s[1] = scale(s[1], vol, ctx);
        std::memcpy(p, s, 4);
    }
    const std::uint32_t last = ctx.fpu_float_to_word_ct<1u>(psprecomp::psprecomp_mul_s(static_cast<float>(last_right), vol));
    ctx.gpr[4] = s0;
    ctx.gpr[5] = buf + 4u * (s1 + s0 - 1u) + 2u;
    ctx.gpr[6] = 0u;
    ctx.gpr[7] = last;
    ctx.fpr[12] = std::bit_cast<float>(last);
    ctx.fpr[13] = static_cast<float>(last_right);
    ctx.fpr[14] = vol;
    return 1;
}
}  // namespace d012
