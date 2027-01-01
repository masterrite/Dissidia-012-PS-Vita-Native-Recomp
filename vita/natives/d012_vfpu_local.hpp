// The VFPU as local variables, for hand-written functions.
//
// The generated code keeps the VFPU's 128 lanes in the shared context and passes vectors between the game's
// helpers through the stack. A rewrite instead keeps the lanes in a local File (loaded at entry, stored at
// return) and the vectors in local arrays. Every operation is the library's own (psprecomp/
// allegrex_context.hpp), lane for lane and in the same order, with the same rounding (including the same
// NEON operations for the 4x4 product on the Vita). So whatever the game leaves in the VFPU, which later code
// may read, comes out exactly as the generated code would leave it.
//
// Only default prefixes are handled. A function using these checks C::vfpu_prefixes_default() on entry, and
// every operation here leaves the prefixes at their defaults, like the library's do.
#pragma once

#include "psprecomp/allegrex_context.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>

namespace d012::vf {

using C = psprecomp::AllegrexContext;

// One file for the whole call, loaded from the context at entry and stored back at return. (A file per
// helper doesn't work: the registers then come out as they were at entry, and capes animated wrong.)
struct File {
    float r[128];
    std::uint32_t cc;  // vfpu_ctrl[3]
    void load(const C &ctx) {
        std::memcpy(static_cast<void *>(r), ctx.vfpu.data(), sizeof r);
        std::memcpy(static_cast<void *>(&cc), &ctx.vfpu_ctrl[3], sizeof cc);
    }
    void store(C &ctx) const {
        std::memcpy(ctx.vfpu.data(), static_cast<const void *>(r), sizeof r);
        std::memcpy(&ctx.vfpu_ctrl[3], static_cast<const void *>(&cc), sizeof cc);
        ctx.vfpu_ctrl[0] = 0xE4u;
        ctx.vfpu_ctrl[1] = 0xE4u;
        ctx.vfpu_ctrl[2] = 0u;
    }
};

using V4 = float[4];

template <std::uint32_t R, std::uint32_t N>
[[gnu::always_inline]] inline void put(File &f, const float *s) {
    [&]<std::size_t... I>(std::index_sequence<I...>) {
        ((f.r[C::vfpu_vector_lane_index(R, N, static_cast<std::uint32_t>(I))] = s[I]), ...);
    }(std::make_index_sequence<N>{});
}
template <std::uint32_t R, std::uint32_t N>
[[gnu::always_inline]] inline void get(const File &f, float *d) {
    [&]<std::size_t... I>(std::index_sequence<I...>) {
        ((d[I] = f.r[C::vfpu_vector_lane_index(R, N, static_cast<std::uint32_t>(I))]), ...);
    }(std::make_index_sequence<N>{});
}
template <std::uint32_t R>
[[gnu::always_inline]] inline auto &s(File &f) {
    return f.r[C::vfpu_vector_lane_index(R & 0x7Fu, 1u, 0u)];
}
template <std::uint32_t R, std::uint32_t Side>
[[gnu::always_inline]] inline void get_matrix(const File &f, float *d) {
    [&]<std::size_t... K>(std::index_sequence<K...>) {
        ((d[(K / Side) * 4u + (K % Side)] =
              f.r[C::vfpu_matrix_index(R, Side, static_cast<std::uint32_t>(K / Side), static_cast<std::uint32_t>(K % Side))]),
         ...);
    }(std::make_index_sequence<Side * Side>{});
}
template <std::uint32_t R, std::uint32_t Side>
[[gnu::always_inline]] inline void put_matrix(File &f, const float *d) {
    [&]<std::size_t... K>(std::index_sequence<K...>) {
        ((f.r[C::vfpu_matrix_index(R, Side, static_cast<std::uint32_t>(K / Side), static_cast<std::uint32_t>(K % Side))] =
              d[(K / Side) * 4u + (K % Side)]),
         ...);
    }(std::make_index_sequence<Side * Side>{});
}

// write_vfpu_vector_with_destination_prefix_ct with a constant D prefix (saturate, then mask).
template <std::uint32_t R, std::uint32_t L, std::uint32_t Prefix>
[[gnu::always_inline]] inline void put_prefixed(File &f, const float *source) {
    if constexpr (Prefix == 0u) {
        put<R, L>(f, source);
    } else {
        float value[4]{source[0], L >= 2u ? source[1] : 0.0f, L >= 3u ? source[2] : 0.0f, L >= 4u ? source[3] : 0.0f};
        for (std::uint32_t i = 0; i < L; ++i) {
            const std::uint32_t saturation = (Prefix >> (i * 2u)) & 3u;
            if (saturation == 1u) value[i] = psprecomp::vfpu_saturate_0_1(value[i]);
            else if (saturation == 3u) value[i] = psprecomp::vfpu_saturate_m1_1(value[i]);
        }
        [&]<std::size_t... I>(std::index_sequence<I...>) {
            (((Prefix & (1u << (8u + I))) == 0u
                  ? void(f.r[C::vfpu_vector_lane_index(R, L, static_cast<std::uint32_t>(I))] = value[I])
                  : void()),
             ...);
        }(std::make_index_sequence<L>{});
    }
}

// VDOT with default prefixes: the products summed in order, lanes past the length count as zero.
template <std::uint32_t D, std::uint32_t S, std::uint32_t T, std::uint32_t L>
[[gnu::always_inline]] inline void vdot(File &f) {
    float a[4]{}, b[4]{};
    get<S, L>(f, a);
    get<T, L>(f, b);
    const float plain[1]{psprecomp::psp_maths::on() ? psprecomp::psp_maths::dot<L>(a, b)
                                                    : a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]};
    put<D, 1u>(f, plain);
}

