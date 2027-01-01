// The game's PCM volume loop by hand: EBOOT 0x08992E30-0x08992E9C, inside 0x08992C28.
//
//   for (i = a0; i < s0; ++i) { L[s1+i] = trunc(L[s1+i] * vol); R[s1+i] = trunc(R[s1+i] * vol); }
//
// The samples are interleaved 16-bit stereo at *(s2+52), vol is *(float *)(s2+40), and the low 16 bits of
// each result are stored. The generated loop reloads the buffer pointer and vol after every store because
// they could alias; here NEON does eight frames at a time.
//
// Bit-exact with the game: int16 to float is exact, the multiply rounds the same, and NEON's flush-to-zero
// only affects products below 2^-126, which truncate to 0 anyway. vcvt.s32.f32 truncates toward zero and
// saturates like the generated code does for every finite product, and vmovn keeps the low 16 bits. At the
// end a0-a3 and $f12-$f14 hold what the generated loop leaves there.
//
// Returns 0 and lets the generated loop run when vol isn't finite (NaN and infinity products differ), when
// the samples would overlap s2+40..s2+55 (vol or the pointer would change mid-loop), or when the buffer
// isn't 2-byte aligned or would wrap. Tested by vita/natives/tests/volume_test.cpp.
#pragma once
#include "d012_natives_switch.hpp"

#include "psprecomp/corpus_abi.hpp"

#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

namespace d012 {

[[gnu::always_inline]] inline bool volume_on() noexcept {
    return natives_on();
}

namespace volume_detail {
constexpr std::uint32_t kMask = PSPRECOMP_AOT_RAM_MASK;
[[gnu::always_inline]] inline std::int16_t scale(std::int16_t s, float vol, const psprecomp::AllegrexContext &ctx) noexcept {
    return static_cast<std::int16_t>(ctx.fpu_float_to_word_ct<1u>(psprecomp::psprecomp_mul_s(static_cast<float>(s), vol)));
}
}  // namespace volume_detail

// Replace hook at 0x08992E30 (vita/perf/hooks.txt). Returns 1 when done (continue at 0x08992EA0), 0 to
// decline.
[[gnu::hot]] inline int volume_loop_hook(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &aot_mem) noexcept {
    using namespace volume_detail;
    std::uint8_t *const ram = aot_mem.ram_base();
    const std::uint32_t s0 = ctx.gpr[16], s1 = ctx.gpr[17], s2 = ctx.gpr[18], i0 = ctx.gpr[4];
    if (!(static_cast<std::int32_t>(i0) < static_cast<std::int32_t>(s0))) return 0;
    float vol;
    std::uint32_t buf;
    const std::uint32_t hdr = s2 & kMask;                      // base masked first, then +40, like the game
    std::memcpy(&vol, ram + hdr + 40u, 4);
    std::memcpy(&buf, ram + hdr + 52u, 4);
    if (!std::isfinite(vol)) return 0;
    const std::uint32_t count = s0 - i0;                       // frames, 1 to 2^32-1
    const std::uint32_t start = (buf + 4u * (s1 + i0)) & kMask;
    if ((start & 1u) != 0u || count > (kMask + 1u) / 4u || start + 4ull * count > kMask + 1ull) return 0;
    if (hdr + 40ull < start + 4ull * count && start < hdr + 56ull) return 0;   // overlaps vol or the pointer

    std::uint8_t *p = ram + start;
    std::int16_t last_right;
    std::memcpy(&last_right, p + 4u * (count - 1u) + 2u, 2);   // read before anything is stored
    std::uint32_t k = 0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    const float32x4_t v = vdupq_n_f32(vol);
    const auto lane = [&v](int16x8_t s) {
        const int32x4_t lo = vcvtq_s32_f32(vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(s))), v));
        const int32x4_t hi = vcvtq_s32_f32(vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(s))), v));
        return vcombine_s16(vmovn_s32(lo), vmovn_s32(hi));
    };
    // The loop mostly waits on memory, so prefetch the first 128 bytes and then stay 128 bytes ahead.
    for (std::uint32_t ahead = 0; ahead < 128u; ahead += 32u) __builtin_prefetch(p + ahead, 1);
    for (; k + 8u <= count; k += 8u, p += 32) {
        __builtin_prefetch(p + 128, 1);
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
