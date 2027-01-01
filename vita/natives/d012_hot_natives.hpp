// Hand-written versions of hot game functions, and the include point for the rest of them.
//
// apply_hot_natives.py hooks each one in at the top of its generated function. Each produces exactly what
// the recompiled original does, bit for bit: same float operations in the same order, and every register
// the original writes (VFPU registers, compare flags, caller-saved integer registers, $f0) ends up with the
// same value. The gain is everything in between, where values stay in host registers instead of going
// through the context after every instruction.
//
// A function returns false without changing anything when it doesn't apply (for example a VFPU prefix set
// on entry, which the game never does), and the generated code runs instead.
#pragma once
#include "d012_natives_switch.hpp"

#include "psprecomp/corpus_abi.hpp"

#include <atomic>
#include <bit>
#include <cstdint>

namespace d012 {

#if defined(D012_NATIVES_SWITCH)
[[gnu::weak]] std::atomic<bool> g_natives_on{false};   // (d012_natives_switch.hpp; the tests')
#endif

namespace hot {

using psprecomp::AllegrexContext;
using psprecomp::AotFastView;

struct V3 {
    float x, y, z;
};
static_assert(sizeof(V3) == 12u);   // handed to psp_maths.hpp as three floats

[[gnu::always_inline]] inline V3 sub(const V3 &s, const V3 &t) noexcept { return {s.x - t.x, s.y - t.y, s.z - t.z}; }
[[gnu::always_inline]] inline float flip(float value) noexcept {
    return std::bit_cast<float>(std::bit_cast<std::uint32_t>(value) ^ 0x80000000u);
}
// VDOT.T: a four-lane sum whose last lane is zero times zero.
[[gnu::always_inline]] inline float dot(const V3 &s, const V3 &t) noexcept {
    if (psprecomp::psp_maths::on()) return psprecomp::psp_maths::dot<3u>(&s.x, &t.x);
    return s.x * t.x + s.y * t.y + s.z * t.z + 0.0f * 0.0f;
}
// VCRSP.T (AllegrexContext::execute_vfpu_cross_quat, three lanes): the last
// lane is a four-lane dot product of S with [T.y, -T.x, T.w, T.z], the fourth
// lanes being zero.
[[gnu::always_inline]] inline V3 cross(const V3 &s, const V3 &t) noexcept {
    if (psprecomp::psp_maths::on()) {
        V3 r;
        psprecomp::psp_maths::cross(&r.x, &s.x, &t.x);
        return r;
    }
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

// 0x0889DC30: where a ray hits a collision mesh face (a triangle, or a quad as two triangles). Returns the
// distance along the ray, or FLT_MAX for a miss.
//   a0: the face (four vertex numbers at +8, 0xFFFF when there's no fourth)
//   a1: the vertices, 16 bytes each;  a2: non-zero to also hit back faces
//   C410: ray start;  C420: ray direction
[[gnu::always_inline]] inline bool native_0889DC30(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    if (!natives_on()) return false;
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
    // Values only some paths write keep their old contents otherwise.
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
        // Second half of a quad: A, C and the fourth vertex.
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

// 0x08867FEC: the angle in radians between two vectors (a0, a1 point at xyz, 16 bytes each), returned in
// $f0. 0 when the dot product is 1 or more (or NaN), pi when it's -1 or less, otherwise the arc cosine of
// the normalized vectors' dot product as the VFPU computes it (0x089A4520: vasin in quarter turns, via
// sqrt(1 - x^2) when |x| >= 1/sqrt(2)).
// The stack traffic is kept as the original has it: both normalized vectors go to sp-48 and sp-32, the dot
// product and result pass through sp-64, and saved registers are stored and reloaded. VFPU matrix 0 lives
// in locals and is written back once.
[[gnu::always_inline]] inline bool native_08867FEC(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    if (!natives_on()) return false;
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
    // C000 = *from; S010 = 1/|C000.xyz|, or 0 for a zero vector; C000.xyz scaled and clamped; *to = C000
    const auto normalize = [&](std::uint32_t from, std::uint32_t to) {
        for (std::uint32_t lane = 0; lane < 4u; ++lane)
            m[el(0u, 4u, lane)] = std::bit_cast<float>(memory.aot_load32(from + 4u * lane));
        const float x = m[el(0u, 3u, 0u)], y = m[el(0u, 3u, 1u)], z = m[el(0u, 3u, 2u)];
        m[el(1u, 1u, 0u)] = dot({x, y, z}, {x, y, z});  // vdot.t
        m[el(33u, 1u, 0u)] = 0.0f;
        const bool zero = m[el(1u, 1u, 0u)] == 0.0f;  // vcmp.s EZ
        compare(zero);
        m[el(1u, 1u, 0u)] = psprecomp::psp_maths::vrsq(m[el(1u, 1u, 0u)]);  // vrsq
        if (zero) m[el(1u, 1u, 0u)] = m[el(33u, 1u, 0u)];         // vcmovt
        const float scale = m[el(1u, 1u, 0u)];
        const float sx = m[el(0u, 3u, 0u)] * scale, sy = m[el(0u, 3u, 1u)] * scale, sz = m[el(0u, 3u, 2u)] * scale;
        m[el(0u, 3u, 0u)] = psprecomp::vfpu_saturate_m1_1(sx);  // vscl.t clamped to [-1, 1]
        m[el(0u, 3u, 1u)] = psprecomp::vfpu_saturate_m1_1(sy);
        m[el(0u, 3u, 2u)] = psprecomp::vfpu_saturate_m1_1(sz);
        for (std::uint32_t lane = 0; lane < 4u; ++lane)
            memory.aot_store32(to + 4u * lane, std::bit_cast<std::uint32_t>(m[el(0u, 4u, lane)]));
    };
    normalize(first, sp1);  // a0 first, into sp-48
    normalize(second, sp1 + 16u);
    // C010 = *(sp-48), C020 = *(sp-32), S000 = their dot product, passed through sp-64
    for (std::uint32_t lane = 0; lane < 4u; ++lane) {
        m[el(1u, 4u, lane)] = std::bit_cast<float>(memory.aot_load32(sp1 + 4u * lane));
        m[el(2u, 4u, lane)] = std::bit_cast<float>(memory.aot_load32(sp1 + 16u + 4u * lane));
    }
    m[el(0u, 1u, 0u)] = hot::dot({m[el(1u, 3u, 0u)], m[el(1u, 3u, 1u)], m[el(1u, 3u, 2u)]},
                                 {m[el(2u, 3u, 0u)], m[el(2u, 3u, 1u)], m[el(2u, 3u, 2u)]});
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
            const bool small = std::fabs(s0) < m[el(32u, 1u, 0u)];   // vcmp.s LT on |S000|
            compare(small);
            m[el(96u, 1u, 0u)] = s0 * s0;
            {
                const float v = s0;
                m[el(32u, 1u, 0u)] = v > 0.0f ? 1.0f : (v < 0.0f ? -1.0f : 0.0f);  // vsgn
            }
            if (small) {
                s0 = psprecomp::psp_maths::vasin(s0);
            } else {
                float &s96 = m[el(96u, 1u, 0u)];
                s96 = psprecomp::vfpu_saturate_0_1(vocp(s96));  // vocp clamped to [0, 1]
                s96 = psprecomp::psp_maths::vsqrt(s96);
                s96 = psprecomp::psp_maths::vasin(s96);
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

} // namespace d012

// These need the generated code's host addressing, which the natives' own test program doesn't use.
#if defined(PSPRECOMP_AOT_RAM_MASK)
#include "d012_native_088D16F4.hpp"
#include "d012_native_088DBE64.hpp"
#include "d012_native_089B1994.hpp"
#include "d012_native_draw.hpp"
#include "d012_native_collision.hpp"
#include "d012_native_ground.hpp"
#include "d012_native_gu_state.hpp"
#include "d012_native_lookup.hpp"
#include "d012_native_model.hpp"
#include "d012_native_points.hpp"
#include "d012_native_slots.hpp"
#endif
// These work with any addressing.
#include "d012_matrix_bypass.hpp"
#include "d012_native_swing.hpp"
#include "d012_native_tri.hpp"
namespace d012 {
// 0x0880EA20, swing bones: the whole subtree by hand where it's covered (d012_native_swing.hpp).
inline bool native_0880EA20(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    return native_0880EA20_whole(ctx, memory);
}
} // namespace d012