// VDOT.Q of two quads given as four lane numbers (.at[4]) into v.
template <class Lanes>
[[gnu::always_inline]] inline float quad_dot(const float *v, const Lanes &s, const Lanes &t) {
    const float a[4]{v[s.at[0]], v[s.at[1]], v[s.at[2]], v[s.at[3]]}, b[4]{v[t.at[0]], v[t.at[1]], v[t.at[2]], v[t.at[3]]};
    return psprecomp::psp_maths::vdot_plain<4u>(a, b);
}
// VSCL by a scalar register, with a constant D prefix.
template <std::uint32_t D, std::uint32_t S, std::uint32_t T, std::uint32_t L, std::uint32_t DPrefix = 0u>
[[gnu::always_inline]] inline void vscl(File &f) {
    float p[4]{};
    get<S, L>(f, p);
    const float scale = s<T>(f);
    p[0] *= scale;
    if constexpr (L >= 2u) p[1] *= scale;
    if constexpr (L >= 3u) p[2] *= scale;
    if constexpr (L >= 4u) p[3] *= scale;
    put_prefixed<D, L, DPrefix>(f, p);
}

// VTFM with default prefixes, same as execute_vfpu_vtfm_ct.
template <std::uint32_t D, std::uint32_t M, std::uint32_t V, std::uint32_t ReadLength, std::uint32_t Side,
          std::uint32_t InputLength>
[[gnu::always_inline]] inline void vtfm(File &f) {
    float matrix[16]{}, raw[4]{}, target[4]{}, result[4]{};
    get_matrix<M, Side>(f, matrix);
    get<V, ReadLength>(f, raw);
    for (std::uint32_t i = 0; i < 4u; ++i) target[i] = i < InputLength ? raw[i] : 0.0f;
    if (Side - 1u >= InputLength) target[Side - 1u] = 1.0f;
    for (std::uint32_t row = 0; row + 1u < Side; ++row) {
        result[row] = psprecomp::psp_maths::vdot<Side>(matrix + row * 4u, target);
    }
    result[Side - 1u] = psprecomp::psp_maths::vdot<4u>(matrix + (Side - 1u) * 4u, target);
    put<D, Side>(f, result);
}

