// Two pieces of the wall-contact callback (0x0884CF64) by hand.
//
// - 0x08860230: triangle against triangle. A0-A2 come in a0-a2 and B0-B2 in a3, t0, t1, each a 4-float vector
//   in guest memory. Each triangle's corners are measured against the other's plane (distances under 1e-6
//   snap to the table at 0x09AF84C0). Then both triangles' intervals along the line where the planes meet are
//   worked out (0x0885FE94, folded in here). If they overlap, v0 = 1 and the overlap's two ends go to t2 and
//   t3 (4 floats each); otherwise v0 = 0 and nothing is written.
// - 0x0886871C: the point on segment P (a1) to Q (a2) nearest to X (a3), written to a0 (4 floats).
//
// The vector helpers they call (0x089A38E0, 0x089A38A8, 0x089A3B30, 0x089A3B10, 0x089A3AF0, 0x089A3C18,
// 0x089A3F40, 0x089A4030, 0x089A4500, 0x089A39B4, 0x089A3A44, 0x089A3B50, 0x089A3868) use the library's own
// VFPU operations on a local register file (d012_vfpu_local.hpp), in the same order, so every float matches
// the generated code. FPU mul.s goes through psprecomp_mul_s.
//
// What a caller can see is left exactly as the generated code leaves it: v0, the outputs, and the VFPU
// registers and condition register (one register file for the whole call, loaded at entry and stored at
// return, since later game code can read leftovers there). Caller-saved general registers, f0-f19 and the
// stack below the caller's sp aren't reproduced; callee-saved registers are untouched.
#pragma once
#include "d012_natives_switch.hpp"

#include "d012_vfpu_local.hpp"
#include "psprecomp/allegrex_context.hpp"
#include "psprecomp/corpus_abi.hpp"

#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>


