// The VFPU's four-lane work with NEON, on a register file kept as 128 floats (matrix * 16 + column * 4 + row,
// AllegrexContext::vfpu's order).
//
// In that order a column register is four neighbouring floats, and the "transposed" matrix the game's
// products take as S is four neighbouring floats per term. So a quad can go between memory, the file and a
// NEON register whole. Done lane by lane through arrays on the stack (as the generated code did it) every
// product began with single-float stores that a 16-byte load right behind had to wait for, and the arrays
// were cleared with calls to memset.
//
// Every operation does the same multiplications and additions in the same order as the portable code in
// allegrex_context.hpp; with the PSP's own maths on (psp_maths.hpp), the sums of products are its instead. A register that isn't four neighbouring floats is moved lane by lane.
#pragma once

#if defined(__ARM_NEON) && !defined(PSPRECOMP_VFPU_NO_NEON)
#define PSPRECOMP_VFPU_NEON 1

#include "psprecomp/psp_maths.hpp"

#include <arm_neon.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace psprecomp::vfpu_quads {

#define PSPRECOMP_QUADS_INLINE [[gnu::always_inline]] inline

using Quad = float32x4_t;

// Where lane `lane` of vector register R (N lanes) is kept (as AllegrexContext::vfpu_vector_lane_index).
constexpr std::size_t lane_at(std::uint32_t r, std::uint32_t n, std::uint32_t lane) noexcept {
    if (n == 1u) return ((r >> 2u) & 7u) * 16u + (r & 3u) * 4u + ((r >> 5u) & 3u);
    const std::uint32_t row = n == 3u ? ((r >> 6u) & 1u) : ((r >> 5u) & 2u);
    const std::uint32_t base = (r << 2u) & 0x70u;
    return ((r >> 5u) & 1u) != 0u ? base + (r & 3u) + ((row + lane) & 3u) * 4u
                                  : base + (r & 3u) * 4u + ((row + lane) & 3u);
}
// Element (j, i) of matrix register M (as AllegrexContext::vfpu_matrix_index, sides 2 to 4).
constexpr std::size_t element_at(std::uint32_t m, std::uint32_t side, std::uint32_t j, std::uint32_t i) noexcept {
    const std::uint32_t base = ((m >> 2u) & 7u) * 16u, column = m & 3u;
    const std::uint32_t row = side == 3u ? ((m >> 6u) & 1u) : ((m >> 5u) & 2u);
    return ((m >> 5u) & 1u) != 0u ? base + ((row + i) & 3u) * 4u + ((column + j) & 3u)
                                  : base + ((column + j) & 3u) * 4u + ((row + i) & 3u);
}

// A run of N lanes at I0, I0+Step, ...; Whole: neighbours that start a quad, so the quad can be read as one.
template <std::size_t I0, std::size_t I1, std::size_t I2, std::size_t I3, std::uint32_t N>
struct Lanes {
    static constexpr bool kTogether = I1 == I0 + 1u && (N < 3u || I2 == I0 + 2u) && (N < 4u || I3 == I0 + 3u);
    static constexpr bool kWhole = kTogether && I0 % 4u == 0u;
    // Lanes past N hold anything.
    PSPRECOMP_QUADS_INLINE static Quad load(const float *f) noexcept {
        if constexpr (kWhole) {
            return vld1q_f32(f + I0);
        } else if constexpr (N == 3u && kTogether) {   // rows 1 to 3 of a column
            const Quad q = vld1q_f32(f + I0 - 1u);
            return vextq_f32(q, q, 1);
        } else {
            Quad q = vld1q_dup_f32(f + I0);
            if constexpr (N >= 2u) q = vld1q_lane_f32(f + I1, q, 1);
            if constexpr (N >= 3u) q = vld1q_lane_f32(f + I2, q, 2);
            if constexpr (N >= 4u) q = vld1q_lane_f32(f + I3, q, 3);
            return q;
        }
    }
    PSPRECOMP_QUADS_INLINE static void store(float *f, Quad q) noexcept {
        if constexpr (N == 4u && kTogether) {
            vst1q_f32(f + I0, q);
        } else if constexpr (kTogether) {
            vst1_f32(f + I0, vget_low_f32(q));
            if constexpr (N == 3u) vst1q_lane_f32(f + I2, q, 2);
        } else {
            vst1q_lane_f32(f + I0, q, 0);
            if constexpr (N >= 2u) vst1q_lane_f32(f + I1, q, 1);
            if constexpr (N >= 3u) vst1q_lane_f32(f + I2, q, 2);
            if constexpr (N >= 4u) vst1q_lane_f32(f + I3, q, 3);
        }
    }
};
template <std::uint32_t R, std::uint32_t N>
using Vector = Lanes<lane_at(R, N, 0u), lane_at(R, N, 1u), lane_at(R, N, 2u), lane_at(R, N, 3u), N>;
// Elements (J, 0..Side) and (0..Side, I) of a matrix.
template <std::uint32_t M, std::uint32_t Side, std::uint32_t J>
using Along = Lanes<element_at(M, Side, J, 0u), element_at(M, Side, J, 1u), element_at(M, Side, J, 2u),
                    element_at(M, Side, J, 3u), Side>;