// VMMUL, same as execute_vfpu_vmmul_ct (with NEON on the Vita).
template <std::uint32_t D, std::uint32_t S, std::uint32_t T, std::uint32_t Side>
[[gnu::always_inline]] inline void vmmul(File &f) {
#if defined(PSPRECOMP_VFPU_NEON)
    psprecomp::vfpu_quads::mmul<D, S, T, Side>(f.r);
#else
    float s[16]{}, t[16]{}, d[16]{};
    get_matrix<S, Side>(f, s);
    get_matrix<T, Side>(f, t);
    for (std::uint32_t a = 0; a < Side; ++a) {
        for (std::uint32_t b = 0; b < Side; ++b) {
            d[a * 4u + b] = psprecomp::psp_maths::vdot<Side>(s + b * 4u, t + a * 4u);
        }
    }
    put_matrix<D, Side>(f, d);
#endif
}

// VCRSP.T with default prefixes, same as execute_vfpu_cross_quat_ct<D, S, T, 3>.
template <std::uint32_t D, std::uint32_t S, std::uint32_t T>
[[gnu::always_inline]] inline void vcrsp(File &f) {
    float a[4]{}, b[4]{}, r[4]{};
    get<S, 3u>(f, a);
    get<T, 3u>(f, b);
    const auto neg = [](float v) { return std::bit_cast<float>(std::bit_cast<std::uint32_t>(v) ^ 0x80000000u); };
    if (psprecomp::psp_maths::on()) {
        psprecomp::psp_maths::cross(r, a, b);
    } else {
        r[0] = a[1] * b[2] - a[2] * b[1];
        r[1] = a[2] * b[0] - a[0] * b[2];
        r[2] = a[0] * b[1] + a[1] * neg(b[0]) + a[2] * 0.0f + a[3] * b[2];
    }
    put<D, 3u>(f, r);
}

// VCMP with default prefixes, same as execute_vfpu_vcmp_ct.
template <std::uint32_t S, std::uint32_t T, std::uint32_t L, std::uint32_t Condition>
[[gnu::always_inline]] inline void vcmp(File &f) {
    float a[4]{}, b[4]{};
    get<S, L>(f, a);
    get<T, L>(f, b);
    const auto test = [](float sv, float tv) -> bool {
        if constexpr (Condition == 1u) return sv == tv;
        else if constexpr (Condition == 2u) return sv < tv;
        else if constexpr (Condition == 3u) return sv <= tv;
        else if constexpr (Condition == 6u) return sv >= tv;
        else if constexpr (Condition == 7u) return sv > tv;
        else if constexpr (Condition == 8u) return sv == 0.0f;
        else if constexpr (Condition == 9u) return std::isnan(sv);
        else if constexpr (Condition == 11u) return std::isnan(sv) || std::isinf(sv);
        else static_assert(Condition == 1u, "condition not written out here");
    };
    std::uint32_t bits = 0u;
    bool any = false, all = true;
    for (std::uint32_t i = 0; i < L; ++i) {
        const bool r = test(a[i], b[i]);
        bits |= static_cast<std::uint32_t>(r) << i;
        any = any || r;
        all = all && r;
    }
    constexpr std::uint32_t affected = ((1u << L) - 1u) | (1u << 4u) | (1u << 5u);
    const std::uint32_t update = bits | (static_cast<std::uint32_t>(any) << 4u) | (static_cast<std::uint32_t>(all) << 5u);
    f.cc = (f.cc & ~affected) | (update & affected);
}

// VCMOV with default prefixes and a single condition bit, same as execute_vfpu_vcmov_ct.
template <std::uint32_t D, std::uint32_t S, std::uint32_t L, std::uint32_t Index, bool MoveIfFalse>
[[gnu::always_inline]] inline void vcmov(File &f) {
    static_assert(Index < 6u);
    float source[4]{}, destination[4]{};
    get<S, L>(f, source);
    get<D, L>(f, destination);
    if ((((f.cc >> Index) & 1u) != 0u) == !MoveIfFalse)
        for (std::uint32_t i = 0; i < L; ++i) destination[i] = source[i];
    put<D, L>(f, destination);
}

// VOCP on one lane with default prefixes: -s + 1, where a NaN comes out as its positive self.
[[gnu::always_inline]] inline float vocp(float v) {
    const float negated = std::bit_cast<float>(std::bit_cast<std::uint32_t>(v) ^ 0x80000000u);
    return std::isnan(negated) ? std::fabs(negated) : 1.0f + negated;
}

} // namespace d012::vf
