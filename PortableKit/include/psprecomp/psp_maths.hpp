// The PSP's own vector maths, to the last bit.
//
// The PSP's vector unit does not round like ordinary hardware in two places: sums of products (dot products, matrix
// products, cross and quaternion products), and 1/x, roots, sine, cosine, arc sine, powers and logarithms. Everything
// here gives the PSP's results exactly, as measured with vita/psp_maths. A replay recorded on a PSP holds the buttons
// only, so it plays back right only with these.
//
// While on() is false, the port's ordinary maths is used instead (a little faster; last bits differ).
#pragma once

#include "psprecomp/psp_maths_tables.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#if defined(__ARM_NEON) && !defined(PSPRECOMP_VFPU_NO_NEON)
#include <arm_neon.h>
#endif

namespace psprecomp::psp_maths {

// The switch. A program and each overlay module have a copy of these two; the runtime points them all at one bool
// (CorpusProcessState::psp_maths). Without a runtime (tests), g_alone is the switch.
inline bool g_alone = false;
inline const bool *g_on = &g_alone;
[[nodiscard, gnu::always_inline]] inline bool on() noexcept { return *g_on; }

namespace detail {
inline constexpr std::uint32_t kSign = 0x80000000u, kInfinity = 0x7F800000u, kNan = 0x7F800001u, kFraction = 0x007FFFFFu,
                               kLeading = 0x00800000u, kOne = 0x3F800000u;

[[nodiscard, gnu::always_inline]] inline std::uint32_t bits(float v) noexcept { return std::bit_cast<std::uint32_t>(v); }
[[nodiscard, gnu::always_inline]] inline float number(std::uint32_t v) noexcept { return std::bit_cast<float>(v); }
[[nodiscard, gnu::always_inline]] inline std::uint32_t exponent(std::uint32_t v) noexcept { return (v >> 23u) & 255u; }

// One of the 128 pieces at input `at` (0 to 65535): a whole number of 2^unit.
[[nodiscard, gnu::always_inline]] inline std::int32_t curve(const Piece &p, std::uint32_t at) noexcept {
    const std::int32_t d = static_cast<std::int32_t>(at) - 32768, h = d >> 6;
    const std::int32_t square = (p.c2 * ((h * h + 255) >> 8)) >> 9;
    return static_cast<std::int32_t>((p.c0 + static_cast<std::int64_t>(p.c1) * d + static_cast<std::int64_t>(square) * 32768) >> 17);
}
[[nodiscard, gnu::always_inline]] inline std::int32_t curve(const Piece *pieces, std::uint32_t input) noexcept {
    return curve(pieces[input >> 16u], input & 0xFFFFu);
}
// A curve result from 2^21 to 2^22 as the float with that fraction, `base` being 2^21's.
[[nodiscard, gnu::always_inline]] inline std::uint32_t from_curve(std::int32_t value, std::uint32_t base) noexcept {
    return base + (static_cast<std::uint32_t>(value - (1 << 21)) << 2u);
}
// A float's exponent moved by k; 0 or infinity past the ends.
[[nodiscard, gnu::always_inline]] inline std::uint32_t scaled(std::uint32_t v, std::int32_t k) noexcept {
    const std::int32_t e = static_cast<std::int32_t>(exponent(v)) + k;
    if (e <= 0) return 0u;
    if (e >= 255) return kInfinity;
    return v + (static_cast<std::uint32_t>(k) << 23u);
}
// value * 2^unit, value 0 to 2^24.
[[nodiscard, gnu::always_inline]] inline std::uint32_t whole(std::uint32_t value, std::int32_t unit) noexcept {
    if (value == 0u) return 0u;
    const std::int32_t up = std::countl_zero(value) - 8;
    return ((static_cast<std::uint32_t>(unit + 149 - up) << 23u) + (value << up));   // the leading 1 adds one more
}
// |v| in 1/2^23ths, the way the PSP reads an angle.
[[nodiscard, gnu::always_inline]] inline std::uint32_t fixed(std::uint32_t v) noexcept {
    const std::int32_t k = static_cast<std::int32_t>(exponent(v)) - 127;
    const std::uint32_t m = (v & kFraction) | kLeading;
    if (exponent(v) == 0u || k < -23 || (k > 0 && (k & 31) == 0)) return 0u;
    return k >= 0 ? m << (k & 31) : m >> -k;
}
// cosine of r / 2^23 quarter turns, r from 0 to 2^23; the sine is the same curve from its other end.
[[nodiscard, gnu::always_inline]] inline std::uint32_t quarter(std::uint32_t r) noexcept {
    if (r >> 23u) return 0u;
    const Piece &p = kCosine[r >> 16u];
    return whole(static_cast<std::uint32_t>(curve(p, r & 0xFFFFu)), p.unit);
}
} // namespace detail

[[nodiscard, gnu::noinline]] inline float reciprocal(float value) noexcept {
    using namespace detail;
    const std::uint32_t x = bits(value), sign = x & kSign, e = exponent(x), m = x & kFraction;
    if (e == 0u) return number(sign | kInfinity);
    if (e == 255u) return number(sign | (m != 0u ? kNan : 0u));
    return number(sign | scaled(from_curve(curve(kReciprocal, m), 0x3F000000u), 127 - static_cast<std::int32_t>(e)));
}

[[nodiscard, gnu::noinline]] inline float inverse_root(float value) noexcept {
    using namespace detail;
    const std::uint32_t x = bits(value), e = exponent(x), m = x & kFraction;
    if (e == 0u) return number((x & kSign) | kInfinity);
    if ((x & kSign) != 0u || (e == 255u && m != 0u)) return number((x & kSign) | kNan);
    if (e == 255u) return 0.0f;
    const std::uint32_t odd = ~e & 1u;   // from 2 to 4
    const std::int32_t half = (static_cast<std::int32_t>(e) - 127 - static_cast<std::int32_t>(odd)) / 2;
    return number(from_curve(curve(kInverseRoot, odd << 22u | m >> 1u), 0x3F000000u) - (static_cast<std::uint32_t>(half) << 23u));
}

[[nodiscard, gnu::noinline]] inline float root(float value) noexcept {
    using namespace detail;
    const std::uint32_t x = bits(value), e = exponent(x), m = x & kFraction;
    if (e == 0u) return 0.0f;
    if ((x & kSign) != 0u || (e == 255u && m != 0u)) return number(kNan);
    if (e == 255u) return number(kInfinity);
    const std::uint32_t odd = ~e & 1u;
    const std::int32_t half = (static_cast<std::int32_t>(e) - 127 - static_cast<std::int32_t>(odd)) / 2;
    return number(from_curve(curve(kRoot, odd << 22u | m >> 1u), kOne) + (static_cast<std::uint32_t>(half) << 23u));
}

// Sine and cosine of an angle in quarter turns.
[[nodiscard, gnu::noinline]] inline float sine(float value) noexcept {
    using namespace detail;
    const std::uint32_t x = bits(value), sign = x & kSign;
    if (exponent(x) == 255u) return number(sign | kNan);
    const std::uint32_t f = fixed(x), r = f & kFraction;
    return number(quarter((f & kLeading) != 0u ? r : kLeading - r) ^ ((f >> 24u) & 1u) << 31u ^ sign);
}
[[nodiscard, gnu::noinline]] inline float cosine(float value) noexcept {
    using namespace detail;
    const std::uint32_t x = bits(value);
    if (exponent(x) == 255u) return number(kNan);
    const std::uint32_t f = fixed(x), r = f & kFraction, turned = (f >> 23u) & 1u;
    return number(quarter(turned != 0u ? kLeading - r : r) ^ (turned ^ ((f >> 24u) & 1u)) << 31u);
}
// Arc sine in quarter turns.
[[nodiscard, gnu::noinline]] inline float arc_sine(float value) noexcept {
    using namespace detail;
    const std::uint32_t x = bits(value), sign = x & kSign, a = x & ~kSign;
    if (a >= kOne) return a == kOne ? value : number(sign | kNan);
    const std::uint32_t r = fixed(x);
    const Piece &p = kArcSine[r >> 16u];
    return number(sign | whole(static_cast<std::uint32_t>(curve(p, r & 0xFFFFu)), p.unit));
}

// 2^x and log2(x). (log2 from 4 up: the last bits are not known to be the PSP's.)
[[nodiscard, gnu::noinline]] inline float power(float value) noexcept {
    using namespace detail;
    const std::uint32_t x = bits(value), e = exponent(x);
    const bool negative = (x & kSign) != 0u;
    if (e == 255u && (x & kFraction) != 0u) return number(kNan);
    if (e >= 127u + 8u) return negative ? 0.0f : number(kInfinity);
    if (e == 0u) return 1.0f;
    std::int32_t f = static_cast<std::int32_t>(fixed(x));
    if (negative) f = ~f;
    return number(scaled(from_curve(curve(kPower, static_cast<std::uint32_t>(f) & kFraction), kOne), f >> 23));
}
[[nodiscard, gnu::noinline]] inline float logarithm(float value) noexcept {
    using namespace detail;
    const std::uint32_t x = bits(value), e = exponent(x), m = x & kFraction;
    if (e == 0u) return number(kSign | kInfinity);
    if ((x & kSign) != 0u || (e == 255u && m != 0u)) return number(kNan);
    if (e == 255u) return number(kInfinity);
    const std::int32_t k = static_cast<std::int32_t>(e) - 127;
    if (k >= 0) {
        const std::uint32_t part = static_cast<std::uint32_t>(curve(kLogUp, m));
        if (k == 0) return number(whole(part, -22));
        const std::int32_t cut = 31 - std::countl_zero(static_cast<std::uint32_t>(k));
        return number(whole(((static_cast<std::uint32_t>(k) << 22u) + part) >> cut, cut - 22));
    }
    const std::uint32_t part = static_cast<std::uint32_t>(-curve(kLogDown, m)) + (static_cast<std::uint32_t>(-1 - k) << 15u);
    return number(kSign | whole(part, -15));
}

// The sum of N products a[i] * b[i]. Each product keeps 23 fraction bits, one more, and whether anything was cut off.
// All are lined up with the one that has the largest exponent, two bits finer, what falls below is dropped, and the sum
// of those whole numbers is cut to 24 bits and up to 3 more, then rounded to the nearest float, halves to even.
template <std::uint32_t N>
[[nodiscard, gnu::noinline]] float dot(const float *a, const float *b) noexcept {
    using namespace detail;
    static_assert(N >= 2u && N <= 4u);
    std::int32_t e[N], top = 0;
    std::uint32_t m[N], signs[N];
#pragma GCC unroll 4
    for (std::uint32_t i = 0; i < N; ++i) {
        std::uint32_t x, y;
        std::memcpy(&x, a + i, 4u);
        std::memcpy(&y, b + i, 4u);
        const std::uint32_t ex = exponent(x), ey = exponent(y);
        signs[i] = static_cast<std::uint32_t>(static_cast<std::int32_t>(x ^ y) >> 31);
        if (ex == 255u || ey == 255u) [[unlikely]] {   // infinities and NaNs, by the ordinary rules
            float sum = 0.0f;
            for (std::uint32_t j = 0; j < N; ++j) {
                const std::uint32_t ea = exponent(bits(a[j])), eb = exponent(bits(b[j]));
                if (ea == 255u || eb == 255u) sum += (ea == 0u ? 0.0f : a[j]) * (eb == 0u ? 0.0f : b[j]);
            }
            return std::isnan(sum) ? number(kNan) : sum;
        }
        if (ex == 0u || ey == 0u) {
            m[i] = 0u;
            e[i] = 0;
            continue;
        }
        const std::uint64_t p = static_cast<std::uint64_t>(x << 8u | kSign) * (((y & kFraction) | kLeading) << 2u);
        m[i] = static_cast<std::uint32_t>(p >> 32u) << 1u | (static_cast<std::uint32_t>(p) != 0u ? 1u : 0u);
        e[i] = static_cast<std::int32_t>(ex + ey);
        if (e[i] > top) top = e[i];
    }
    std::int32_t sum = 0;
#pragma GCC unroll 4
    for (std::uint32_t i = 0; i < N; ++i) {
        const std::uint32_t down = static_cast<std::uint32_t>(top - e[i]);
        const std::uint32_t v = down < 32u ? m[i] >> down : 0u;
        sum += static_cast<std::int32_t>((v ^ signs[i]) - signs[i]);
    }
    const std::uint32_t sign = static_cast<std::uint32_t>(sum) & kSign;
    const std::uint32_t v = static_cast<std::uint32_t>(sum < 0 ? -sum : sum) >> 2u;
    if (v == 0u) return number(sign);
    const std::int32_t cut = 8 - std::countl_zero(v);
    const std::int32_t x = top - 127 + cut;
    std::uint32_t fraction;   // with the leading 1
    if (cut > 0) fraction = (v + ((1u << (cut - 1)) - 1u) + ((v >> cut) & 1u)) >> cut;
    else fraction = v << -cut;
    if (x <= 0) return number(sign);
    if (x >= 255) return number(sign | kInfinity);
    return number(sign | ((static_cast<std::uint32_t>(x - 1) << 23u) + fraction));   // a carry goes into the exponent
}

// VCRSP.T: three two-term sums. (Its third lane is a four-term one whose other two terms are 0.)
inline void cross(float *r, const float *s, const float *t) noexcept {
    const float s0[2]{s[1], s[2]}, t0[2]{t[2], -t[1]}, s1[2]{s[2], s[0]}, t1[2]{t[0], -t[2]}, t2[2]{t[1], -t[0]};
    const float x = dot<2u>(s0, t0), y = dot<2u>(s1, t1), z = dot<2u>(s, t2);
    r[0] = x, r[1] = y, r[2] = z;
}

// VQMUL.Q: four four-term sums.
inline void quaternion_product(float *r, const float *s, const float *t) noexcept {
    const float t0[4]{t[3], t[2], -t[1], t[0]}, t1[4]{-t[2], t[3], t[0], t[1]}, t2[4]{t[1], -t[0], t[3], t[2]},
        t3[4]{-t[0], -t[1], -t[2], t[3]};
    const float a = dot<4u>(s, t0), b = dot<4u>(s, t1), c = dot<4u>(s, t2), d = dot<4u>(s, t3);
    r[0] = a, r[1] = b, r[2] = c, r[3] = d;
}

#if defined(__ARM_NEON) && !defined(PSPRECOMP_VFPU_NO_NEON)
namespace detail {
// Four floats taken apart: fraction with its leading 1, exponent (far below any other for 0, far above for infinities
// and NaNs), and the floats themselves for their signs.
struct Parts {
    uint32x4_t fraction;
    int32x4_t exponent;
};
[[gnu::always_inline]] inline Parts parts(float32x4_t q, bool lifted) noexcept {
    const uint32x4_t x = vreinterpretq_u32_f32(q);
    const uint32x4_t e = vshrq_n_u32(vshlq_n_u32(x, 1), 24);
    const uint32x4_t zero = vceqq_u32(e, vdupq_n_u32(0u)), special = vceqq_u32(e, vdupq_n_u32(255u));
    uint32x4_t m = vorrq_u32(vshlq_n_u32(x, 8), vdupq_n_u32(0x80000000u));
    if (!lifted) m = vshrq_n_u32(m, 6);   // 2 up instead of 8, so that the product's upper word is what is kept
    m = vbicq_u32(m, zero);
    const int32x4_t away = vaddq_s32(vandq_s32(vreinterpretq_s32_u32(zero), vdupq_n_s32(-0x1000)),
                                     vandq_s32(vreinterpretq_s32_u32(special), vdupq_n_s32(0x4000)));
    return {m, vaddq_s32(vreinterpretq_s32_u32(e), away)};
}
} // namespace detail

// `count` times four sums at once: out[n] = terms[0] * t[n].lane 0 + terms[1] * t[n].lane 1 ... (`side` of them).
template <std::uint32_t Side>
[[gnu::noinline]] void products(const float32x4_t *terms, const float32x4_t *t, float32x4_t *out, std::uint32_t count) noexcept {
    using namespace detail;
    Parts s[Side];
#pragma GCC unroll 4
    for (std::uint32_t c = 0; c < Side; ++c) s[c] = parts(terms[c], true);
    const int32x4_t none = vdupq_n_s32(-32);
    for (std::uint32_t n = 0; n < count; ++n) {
        const Parts by = parts(t[n], false);
        uint32x4_t m[Side];
        int32x4_t e[Side], top = vdupq_n_s32(-0x4000);
        const auto term = [&](std::uint32_t c, uint32x2_t fraction, int32x2_t exponent, auto lane) {
            const uint64x2_t low = vmull_lane_u32(vget_low_u32(s[c].fraction), fraction, decltype(lane)::value);
            const uint64x2_t high = vmull_lane_u32(vget_high_u32(s[c].fraction), fraction, decltype(lane)::value);
            const uint32x4x2_t p = vuzpq_u32(vreinterpretq_u32_u64(low), vreinterpretq_u32_u64(high));
            m[c] = vsubq_u32(vshlq_n_u32(p.val[1], 1), vtstq_u32(p.val[0], p.val[0]));   // the mask is -1: one more
            e[c] = vaddq_s32(s[c].exponent, vdupq_lane_s32(exponent, decltype(lane)::value));
            top = vmaxq_s32(top, e[c]);
        };
        constexpr std::integral_constant<int, 0> first{};
        constexpr std::integral_constant<int, 1> second{};
        term(0u, vget_low_u32(by.fraction), vget_low_s32(by.exponent), first);
        term(1u, vget_low_u32(by.fraction), vget_low_s32(by.exponent), second);
        if constexpr (Side >= 3u) term(2u, vget_high_u32(by.fraction), vget_high_s32(by.exponent), first);
        if constexpr (Side >= 4u) term(3u, vget_high_u32(by.fraction), vget_high_s32(by.exponent), second);
        int32x4_t sum = vdupq_n_s32(0);
        const auto add = [&](std::uint32_t c, float32x2_t half, auto lane) {
            const int32x4_t v = vreinterpretq_s32_u32(vshlq_u32(m[c], vmaxq_s32(vsubq_s32(e[c], top), none)));
            const int32x4_t sign = vshrq_n_s32(veorq_s32(vreinterpretq_s32_f32(terms[c]),
                                                        vreinterpretq_s32_f32(vdupq_lane_f32(half, decltype(lane)::value))), 31);
            sum = vaddq_s32(sum, vsubq_s32(veorq_s32(v, sign), sign));
        };
        add(0u, vget_low_f32(t[n]), first);
        add(1u, vget_low_f32(t[n]), second);
        if constexpr (Side >= 3u) add(2u, vget_high_f32(t[n]), first);
        if constexpr (Side >= 4u) add(3u, vget_high_f32(t[n]), second);
        // To a float (which rounds to nearest, halves to even), then its exponent moved.
        const uint32x4_t sign = vandq_u32(vreinterpretq_u32_s32(sum), vdupq_n_u32(kSign));
        const uint32x4_t v = vshrq_n_u32(vreinterpretq_u32_s32(vabsq_s32(sum)), 2);
        const uint32x4_t f = vreinterpretq_u32_f32(vcvtq_f32_u32(v));
        const int32x4_t move = vsubq_s32(top, vdupq_n_s32(277));
        const int32x4_t x = vaddq_s32(vreinterpretq_s32_u32(vshrq_n_u32(f, 23)), move);
        uint32x4_t r = vaddq_u32(f, vshlq_n_u32(vreinterpretq_u32_s32(move), 23));
        r = vandq_u32(r, vandq_u32(vtstq_u32(v, v), vcgtq_s32(x, vdupq_n_s32(0))));
        r = vbslq_u32(vcgtq_s32(x, vdupq_n_s32(254)), vdupq_n_u32(kInfinity), r);
        r = vandq_u32(r, vtstq_u32(v, v));
        r = vorrq_u32(r, sign);
        const uint32x4_t special = vcgtq_s32(top, vdupq_n_s32(0x2000));
        const uint32x2_t some = vorr_u32(vget_low_u32(special), vget_high_u32(special));
        if (vget_lane_u64(vreinterpret_u64_u32(some), 0) != 0u) [[unlikely]] {   // infinities and NaNs
            float rows[4][4], by_lane[4], lanes[4];
            for (std::uint32_t c = 0; c < Side; ++c) vst1q_f32(rows[c], terms[c]);
            vst1q_f32(by_lane, t[n]);
            for (std::uint32_t lane = 0; lane < 4u; ++lane) {
                float column[4]{};
                for (std::uint32_t c = 0; c < Side; ++c) column[c] = rows[c][lane];
                lanes[lane] = dot<Side>(column, by_lane);
            }
            r = vbslq_u32(special, vreinterpretq_u32_f32(vld1q_f32(lanes)), r);
        }
        out[n] = vreinterpretq_f32_u32(r);
    }
}
#endif

// The vector unit's operations, one way or the other. The generated code, the interpreter and the hand-written functions
// all go through these.
#define PSPRECOMP_PSP_MATHS_CHOICE [[nodiscard, gnu::always_inline]] inline
inline constexpr float kHalfPi = 1.57079632679489661923f, kTwoOverPi = 0.63661977236758134308f;
PSPRECOMP_PSP_MATHS_CHOICE float vrcp(float v) noexcept { return on() ? reciprocal(v) : 1.0f / v; }
PSPRECOMP_PSP_MATHS_CHOICE float vrsq(float v) noexcept { return on() ? inverse_root(v) : 1.0f / std::sqrt(v); }
PSPRECOMP_PSP_MATHS_CHOICE float vsqrt(float v) noexcept { return on() ? root(v) : std::fabs(std::sqrt(v)); }
PSPRECOMP_PSP_MATHS_CHOICE float vsin(float v) noexcept { return on() ? sine(v) : std::sin(v * kHalfPi); }
PSPRECOMP_PSP_MATHS_CHOICE float vcos(float v) noexcept { return on() ? cosine(v) : std::cos(v * kHalfPi); }
PSPRECOMP_PSP_MATHS_CHOICE float vasin(float v) noexcept { return on() ? arc_sine(v) : std::asin(v) * kTwoOverPi; }
PSPRECOMP_PSP_MATHS_CHOICE float vexp2(float v) noexcept { return on() ? power(v) : std::exp2(v); }
PSPRECOMP_PSP_MATHS_CHOICE float vrexp2(float v) noexcept { return on() ? power(-v) : 1.0f / std::exp2(v); }
PSPRECOMP_PSP_MATHS_CHOICE float vlog2(float v) noexcept { return on() ? logarithm(v) : std::log2(v); }
// Off: from 0, in order.
template <std::uint32_t N>
PSPRECOMP_PSP_MATHS_CHOICE float vdot(const float *a, const float *b) noexcept {
    if (on()) return dot<N>(a, b);
    float sum = 0.0f;
#pragma GCC unroll 4
    for (std::uint32_t i = 0; i < N; ++i) sum += a[i] * b[i];
    return sum;
}
// Off: a[0] * b[0] and up, without the 0 in front (which only the sign of a 0 shows).
template <std::uint32_t N>
PSPRECOMP_PSP_MATHS_CHOICE float vdot_plain(const float *a, const float *b) noexcept {
    if (on()) return dot<N>(a, b);
    float sum = a[0] * b[0];
#pragma GCC unroll 4
    for (std::uint32_t i = 1; i < N; ++i) sum += a[i] * b[i];
    return sum;
}
// Two terms (a0 * b0 + a1 * b1 from 0), given one by one.
PSPRECOMP_PSP_MATHS_CHOICE float vdot2(float a0, float a1, float b0, float b1) noexcept {
    if (on()) {
        const float a[2]{a0, a1}, b[2]{b0, b1};
        return dot<2u>(a, b);
    }
    return 0.0f + a0 * b0 + a1 * b1;
}
#undef PSPRECOMP_PSP_MATHS_CHOICE

} // namespace psprecomp::psp_maths