template <std::uint32_t M, std::uint32_t Side, std::uint32_t I>
using Across = Lanes<element_at(M, Side, 0u, I), element_at(M, Side, 1u, I), element_at(M, Side, 2u, I),
                     element_at(M, Side, 3u, I), Side>;

template <std::uint32_t R, std::uint32_t N>
PSPRECOMP_QUADS_INLINE Quad load(const float *f) noexcept { return Vector<R, N>::load(f); }
template <std::uint32_t R, std::uint32_t N>
PSPRECOMP_QUADS_INLINE void store(float *f, Quad q) noexcept { Vector<R, N>::store(f, q); }

// q * lane L of t.
template <int L>
PSPRECOMP_QUADS_INLINE Quad times_lane(Quad q, Quad t) noexcept {
    return L < 2 ? vmulq_lane_f32(q, vget_low_f32(t), L & 1) : vmulq_lane_f32(q, vget_high_f32(t), L & 1);
}

// The matrix as Side quads, quad c holding elements (0..Side, c): what a product adds up.
struct Terms {
    Quad q[4];
};
template <std::uint32_t M, std::uint32_t Side>
PSPRECOMP_QUADS_INLINE Terms terms(const float *f) noexcept {
    Terms r;
    if constexpr (Across<M, Side, 0u>::kTogether) {
        r.q[0] = Across<M, Side, 0u>::load(f);
        r.q[1] = Across<M, Side, 1u>::load(f);
        r.q[2] = Side >= 3u ? Across<M, Side, 2u>::load(f) : r.q[1];
        r.q[3] = Side >= 4u ? Across<M, Side, 3u>::load(f) : r.q[1];
    } else {   // the other way round in the file: turned
        const Quad a = Along<M, Side, 0u>::load(f), b = Along<M, Side, 1u>::load(f);
        const Quad c = Side >= 3u ? Along<M, Side, 2u>::load(f) : a;
        const Quad d = Side >= 4u ? Along<M, Side, 3u>::load(f) : c;
        const float32x4x2_t ab = vtrnq_f32(a, b), cd = vtrnq_f32(c, d);
        r.q[0] = vcombine_f32(vget_low_f32(ab.val[0]), vget_low_f32(cd.val[0]));
        r.q[1] = vcombine_f32(vget_low_f32(ab.val[1]), vget_low_f32(cd.val[1]));
        r.q[2] = vcombine_f32(vget_high_f32(ab.val[0]), vget_high_f32(cd.val[0]));
        r.q[3] = vcombine_f32(vget_high_f32(ab.val[1]), vget_high_f32(cd.val[1]));
    }
    return r;
}