namespace d012 {


namespace tri {

using psprecomp::AllegrexContext;
using psprecomp::AotFastView;
using V4 = std::array<float, 4>;

struct Mem {
    std::uint8_t *ram;
    [[nodiscard]] std::uint32_t u32(std::uint32_t at) const noexcept {
        return psprecomp::aot_at_load32(psprecomp::aot_host(ram, at), 0);
    }
    [[nodiscard]] V4 v4(std::uint32_t at) const noexcept {
        return {std::bit_cast<float>(u32(at)), std::bit_cast<float>(u32(at + 4u)), std::bit_cast<float>(u32(at + 8u)),
                std::bit_cast<float>(u32(at + 12u))};
    }
    void put(std::uint32_t at, const V4 &v) const noexcept {
        for (std::uint32_t i = 0; i < 4u; ++i)
            psprecomp::aot_at_store32(psprecomp::aot_host(ram, at + 4u * i), 0, std::bit_cast<std::uint32_t>(v[i]));
    }
};

// ---- Vector helpers. Each works on the call's one register file and leaves its registers the way the
// game's helper does. ----
using vf::File;
[[gnu::always_inline]] inline V4 lanes(const File &f) {   // vector 0, where every helper leaves its result
    V4 r;
    vf::get<0u, 4u>(f, r.data());
    return r;
}
// 0x089A38E0 / 0x089A38A8: s - t and s + t (C010, C020; result in C000).
[[gnu::always_inline]] inline V4 sub4(File &f, const V4 &s, const V4 &t) {
    vf::put<1u, 4u>(f, s.data());
    vf::put<2u, 4u>(f, t.data());
    const V4 d{s[0] - t[0], s[1] - t[1], s[2] - t[2], s[3] - t[3]};
    vf::put<0u, 4u>(f, d.data());
    return d;
}
[[gnu::always_inline]] inline V4 add4(File &f, const V4 &s, const V4 &t) {
    vf::put<1u, 4u>(f, s.data());
    vf::put<2u, 4u>(f, t.data());
    const V4 d{s[0] + t[0], s[1] + t[1], s[2] + t[2], s[3] + t[3]};
    vf::put<0u, 4u>(f, d.data());
    return d;
}
// 0x089A3B30: cross product (VCRSP.T into C000, fourth lane zeroed first).
[[gnu::always_inline]] inline V4 cross(File &f, const V4 &a, const V4 &b) {
    vf::put<1u, 4u>(f, a.data());
    vf::put<2u, 4u>(f, b.data());
    vf::s<96u>(f) = 0.0f;
    vf::vcrsp<0u, 1u, 2u>(f);
    return lanes(f);
}
// 0x089A3B10 / 0x089A3AF0: VDOT.T / VDOT.Q into S000.
template <std::uint32_t L>
[[gnu::always_inline]] inline float dot(File &f, const V4 &a, const V4 &b) {
    vf::put<1u, 4u>(f, a.data());
    vf::put<2u, 4u>(f, b.data());
    vf::vdot<0u, 1u, 2u, L>(f);
    return vf::s<0u>(f);
}
// 0x089A3C18: |a - b| over three lanes. VSUB.T, VDOT.T into S001, then the absolute value of the square root.
[[gnu::always_inline]] inline float distance(File &f, const V4 &a, const V4 &b) {
    vf::put<0u, 4u>(f, a.data());
    vf::put<1u, 4u>(f, b.data());
    const float d[3]{a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    vf::put<0u, 3u>(f, d);
    vf::vdot<1u, 0u, 0u, 3u>(f);
    vf::s<1u>(f) = psprecomp::psp_maths::vsqrt(vf::s<1u>(f));
    return vf::s<1u>(f);
}
// 0x089A3F40: 4x4 matrix (four vectors in C100-C130, read the way VTFM.Q reads them) times v (C200), into C000.
[[gnu::always_inline]] inline V4 transform(File &f, const std::array<V4, 4> &m, const V4 &v) {
    vf::put<4u, 4u>(f, m[0].data());
    vf::put<5u, 4u>(f, m[1].data());
    vf::put<6u, 4u>(f, m[2].data());
    vf::put<7u, 4u>(f, m[3].data());
    vf::put<8u, 4u>(f, v.data());
    vf::vtfm<0u, 36u, 8u, 4u, 4u, 4u>(f);
    return lanes(f);
}
// 0x089A4030: transpose. Four rows go into C000-C030 and are read back as the rows of E000.
[[gnu::always_inline]] inline std::array<V4, 4> transpose(File &f, const V4 &r0, const V4 &r1, const V4 &r2, const V4 &r3) {
    vf::put<0u, 4u>(f, r0.data());
    vf::put<1u, 4u>(f, r1.data());
    vf::put<2u, 4u>(f, r2.data());
    vf::put<3u, 4u>(f, r3.data());
    std::array<V4, 4> t;
    vf::get<32u, 4u>(f, t[0].data());
    vf::get<33u, 4u>(f, t[1].data());
    vf::get<34u, 4u>(f, t[2].data());
    vf::get<35u, 4u>(f, t[3].data());
    return t;
}
// 0x089A4500: |x| through S000.
[[gnu::always_inline]] inline float absolute(File &f, float x) {
    vf::s<0u>(f) = std::fabs(x);
    return vf::s<0u>(f);
}
// 0x089A3A44: v times s over four lanes (s in S001, v in C000, VSCL.Q into C000).
[[gnu::always_inline]] inline V4 scale(File &f, const V4 &v, float s) {
    vf::s<1u>(f) = s;
    vf::put<0u, 4u>(f, v.data());
    vf::vscl<0u, 0u, 1u, 4u>(f);
    return lanes(f);
}
// 0x089A3B50: are all four lanes equal (VCMP.Q EQ of C000 and C010; the result stays in the condition register).
[[gnu::always_inline]] inline bool equal4(File &f, const V4 &a, const V4 &b) {
    vf::put<0u, 4u>(f, a.data());
    vf::put<1u, 4u>(f, b.data());
    vf::vcmp<0u, 1u, 4u, 1u>(f);
    return ((f.cc >> 5u) & 1u) != 0u;
}
// 0x089A39B4: clear the sign bits (integer registers only).
[[gnu::always_inline]] inline float clear_sign(float v) {
    return std::bit_cast<float>(std::bit_cast<std::uint32_t>(v) & 0x7FFFFFFFu);
}

// ---- 0x0885FE94: one triangle's interval on the line, and the two points where its edges cross the other
// triangle's plane. L is the corner alone on its side, X and Y the other two. Returns 1 without writing
// anything when all three distances are zero. ----
inline std::uint32_t interval(File &f, const V4 *p, const V4 &projection, const V4 &d, float (&iv)[2], V4 &first,
                              V4 &second) {
    using psprecomp::psprecomp_mul_s;
    const float d0 = d[0], d1 = d[1], d2 = d[2];
    int l, x, y;
    if (!(psprecomp_mul_s(d0, d1) <= 0.0f)) l = 2, x = 0, y = 1;
    else if (!(psprecomp_mul_s(d0, d2) <= 0.0f)) l = 1, x = 0, y = 2;
    else if (!(psprecomp_mul_s(d1, d2) <= 0.0f) || !(d0 == 0.0f)) l = 0, x = 1, y = 2;
    else if (!(d1 == 0.0f)) l = 1, x = 0, y = 2;
    else if (!(d2 == 0.0f)) l = 2, x = 0, y = 1;
    else return 1u;
    const float dl = d[l], vl = projection[l];
    const float tx = dl / (dl - d[x]);
    iv[0] = vl + psprecomp_mul_s(projection[x] - vl, tx);
    first = add4(f, scale(f, sub4(f, p[x], p[l]), tx), p[l]);
    const float ty = dl / (dl - d[y]);
    iv[1] = vl + psprecomp_mul_s(projection[y] - vl, ty);
    second = add4(f, scale(f, sub4(f, p[y], p[l]), ty), p[l]);
    return 0u;
}

// One triangle's corners against the other's plane: the distances along N minus the plane's offset, with
// anything within 1e-6 of zero replaced by the table's value. The caller computes `offset` before the
// transform, which is the order the game uses.
[[gnu::always_inline]] inline V4 side_distances(File &f, const std::array<V4, 4> &corners_t, const V4 &normal,
                                                float offset, const V4 &table) {
    const float one = 1.0f;
    const float eps = std::bit_cast<float>(0x358637BDu);   // 1e-6
    const V4 projected = transform(f, corners_t, normal);
    V4 dist = sub4(f, projected, V4{offset, offset, offset, one});
    const float a0 = absolute(f, dist[0]), a1 = absolute(f, dist[1]), a2 = absolute(f, dist[2]), a3 = absolute(f, dist[3]);
    const V4 off = sub4(f, V4{a0, a1, a2, a3}, V4{eps, eps, eps, one});
    for (std::uint32_t i = 0; i < 4u; ++i)
        if (off[i] < 0.0f) dist[i] = table[i];
    return dist;
}
// All three strictly on one side: no crossing.
[[gnu::always_inline]] inline bool one_side(const V4 &d) {
    if (d[0] < 0.0f && d[1] < 0.0f && d[2] < 0.0f) return true;
    return !(d[0] <= 0.0f) && !(d[1] <= 0.0f) && !(d[2] <= 0.0f);
}

// 0x08860230's body: v0, plus the two ends when v0 is 1. Helpers are called in the game's order.
inline std::uint32_t triangles(File &f, const Mem &m, const V4 (&a)[3], const V4 (&b)[3], V4 &out1, V4 &out2) {
    const V4 table = m.v4(0x09AF84C0u);
    const V4 zero{0.0f, 0.0f, 0.0f, 0.0f};
    const V4 a10 = sub4(f, a[1], a[0]);
    const V4 a20 = sub4(f, a[2], a[0]);
    const V4 n1 = cross(f, a10, a20);
    if (n1[0] == 0.0f && n1[1] == 0.0f && n1[2] == 0.0f) return 0u;
    const std::array<V4, 4> bt = transpose(f, b[0], b[1], b[2], zero);
    const float offset1 = dot<3u>(f, n1, a[0]);
    const V4 db = side_distances(f, bt, n1, offset1, table);
    if (one_side(db)) return 0u;
    const V4 b10 = sub4(f, b[1], b[0]);
    const V4 b20 = sub4(f, b[2], b[0]);
    const V4 n2 = cross(f, b10, b20);
    if (n2[0] == 0.0f && n2[1] == 0.0f && n2[2] == 0.0f) return 0u;
    const std::array<V4, 4> at = transpose(f, a[0], a[1], a[2], zero);
    const float offset2 = dot<4u>(f, n2, b[0]);
    const V4 da = side_distances(f, at, n2, offset2, table);
    if (one_side(da)) return 0u;
    const V4 line = cross(f, n1, n2);
    const float lx = clear_sign(line[0]), ly = clear_sign(line[1]), lz = clear_sign(line[2]);
    std::uint32_t axis;
    if (ly <= lx) axis = lz <= lx ? 0u : 2u;
    else axis = lz <= ly ? 1u : 2u;
    float iv1[2], iv2[2];
    V4 a1, a2, b1, b2;
    if (interval(f, a, at[axis], da, iv1, a1, a2) != 0u) return 0u;
    if (interval(f, b, bt[axis], db, iv2, b1, b2) != 0u) return 0u;
    const bool a_in_order = iv1[0] <= iv1[1], b_in_order = iv2[0] <= iv2[1];
    const float lo1 = a_in_order ? iv1[0] : iv1[1], hi1 = a_in_order ? iv1[1] : iv1[0];
    const float lo2 = b_in_order ? iv2[0] : iv2[1], hi2 = b_in_order ? iv2[1] : iv2[0];
    if (hi1 < lo2) return 0u;
    if (hi2 < lo1) return 0u;
    const V4 &a_lo = a_in_order ? a1 : a2, &a_hi = a_in_order ? a2 : a1;
    const V4 &b_lo = b_in_order ? b1 : b2, &b_hi = b_in_order ? b2 : b1;
    if (lo2 < lo1) {
        out1 = a_lo;
        out2 = hi2 < hi1 ? b_hi : a_hi;
    } else {
        out1 = b_lo;
        out2 = hi2 <= hi1 ? b_hi : a_hi;
    }
    return 1u;
}

// 0x0886871C's body, helpers in the game's order. Q - P is computed a second time for the point, as the game does.
inline V4 nearest(File &f, const V4 &p, const V4 &q, const V4 &x) {
    if (equal4(f, x, p)) return p;
    if (equal4(f, x, q)) return q;
    const float length = distance(f, p, q);
    if (length == 0.0f) return p;
    const V4 to_x = sub4(f, x, p);
    const V4 along = sub4(f, q, p);
    const float t = dot<3u>(f, to_x, along) / psprecomp::psprecomp_mul_s(length, length);
    if (t < 0.0f) return p;
    if (t <= 1.0f) {
        const V4 again = sub4(f, q, p);
        const V4 scaled = scale(f, again, t);
        return add4(f, p, scaled);
    }
    return q;
}

// ---- Entry points ----
[[gnu::always_inline]] inline bool usable(const AllegrexContext &ctx) {
    return natives_on() && ctx.vfpu_prefixes_default();
}

[[gnu::noinline]] inline bool native_08860230(AllegrexContext &ctx, AotFastView &memory) {
    if (!usable(ctx)) return false;
    const Mem m{memory.ram_base()};
    const V4 a[3]{m.v4(ctx.gpr[4]), m.v4(ctx.gpr[5]), m.v4(ctx.gpr[6])};
    const V4 b[3]{m.v4(ctx.gpr[7]), m.v4(ctx.gpr[8]), m.v4(ctx.gpr[9])};
    V4 out1{}, out2{};
    File f;
    f.load(ctx);
    const std::uint32_t v0 = triangles(f, m, a, b, out1, out2);
    if (v0 != 0u) m.put(ctx.gpr[10], out1), m.put(ctx.gpr[11], out2);
    f.store(ctx);
    ctx.gpr[2] = v0;
    ctx.pc = ctx.gpr[31];
    return true;
}

[[gnu::noinline]] inline bool native_0886871C(AllegrexContext &ctx, AotFastView &memory) {
    if (!usable(ctx)) return false;
    const Mem m{memory.ram_base()};
    File f;
    f.load(ctx);
    const V4 r = nearest(f, m.v4(ctx.gpr[5]), m.v4(ctx.gpr[6]), m.v4(ctx.gpr[7]));
    m.put(ctx.gpr[4], r);
    f.store(ctx);
    ctx.pc = ctx.gpr[31];
    return true;
}

}  // namespace tri

using tri::native_08860230;
using tri::native_0886871C;

}  // namespace d012
