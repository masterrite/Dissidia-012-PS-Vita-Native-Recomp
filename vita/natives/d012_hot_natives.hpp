// Hand-written forms of two of the game's hottest functions (main executable,
// ULUS10566), called from the top of their generated units
// (tools/inline_leaves.py puts the call there) when entered at their start.
//
// Each does exactly what its recompiled original does, to the bit: the same
// float operations in the same order (so the same rounding), and at the end
// every register the original leaves written (VFPU registers, the compare
// flags, the caller-saved integer registers, $f0) holds the same value. What
// is gained is everything in between: the values stay in host registers
// instead of going through the context after every guest instruction.
//
// Checked against the generated code on this machine over millions of random
// faces, rays and points (hits, misses, degenerate faces, NaN and infinity):
// /tmp/hw/cmp.cpp in the session that wrote them; HANDOFF.md says how.
//
// A function here returns false, having changed nothing, when it does not
// apply (a VFPU prefix set on entry, which the game does not do): the
// generated code then runs as before.
#pragma once

#include "psprecomp/corpus_abi.hpp"

#include <atomic>
#include <bit>
#include <cstdint>

namespace d012 {

// The hand-written functions on or off (Engine settings, "Hand-written
// functions": the reviewer's comparison, off and on in one session). Off, each
// declines and the generated code runs as it is. Defined in
// port-src/port/host/d012_camera.cpp; the call counters below ignore it.
// (A weak default here, for the difftest and the tests; the port's wins.)
[[gnu::weak]] std::atomic<bool> g_natives_on{false};   // (off by default since test 209)

namespace hot {

using psprecomp::AllegrexContext;
using psprecomp::AotFastView;

struct V3 {
    float x, y, z;
};

[[gnu::always_inline]] inline V3 sub(const V3 &s, const V3 &t) noexcept { return {s.x - t.x, s.y - t.y, s.z - t.z}; }
[[gnu::always_inline]] inline float flip(float value) noexcept {
    return std::bit_cast<float>(std::bit_cast<std::uint32_t>(value) ^ 0x80000000u);
}
// VDOT.T: a four-lane sum whose last lane is zero times zero.
[[gnu::always_inline]] inline float dot(const V3 &s, const V3 &t) noexcept {
    return s.x * t.x + s.y * t.y + s.z * t.z + 0.0f * 0.0f;
}
// VCRSP.T (AllegrexContext::execute_vfpu_cross_quat, three lanes): the last
// lane is a four-lane dot product of S with [T.y, -T.x, T.w, T.z], the fourth
// lanes being zero.
[[gnu::always_inline]] inline V3 cross(const V3 &s, const V3 &t) noexcept {
    const float zero = 0.0f;
    return {s.y * t.z - s.z * t.y, s.z * t.x - s.x * t.z, s.x * t.y + s.y * flip(t.x) + s.z * zero + zero * t.z};
}
template <std::uint32_t Register>
[[gnu::always_inline]] inline V3 column(const AllegrexContext &ctx) noexcept {
    return {ctx.vfpu[AllegrexContext::vfpu_vector_lane_index(Register, 3u, 0u)],
            ctx.vfpu[AllegrexContext::vfpu_vector_lane_index(Register, 3u, 1u)],
            ctx.vfpu[AllegrexContext::vfpu_vector_lane_index(Register, 3u, 2u)]};
}
template <std::uint32_t Register>
[[gnu::always_inline]] inline void set_column(AllegrexContext &ctx, const V3 &v) noexcept {
    ctx.vfpu[AllegrexContext::vfpu_vector_lane_index(Register, 3u, 0u)] = v.x;
    ctx.vfpu[AllegrexContext::vfpu_vector_lane_index(Register, 3u, 1u)] = v.y;
    ctx.vfpu[AllegrexContext::vfpu_vector_lane_index(Register, 3u, 2u)] = v.z;
}
template <std::uint32_t Register>
[[gnu::always_inline]] inline float &scalar(AllegrexContext &ctx) noexcept {
    return ctx.vfpu[AllegrexContext::vfpu_scalar_index(Register)];
}
[[gnu::always_inline]] inline V3 vertex(AotFastView &memory, std::uint32_t address) noexcept {
    return {std::bit_cast<float>(memory.aot_load32(address)), std::bit_cast<float>(memory.aot_load32(address + 4u)),
            std::bit_cast<float>(memory.aot_load32(address + 8u))};
}
// A one-lane VCMP's result in the compare flags (lane 0, any, all).
[[gnu::always_inline]] inline void set_compare(AllegrexContext &ctx, bool result) noexcept {
    ctx.vfpu_ctrl[3] = (ctx.vfpu_ctrl[3] & ~0x31u) | (result ? 0x31u : 0u);
}

} // namespace hot

// 0x0889DC30: where a ray meets a face of a collision mesh (a triangle, or a
// quad as two triangles), as the distance along the ray, or FLT_MAX.
//   a0: the face (its four vertex numbers at +8, 0xFFFF for no fourth)
//   a1: the vertices, 16 bytes each;  a2: non-zero to take back faces too
//   C410: the ray's start;  C420: its direction
[[gnu::always_inline]] inline bool native_0889DC30(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    if (!g_natives_on.load(std::memory_order_relaxed)) return false;
    using namespace hot;
    if (!ctx.vfpu_prefixes_default()) return false;
    const std::uint32_t face = ctx.gpr[4], vertices = ctx.gpr[5], both_sides = ctx.gpr[6];
    const std::uint32_t g9 = memory.aot_load32(face + 8u), g10 = memory.aot_load32(face + 12u);
    const float epsilon = std::bit_cast<float>(0x3727C5ACu);  // 1e-5
    const std::uint32_t g11 = ((g9 & 0xFFFFu) << 4u) + vertices, g12 = ((g9 >> 16u) << 4u) + vertices,
                        g13 = ((g10 & 0xFFFFu) << 4u) + vertices;
    std::uint32_t g14 = g10 >> 16u;
    const V3 a = vertex(memory, g11);
    V3 b = vertex(memory, g12), c = vertex(memory, g13);
    const V3 start = column<17u>(ctx), direction = column<18u>(ctx);
    // What only some paths write keeps what it held.
    V3 to_start = column<7u>(ctx), q = column<8u>(ctx);
    float u = scalar<98u>(ctx), v = scalar<99u>(ctx), sum = scalar<102u>(ctx), distance = scalar<97u>(ctx);
    V3 edge1, edge2, p;
    float determinant;
    bool compare;
    std::uint32_t g8;
    for (;;) {
        edge2 = sub(c, a);
        edge1 = sub(b, a);
        p = cross(direction, edge2);
        determinant = dot(edge1, p);
        compare = determinant > epsilon;
        bool inside = false;
        if (compare) {
            to_start = sub(start, a);
            u = dot(to_start, p);
            compare = u < 0.0f;
            if (!compare) {
                compare = u > determinant;
                if (!compare) {
                    q = cross(to_start, edge1);
                    v = dot(direction, q);
                    compare = v < 0.0f;
                    if (!compare) {
                        sum = u + v;
                        compare = sum > determinant;
                        inside = !compare;
                    }
                }
            }
        } else if (both_sides != 0u) {
            compare = determinant < flip(epsilon);
            if (compare) {
                to_start = sub(start, a);
                u = dot(to_start, p);
                compare = u > 0.0f;
                if (!compare) {
                    compare = u < determinant;
                    if (!compare) {
                        q = cross(to_start, edge1);
                        v = dot(direction, q);
                        compare = v > 0.0f;
                        if (!compare) {
                            sum = u + v;
                            compare = sum < determinant;
                            inside = !compare;
                        }
                    }
                }
            }
        }
        if (inside) {
            sum = dot(edge2, q);
            distance = sum / determinant;
            compare = distance < 0.0f;
            if (!compare) {
                g8 = std::bit_cast<std::uint32_t>(distance);
                break;
            }
        }
        if (g14 == 0xFFFFu) {
            g8 = 0x7F7FFFFFu;
            break;
        }
        // The quad's other half: A, C and the fourth vertex.
        b = c;
        c = vertex(memory, (g14 << 4u) + vertices);
        g14 = 0xFFFFu;
    }
    set_column<0u>(ctx, a);
    set_column<1u>(ctx, b);
    set_column<2u>(ctx, c);
    set_column<4u>(ctx, edge1);
    set_column<5u>(ctx, edge2);
    set_column<6u>(ctx, p);
    set_column<7u>(ctx, to_start);
    set_column<8u>(ctx, q);
    scalar<96u>(ctx) = determinant;
    scalar<97u>(ctx) = distance;
    scalar<98u>(ctx) = u;
    scalar<99u>(ctx) = v;
    scalar<100u>(ctx) = epsilon;
    scalar<101u>(ctx) = 0.0f;
    scalar<102u>(ctx) = sum;
    set_compare(ctx, compare);
    ctx.gpr[8] = g8;
    ctx.gpr[9] = g9;
    ctx.gpr[10] = g10;
    ctx.gpr[11] = g11;
    ctx.gpr[12] = g12;
    ctx.gpr[13] = g13;
    ctx.gpr[14] = g14;
    ctx.gpr[24] = 0xFFFFu;
    ctx.fpr[0] = std::bit_cast<float>(g8);
    ctx.pc = ctx.gpr[31];
    return true;
}

// 0x08867FEC: the angle between two vectors (a0, a1: their xyz, 16 bytes
// each), in radians, in $f0: 0 for the same direction (a dot product of 1 or
// more, or NaN), pi for opposite (-1 or less), else the arc cosine of the dot
// product of the two normalized vectors, as the VFPU computes it (0x089A4520:
// vasin in quarter turns, through sqrt(1 - x^2) when |x| >= 1/sqrt(2)).
// Everything as the original does it, in its order: each vector normalized
// (a zero vector stays zero; lanes clamped to [-1, 1]) and written into the
// frame (sp-48, sp-32), the dot product and the result passed through sp-64,
// the saved registers stored and loaded back; the VFPU's matrix 0 kept in
// locals and written back once.
[[gnu::always_inline]] inline bool native_08867FEC(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    if (!g_natives_on.load(std::memory_order_relaxed)) return false;
    using namespace hot;
    using C = psprecomp::AllegrexContext;
    if (!ctx.vfpu_prefixes_default()) return false;
    constexpr auto el = [](std::uint32_t reg, std::uint32_t length, std::uint32_t lane) constexpr {
        return C::vfpu_vector_lane_index(reg, length, lane);
    };
    static_assert(el(0u, 4u, 3u) < 16u && el(96u, 1u, 0u) < 16u && el(64u, 1u, 0u) < 16u && el(33u, 1u, 0u) < 16u);
    float m[16];
    for (std::uint32_t i = 0; i < 16u; ++i) m[i] = ctx.vfpu[i];
    std::uint32_t cc = ctx.vfpu_ctrl[3];
    const auto compare = [&](bool result) { cc = (cc & ~0x31u) | (result ? 0x31u : 0u); };
    const auto vocp = [](float s) {
        const float negated = flip(s);
        return std::isnan(negated) ? std::fabs(negated) : 1.0f + negated;
    };
    const std::uint32_t sp = ctx.gpr[29];
    const std::uint32_t sp1 = sp - 48u, sp2 = sp1 - 16u;
    memory.aot_store32(sp1 + 32u, ctx.gpr[16]);
    memory.aot_store32(sp1 + 36u, ctx.gpr[17]);
    memory.aot_store32(sp1 + 40u, ctx.gpr[31]);
    const std::uint32_t first = ctx.gpr[4], second = ctx.gpr[5];
    // (0x089A..: C000 = *from; S010 = 1/|C000.xyz| or 0; C000.xyz scaled, clamped; *to = C000)
    const auto normalize = [&](std::uint32_t from, std::uint32_t to) {
        for (std::uint32_t lane = 0; lane < 4u; ++lane)
            m[el(0u, 4u, lane)] = std::bit_cast<float>(memory.aot_load32(from + 4u * lane));
        const float x = m[el(0u, 3u, 0u)], y = m[el(0u, 3u, 1u)], z = m[el(0u, 3u, 2u)];
        m[el(1u, 1u, 0u)] = x * x + y * y + z * z + 0.0f * 0.0f;  // vdot.t (its fourth lane zero)
        m[el(33u, 1u, 0u)] = 0.0f;
        const bool zero = m[el(1u, 1u, 0u)] == 0.0f;  // vcmp.s EZ
        compare(zero);
        m[el(1u, 1u, 0u)] = 1.0f / std::sqrt(m[el(1u, 1u, 0u)]);  // vrsq
        if (zero) m[el(1u, 1u, 0u)] = m[el(33u, 1u, 0u)];         // vcmovt
        const float scale = m[el(1u, 1u, 0u)];
        const float sx = m[el(0u, 3u, 0u)] * scale, sy = m[el(0u, 3u, 1u)] * scale, sz = m[el(0u, 3u, 2u)] * scale;
        m[el(0u, 3u, 0u)] = psprecomp::vfpu_saturate_m1_1(sx);  // vscl.t with [-1:1] (0x83F)
        m[el(0u, 3u, 1u)] = psprecomp::vfpu_saturate_m1_1(sy);
        m[el(0u, 3u, 2u)] = psprecomp::vfpu_saturate_m1_1(sz);
        for (std::uint32_t lane = 0; lane < 4u; ++lane)
            memory.aot_store32(to + 4u * lane, std::bit_cast<std::uint32_t>(m[el(0u, 4u, lane)]));
    };
    normalize(first, sp1);  // (a0 first, into sp-48)
    normalize(second, sp1 + 16u);
    // C010 = *(sp-48), C020 = *(sp-32); S000 = their dot product, through sp-64
    for (std::uint32_t lane = 0; lane < 4u; ++lane) {
        m[el(1u, 4u, lane)] = std::bit_cast<float>(memory.aot_load32(sp1 + 4u * lane));
        m[el(2u, 4u, lane)] = std::bit_cast<float>(memory.aot_load32(sp1 + 16u + 4u * lane));
    }
    m[el(0u, 1u, 0u)] = m[el(1u, 3u, 0u)] * m[el(2u, 3u, 0u)] + m[el(1u, 3u, 1u)] * m[el(2u, 3u, 1u)] +
                        m[el(1u, 3u, 2u)] * m[el(2u, 3u, 2u)] + 0.0f * 0.0f;
    memory.aot_store32(sp2, std::bit_cast<std::uint32_t>(m[el(0u, 1u, 0u)]));
    const float dot = std::bit_cast<float>(memory.aot_load32(sp2));
    float f0, f13;
    std::uint32_t g4;
    bool condition;
    if (!(dot < 1.0f)) {
        g4 = 0x3F800000u;
        f13 = 1.0f;
        condition = false;
        f0 = std::bit_cast<float>(0u);
    } else {
        g4 = 0xBF800000u;
        f13 = -1.0f;
        condition = dot <= f13;
        if (condition) {
            g4 = 0x089D0000u;
            f0 = std::bit_cast<float>(memory.aot_load32(g4 - 27544u));  // pi
        } else {
            memory.aot_store32(sp2 + 4u, std::bit_cast<std::uint32_t>(dot));
            float &s0 = m[el(0u, 1u, 0u)];
            s0 = std::bit_cast<float>(memory.aot_load32(sp2 + 4u));
            m[el(32u, 1u, 0u)] = std::bit_cast<float>(0x3F3504F3u);  // 1/sqrt(2)
            m[el(64u, 1u, 0u)] = std::bit_cast<float>(0x3FC90FDBu);  // pi/2
            const bool small = std::fabs(s0) < m[el(32u, 1u, 0u)];   // vcmp.s LT, |S000| (S prefix)
            compare(small);
            m[el(96u, 1u, 0u)] = s0 * s0;
            {
                const float v = s0;
                m[el(32u, 1u, 0u)] = v > 0.0f ? 1.0f : (v < 0.0f ? -1.0f : 0.0f);  // vsgn
            }
            if (small) {
                s0 = std::asin(s0) * 0.63661977236758134308f;
            } else {
                float &s96 = m[el(96u, 1u, 0u)];
                s96 = psprecomp::vfpu_saturate_0_1(vocp(s96));  // vocp with [0:1] (0xE01)
                s96 = std::fabs(std::sqrt(s96));
                s96 = std::asin(s96) * 0.63661977236758134308f;
                s0 = vocp(s96);
                s0 = s0 * m[el(32u, 1u, 0u)];
            }
            s0 = vocp(s0);
            s0 = s0 * m[el(64u, 1u, 0u)];
            memory.aot_store32(sp2, std::bit_cast<std::uint32_t>(s0));
            f0 = std::bit_cast<float>(memory.aot_load32(sp2));
        }
    }
    for (std::uint32_t i = 0; i < 16u; ++i) ctx.vfpu[i] = m[i];
    ctx.vfpu_ctrl[3] = cc;
    ctx.set_fpu_condition(condition);
    ctx.gpr[2] = sp1 + 16u;
    ctx.gpr[4] = g4;
    ctx.gpr[5] = sp1 + 16u;
    ctx.gpr[16] = memory.aot_load32(sp1 + 32u);
    ctx.gpr[17] = memory.aot_load32(sp1 + 36u);
    ctx.gpr[31] = memory.aot_load32(sp1 + 40u);
    ctx.fpr[0] = f0;
    ctx.fpr[12] = dot;
    ctx.fpr[13] = f13;
    ctx.pc = ctx.gpr[31];
    return true;
}

inline bool native_0889DDBC(psprecomp::AllegrexContext &, psprecomp::AotFastView &) { return false; }

// The reviewer's step 3 (test 191): how often a frame the two functions that
// lead every map and battle profile run ([calls] line), to see whether their
// cost follows the number of characters. Count and go on: false lets the
// generated code run as it is.
[[gnu::always_inline]] inline bool count_089B1994(psprecomp::AllegrexContext &, psprecomp::AotFastView &) {
    psprecomp::count_call(0u, 0x089B1994u);
    return false;
}
[[gnu::always_inline]] inline bool count_089B2DE8(psprecomp::AllegrexContext &, psprecomp::AotFastView &) {
    psprecomp::count_call(1u, 0x089B2DE8u);
    return false;
}

} // namespace d012

// The hand-written 0x089B1994 (the reviewer's step 3): for the generated code (host addressing; the
// natives' own test program compiles without it).
#if defined(PSPRECOMP_AOT_RAM_MASK)
#include "d012_native_089B1994.hpp"
#include "d012_native_collision.hpp"
#include "d012_native_model.hpp"
#endif
// (any addressing: the generated 0x089B2DE8 calls it -- apply_hot_natives.py)
#include "d012_matrix_bypass.hpp"
#include "d012_native_swing.hpp"
namespace d012 {
// 0x0880EA20 (swing bones): the whole subtree by hand where covered (d012_native_swing.hpp; tests 286-295).
inline bool native_0880EA20(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    return native_0880EA20_whole(ctx, memory);
}
} // namespace d012