// The terms by the lanes of t, added in order from 0.
template <std::uint32_t Side>
PSPRECOMP_QUADS_INLINE Quad sum(const Terms &s, Quad t) noexcept {
    Quad r = vaddq_f32(vdupq_n_f32(0.0f), times_lane<0>(s.q[0], t));
    r = vaddq_f32(r, times_lane<1>(s.q[1], t));
    if constexpr (Side >= 3u) r = vaddq_f32(r, times_lane<2>(s.q[2], t));
    if constexpr (Side >= 4u) r = vaddq_f32(r, times_lane<3>(s.q[3], t));
    return r;
}

// VMMUL: d(a, b) = sum over c of s(b, c) * t(a, c). A product is the same with s and t (and a and b) changed
// over, so the way round is taken that has more of the three matrices in whole quads.
template <std::uint32_t D, std::uint32_t S, std::uint32_t T, std::uint32_t Side>
PSPRECOMP_QUADS_INLINE void mmul(float *f) noexcept {
    static_assert(Side >= 2u && Side <= 4u);
    constexpr int plain = Across<S, Side, 0u>::kTogether + Along<T, Side, 0u>::kTogether + Along<D, Side, 0u>::kTogether;
    constexpr int turned = Across<T, Side, 0u>::kTogether + Along<S, Side, 0u>::kTogether + Across<D, Side, 0u>::kTogether;
    if constexpr (plain >= turned) {
        const Terms s = terms<S, Side>(f);
        if (psp_maths::on()) {
            const Quad t[4]{Along<T, Side, 0u>::load(f), Along<T, Side, 1u>::load(f), Along<T, Side, 2u>::load(f),
                            Along<T, Side, 3u>::load(f)};
            Quad d[4];
            psp_maths::products<Side>(s.q, t, d, Side);
            Along<D, Side, 0u>::store(f, d[0]);
            Along<D, Side, 1u>::store(f, d[1]);
            if constexpr (Side >= 3u) Along<D, Side, 2u>::store(f, d[2]);
            if constexpr (Side >= 4u) Along<D, Side, 3u>::store(f, d[3]);
            return;
        }
        const Quad a = sum<Side>(s, Along<T, Side, 0u>::load(f));
        const Quad b = sum<Side>(s, Along<T, Side, 1u>::load(f));
        Quad c = a, d = a;
        if constexpr (Side >= 3u) c = sum<Side>(s, Along<T, Side, 2u>::load(f));
        if constexpr (Side >= 4u) d = sum<Side>(s, Along<T, Side, 3u>::load(f));
        Along<D, Side, 0u>::store(f, a);
        Along<D, Side, 1u>::store(f, b);
        if constexpr (Side >= 3u) Along<D, Side, 2u>::store(f, c);
        if constexpr (Side >= 4u) Along<D, Side, 3u>::store(f, d);
    } else {
        const Terms t = terms<T, Side>(f);
        if (psp_maths::on()) {
            const Quad s[4]{Along<S, Side, 0u>::load(f), Along<S, Side, 1u>::load(f), Along<S, Side, 2u>::load(f),
                            Along<S, Side, 3u>::load(f)};
            Quad d[4];
            psp_maths::products<Side>(t.q, s, d, Side);
            Across<D, Side, 0u>::store(f, d[0]);
            Across<D, Side, 1u>::store(f, d[1]);
            if constexpr (Side >= 3u) Across<D, Side, 2u>::store(f, d[2]);
            if constexpr (Side >= 4u) Across<D, Side, 3u>::store(f, d[3]);
            return;
        }
        const Quad a = sum<Side>(t, Along<S, Side, 0u>::load(f));
        const Quad b = sum<Side>(t, Along<S, Side, 1u>::load(f));
        Quad c = a, d = a;
        if constexpr (Side >= 3u) c = sum<Side>(t, Along<S, Side, 2u>::load(f));
        if constexpr (Side >= 4u) d = sum<Side>(t, Along<S, Side, 3u>::load(f));
        Across<D, Side, 0u>::store(f, a);
        Across<D, Side, 1u>::store(f, b);
        if constexpr (Side >= 3u) Across<D, Side, 2u>::store(f, c);
        if constexpr (Side >= 4u) Across<D, Side, 3u>::store(f, d);
    }
}

// VTFM / VHTFM: d(row) = sum over c of m(row, c) * v(c), the lanes of v from Input on being 0, the last 1.
template <std::uint32_t D, std::uint32_t M, std::uint32_t V, std::uint32_t Read, std::uint32_t Side, std::uint32_t Input>
PSPRECOMP_QUADS_INLINE void tfm(float *f) noexcept {
    static_assert(Side >= 3u && Side <= 4u);
    const Terms m = terms<M, Side>(f);
    if (psp_maths::on()) {
        Quad v = load<V, Read>(f), d;
        if constexpr (Input < Side) v = vsetq_lane_f32(1.0f, v, Side - 1u);
        psp_maths::products<Side>(m.q, &v, &d, 1u);
        store<D, Side>(f, d);
        return;
    }
    if constexpr (Input >= Side) {
        store<D, Side>(f, sum<Side>(m, load<V, Read>(f)));
    } else {
        static_assert(Input == Side - 1u && Read >= Input);
        const Quad v = load<V, Read>(f);
        Quad r = vaddq_f32(vdupq_n_f32(0.0f), times_lane<0>(m.q[0], v));
        r = vaddq_f32(r, times_lane<1>(m.q[1], v));
        if constexpr (Side == 4u) r = vaddq_f32(r, times_lane<2>(m.q[2], v));
        store<D, Side>(f, vaddq_f32(r, m.q[Side - 1u]));   // times 1
    }
}

// Sums, differences and products by lane, and a vector times a scalar register.
template <std::uint32_t D, std::uint32_t S, std::uint32_t T, std::uint32_t N>
PSPRECOMP_QUADS_INLINE void add(float *f) noexcept { store<D, N>(f, vaddq_f32(load<S, N>(f), load<T, N>(f))); }
template <std::uint32_t D, std::uint32_t S, std::uint32_t T, std::uint32_t N>
PSPRECOMP_QUADS_INLINE void sub(float *f) noexcept { store<D, N>(f, vsubq_f32(load<S, N>(f), load<T, N>(f))); }
template <std::uint32_t D, std::uint32_t S, std::uint32_t T, std::uint32_t N>
PSPRECOMP_QUADS_INLINE void mul(float *f) noexcept { store<D, N>(f, vmulq_f32(load<S, N>(f), load<T, N>(f))); }
template <std::uint32_t D, std::uint32_t S, std::uint32_t T, std::uint32_t N>
PSPRECOMP_QUADS_INLINE void scl(float *f) noexcept {
    store<D, N>(f, vmulq_f32(load<S, N>(f), vld1q_dup_f32(f + lane_at(T & 0x7Fu, 1u, 0u))));
}

// VSAT0: 0 for what is not above 0, 1 for what is above 1, a NaN as it is.
PSPRECOMP_QUADS_INLINE Quad saturate(Quad s) noexcept {
    const Quad zero = vdupq_n_f32(0.0f), one = vdupq_n_f32(1.0f);
    return vbslq_f32(vcleq_f32(s, zero), zero, vbslq_f32(vcgtq_f32(s, one), one, s));
}

// VMAX / VMIN: t where the two are equal; with a NaN, the larger or smaller by sign and magnitude (as
// AllegrexContext::vfpu_minmax_bits).
template <bool Maximum>
PSPRECOMP_QUADS_INLINE Quad minmax(Quad s, Quad t) noexcept {
    const auto order = [](Quad q) {   // as whole numbers that sort like the floats
        const int32x4_t v = vreinterpretq_s32_f32(q);
        return veorq_s32(v, vreinterpretq_s32_u32(vshrq_n_u32(vreinterpretq_u32_s32(vshrq_n_s32(v, 31)), 1)));
    };
    const uint32x4_t numbers = vandq_u32(vceqq_f32(s, s), vceqq_f32(t, t));
    const uint32x4_t plain = Maximum ? vcgtq_f32(s, t) : vcltq_f32(s, t);
    const uint32x4_t whole = Maximum ? vcgtq_s32(order(s), order(t)) : vcltq_s32(order(s), order(t));
    return vbslq_f32(vbslq_u32(numbers, plain, whole), s, t);
}

// The matrix times a scalar register (VMSCL).
template <std::uint32_t D, std::uint32_t S, std::uint32_t T, std::uint32_t Side>
PSPRECOMP_QUADS_INLINE void mscl(float *f) noexcept {
    const Quad t = vld1q_dup_f32(f + lane_at(T & 0x7Fu, 1u, 0u));
    const Quad a = vmulq_f32(Along<S, Side, 0u>::load(f), t), b = vmulq_f32(Along<S, Side, 1u>::load(f), t);
    Quad c = a, d = a;
    if constexpr (Side >= 3u) c = vmulq_f32(Along<S, Side, 2u>::load(f), t);
    if constexpr (Side >= 4u) d = vmulq_f32(Along<S, Side, 3u>::load(f), t);
    Along<D, Side, 0u>::store(f, a);
    Along<D, Side, 1u>::store(f, b);
    if constexpr (Side >= 3u) Along<D, Side, 2u>::store(f, c);
    if constexpr (Side >= 4u) Along<D, Side, 3u>::store(f, d);
}
// The matrix copied (VMMOV).
template <std::uint32_t D, std::uint32_t S, std::uint32_t Side>
PSPRECOMP_QUADS_INLINE void mmov(float *f) noexcept {
    const Quad a = Along<S, Side, 0u>::load(f), b = Along<S, Side, 1u>::load(f);
    Quad c = a, d = a;
    if constexpr (Side >= 3u) c = Along<S, Side, 2u>::load(f);
    if constexpr (Side >= 4u) d = Along<S, Side, 3u>::load(f);
    Along<D, Side, 0u>::store(f, a);
    Along<D, Side, 1u>::store(f, b);
    if constexpr (Side >= 3u) Along<D, Side, 2u>::store(f, c);
    if constexpr (Side >= 4u) Along<D, Side, 3u>::store(f, d);
}

// All lanes 0 but lane One (4: none) = 1.
template <std::uint32_t One>
PSPRECOMP_QUADS_INLINE Quad unit() noexcept {
    const float32x2_t zero = vdup_n_f32(0.0f);
    if constexpr (One == 0u) return vcombine_f32(vset_lane_f32(1.0f, zero, 0), zero);
    else if constexpr (One == 1u) return vcombine_f32(vset_lane_f32(1.0f, zero, 1), zero);
    else if constexpr (One == 2u) return vcombine_f32(zero, vset_lane_f32(1.0f, zero, 0));
    else if constexpr (One == 3u) return vcombine_f32(zero, vset_lane_f32(1.0f, zero, 1));
    else return vdupq_n_f32(0.0f);
}
// VMIDT (Operation 3), VMZERO (6), VMONE (7).
template <std::uint32_t D, std::uint32_t Side, std::uint32_t Operation>
PSPRECOMP_QUADS_INLINE void minit(float *f) noexcept {
    const auto row = [](auto j) {
        if constexpr (Operation == 7u) return vdupq_n_f32(1.0f);
        else return unit<Operation == 3u ? decltype(j)::value : 4u>();
    };
    Along<D, Side, 0u>::store(f, row(std::integral_constant<std::uint32_t, 0u>{}));
    Along<D, Side, 1u>::store(f, row(std::integral_constant<std::uint32_t, 1u>{}));
    if constexpr (Side >= 3u) Along<D, Side, 2u>::store(f, row(std::integral_constant<std::uint32_t, 2u>{}));
    if constexpr (Side >= 4u) Along<D, Side, 3u>::store(f, row(std::integral_constant<std::uint32_t, 3u>{}));
}

} // namespace psprecomp::vfpu_quads

#endif
