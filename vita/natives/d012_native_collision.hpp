// The stage collision module written by hand (REWRITE_COLLISION.md): 0x0889BEB0, the ray test against the
// stage's collision grid, with what it calls written into it: 0x0889740C (whether the stage takes queries),
// 0x0889D934 (the ray into C410 / C420), 0x088735E4 (ray against a cell's box), 0x0889DC30 (ray against a
// face), 0x088972C4 (the hit record) and the vector helpers 0x089A3680 / 0x089A34F4 / 0x089A3528 /
// 0x089A3590 / 0x089A36B0 / 0x089A36E4. The ray, the box and every face test in locals; guest memory read
// through the same addressing as the generated code; nothing goes through the runtime.
//
// The same float operations in the same order as the generated code: the FPU's mul.s by psprecomp_mul_s,
// the VFPU's plain products, vmin / vmax by the VFPU's own rule, trunc.w.s by the context's conversion
// (which keeps the FPU's flags as the generated code does).
//
// What a caller can see is left as the generated code leaves it: v0, memory (the hit record), C410 / C420
// (the ray, as 0x0889D934 leaves it), the FPU's flags; the callee-saved registers are untouched. The
// caller-saved registers, f0-f19 and the VFPU's other registers are scratch (as `difftest --abi` defines it)
// and are not reproduced. The stack below the caller's sp is not written.
//
// Declines (false, before anything is written) when the query has a callback (t2 != 0): that path calls game
// code for every hit, and keeps the generated code.
#pragma once

#include "psprecomp/allegrex_context.hpp"
#include "psprecomp/corpus_abi.hpp"

#include <atomic>
#include <bit>
#include <cstdint>

// (test 297) How many queries each of the three take, and how many go to the generated code because they have
// a callback (plan.md: "check how much of that is queries with a callback"): [collision] in the log
// (PortableKit/host/bench/pmu.cpp). Pairs per function: calls, handed back for a callback. Measuring only:
// taken out once answered.
extern "C" [[gnu::weak]] unsigned int d012_collision_counts[6];

namespace d012 {

extern std::atomic<bool> g_natives_on;

namespace collision {

inline void tally(unsigned which, bool callback) {
    if (d012_collision_counts == nullptr) return;
    __atomic_fetch_add(&d012_collision_counts[which * 2u], 1u, __ATOMIC_RELAXED);
    if (callback) __atomic_fetch_add(&d012_collision_counts[which * 2u + 1u], 1u, __ATOMIC_RELAXED);
}

using psprecomp::AllegrexContext;
using psprecomp::AotFastView;
using hot::V3;

// Guest memory as the generated code addresses it: the base masked, then the offset.
struct Memory {
    std::uint8_t *ram;
    [[nodiscard]] std::uint32_t u32(std::uint32_t base, std::int32_t offset) const noexcept {
        return psprecomp::aot_at_load32(psprecomp::aot_host(ram, base), offset);
    }
    [[nodiscard]] std::uint32_t u16(std::uint32_t base, std::int32_t offset) const noexcept {
        return psprecomp::aot_at_load16(psprecomp::aot_host(ram, base), offset);
    }
    [[nodiscard]] std::int32_t s16(std::uint32_t base, std::int32_t offset) const noexcept {
        return static_cast<std::int16_t>(u16(base, offset));
    }
    [[nodiscard]] std::uint32_t u8(std::uint32_t base, std::int32_t offset) const noexcept {
        return psprecomp::aot_at_load8(psprecomp::aot_host(ram, base), offset);
    }
    [[nodiscard]] float f32(std::uint32_t base, std::int32_t offset) const noexcept {
        return std::bit_cast<float>(u32(base, offset));
    }
    void w32(std::uint32_t base, std::int32_t offset, std::uint32_t value) const noexcept {
        psprecomp::aot_at_store32(psprecomp::aot_host(ram, base), offset, value);
    }
    void w16(std::uint32_t base, std::int32_t offset, std::uint32_t value) const noexcept {
        psprecomp::aot_at_store16(psprecomp::aot_host(ram, base), offset, static_cast<std::uint16_t>(value));
    }
    void wf(std::uint32_t base, std::int32_t offset, float value) const noexcept {
        w32(base, offset, std::bit_cast<std::uint32_t>(value));
    }
    [[nodiscard]] V3 v3(std::uint32_t base, std::int32_t offset) const noexcept {
        return {f32(base, offset), f32(base, offset + 4), f32(base, offset + 8)};
    }
};

// 0x0889DC30: the ray against one face (a triangle, or a quad as two), as the distance's bits, FLT_MAX's on a
// miss. The arithmetic of native_0889DC30 (test 203, verified against the generated code), without the VFPU
// write-back.
[[gnu::always_inline]] inline std::uint32_t ray_face(AotFastView &memory, std::uint32_t face, std::uint32_t vertices,
                                                     std::uint32_t both_sides, const V3 &start, const V3 &direction) {
    using namespace hot;
    const std::uint32_t g9 = memory.aot_load32(face + 8u), g10 = memory.aot_load32(face + 12u);
    const float epsilon = std::bit_cast<float>(0x3727C5ACu);  // 1e-5
    const V3 a = vertex(memory, ((g9 & 0xFFFFu) << 4u) + vertices);
    V3 b = vertex(memory, ((g9 >> 16u) << 4u) + vertices), c = vertex(memory, ((g10 & 0xFFFFu) << 4u) + vertices);
    std::uint32_t fourth = g10 >> 16u;
    for (;;) {
        const V3 edge2 = sub(c, a), edge1 = sub(b, a);
        const V3 p = cross(direction, edge2);
        const float determinant = dot(edge1, p);
        bool inside = false;
        V3 q{};
        if (determinant > epsilon) {
            const V3 to_start = sub(start, a);
            const float u = dot(to_start, p);
            if (!(u < 0.0f) && !(u > determinant)) {
                q = cross(to_start, edge1);
                const float v = dot(direction, q);
                if (!(v < 0.0f)) inside = !(u + v > determinant);
            }
        } else if (both_sides != 0u && determinant < flip(epsilon)) {
            const V3 to_start = sub(start, a);
            const float u = dot(to_start, p);
            if (!(u > 0.0f) && !(u < determinant)) {
                q = cross(to_start, edge1);
                const float v = dot(direction, q);
                if (!(v > 0.0f)) inside = !(u + v < determinant);
            }
        }
        if (inside) {
            const float distance = dot(edge2, q) / determinant;
            if (!(distance < 0.0f)) return std::bit_cast<std::uint32_t>(distance);
        }
        if (fourth == 0xFFFFu) return 0x7F7FFFFFu;
        b = c;   // the quad's other half: A, C and the fourth vertex
        c = vertex(memory, (fourth << 4u) + vertices);
        fourth = 0xFFFFu;
    }
}

// 0x088735E4: the ray against a box (min at +0, max at +12): 0 from inside, the distance to the face it
// enters, or `miss` (the float at 0x089C9B48).
[[gnu::always_inline]] inline float ray_box(const Memory &m, std::uint32_t box, const V3 &start, const V3 &direction,
                                            float miss) {
    const float s[3]{start.x, start.y, start.z}, d[3]{direction.x, direction.y, direction.z};
    float candidate[3];
    bool inside = true;
    for (int i = 0; i < 3; ++i) {
        candidate[i] = -1.0f;
        const float low = m.f32(box, 4 * i);
        if (s[i] < low) {
            inside = false;
            if (!(d[i] <= 0.0f)) candidate[i] = (low - s[i]) / d[i];
        } else {
            const float high = m.f32(box, 12 + 4 * i);
            if (!(s[i] <= high)) {
                inside = false;
                if (d[i] < 0.0f) candidate[i] = (high - s[i]) / d[i];
            }
        }
    }
    if (inside) return 0.0f;
    int axis = 0;
    float t = candidate[0];
    if (!(candidate[1] <= t)) axis = 1, t = candidate[1];
    if (!(candidate[2] <= t)) axis = 2, t = candidate[2];
    if (t < 0.0f) return miss;
    for (int j = 0; j < 3; ++j) {
        if (j == axis) continue;
        const float p = psprecomp::psprecomp_mul_s(d[j], t) + s[j];
        if (p < m.f32(box, 4 * j) || !(p <= m.f32(box, 12 + 4 * j))) return miss;
    }
    return t;
}

// A grid coordinate clamped as 0x0889BEB0 clamps it: below 0 to 0, above the last cell (or NaN) to the last.
[[gnu::always_inline]] inline float clamp_cell(float value, float last) {
    if (value < 0.0f) return 0.0f;
    return value <= last ? value : last;
}

// 0x0889740C: whether queries are off (1): the stage's byte 260 is not 1 and the global slot is not -1.
[[gnu::always_inline]] inline bool queries_off(const Memory &m, std::uint32_t stage) {
    return m.u8(stage, 260) != 1u && m.u32(m.u32(0x089D0000u, 27336), 1232) != 0xFFFFFFFFu;
}

// 0x088972C4: the rest of the hit record: the face's number, its first word, its vertices' addresses (0 for
// a missing one) and its normal's address.
[[gnu::always_inline]] inline void write_hit(const Memory &m, std::uint32_t stage, std::uint32_t record,
                                             std::uint32_t face, std::uint32_t index) {
    const std::uint32_t vertices = m.u32(stage, 8);
    m.w32(record, 0, index);
    for (int i = 0; i < 4; ++i) {
        m.w32(record, 44, m.u32(face, 0));
        const std::int32_t vertex = m.s16(face, 8 + 2 * i);
        m.w32(record, 28 + 4 * i, vertex < 0 ? 0u : vertices + (static_cast<std::uint32_t>(vertex) << 4u));
    }
    m.w32(record, 24, m.u32(stage, 12) + (static_cast<std::uint32_t>(m.s16(face, 6)) << 4u));
}

// The ray test's work, for the native and for 0x0889CF04: the ray's values, the grid, the lists, back faces
// (0 or not), the mask and value, the longest distance; the record's address or 0. Returns v0.
[[gnu::always_inline]] inline std::uint32_t ray_query(AllegrexContext &ctx, AotFastView &memory, std::uint32_t stage,
                                                      std::uint32_t record, const V3 &start, const V3 &direction,
                                                      std::uint32_t lists, std::uint32_t grid, std::uint32_t both_sides,
                                                      std::uint32_t mask, std::uint32_t wanted, float limit) {
    const Memory m{memory.ram_base()};
    if (m.u32(stage, 4) == 0u) return 0u;
    if (queries_off(m, stage)) return 0u;
    if (limit <= 0.0f) return 0u;
    if (grid >= 3u) return 0u;

    // The ray's box: its end (vscl, vadd), min and max (vmin, vmax), widened by 1e-4, in cells (vsub, vdiv).
    const float sx = direction.x * limit, sy = direction.y * limit, sz = direction.z * limit;
    const float ex = sx + start.x, ey = sy + start.y, ez = sz + start.z;
    const auto pick = [](float s, float t, bool maximum) {
        return std::bit_cast<float>(AllegrexContext::vfpu_minmax_bits(std::bit_cast<std::uint32_t>(s),
                                                                      std::bit_cast<std::uint32_t>(t), maximum));
    };
    const float epsilon = std::bit_cast<float>(0x38D1B717u);   // 1e-4
    const V3 origin = m.v3(stage, 216), cell = m.v3(stage, 228);
    const std::uint32_t size = m.u32(stage, 4);
    const float last_x = static_cast<float>(static_cast<std::int32_t>(m.u32(size, 4) - 1u));
    const float last_y = static_cast<float>(static_cast<std::int32_t>(m.u32(size, 8) - 1u));
    const float last_z = static_cast<float>(static_cast<std::int32_t>(m.u32(size, 12) - 1u));
    const float lo_x = clamp_cell(((pick(start.x, ex, false) - epsilon) - origin.x) / cell.x, last_x);
    const float lo_y = clamp_cell(((pick(start.y, ey, false) - epsilon) - origin.y) / cell.y, last_y);
    const float lo_z = clamp_cell(((pick(start.z, ez, false) - epsilon) - origin.z) / cell.z, last_z);
    const float hi_x = clamp_cell(((pick(start.x, ex, true) + epsilon) - origin.x) / cell.x, last_x);
    const float hi_y = clamp_cell(((pick(start.y, ey, true) + epsilon) - origin.y) / cell.y, last_y);
    const float hi_z = clamp_cell(((pick(start.z, ez, true) + epsilon) - origin.z) / cell.z, last_z);
    // trunc.w.s in the generated code's order (the FPU's flags).
    const auto word = [&ctx](float value) { return static_cast<std::int32_t>(ctx.fpu_float_to_word_ct<1u>(value)); };
    const std::int32_t lo_xi = word(lo_x), lo_yi = word(lo_y), lo_zi = word(lo_z);
    const std::int32_t hi_xi = word(hi_x), hi_yi = word(hi_y), hi_zi = word(hi_z);
    const std::int32_t x0 = lo_x < hi_x ? lo_xi : hi_xi, x1 = lo_x < hi_x ? hi_xi : lo_xi;
    const std::int32_t y0 = lo_y < hi_y ? lo_yi : hi_yi, y1 = lo_y < hi_y ? hi_yi : lo_yi;
    const std::int32_t z0 = lo_z < hi_z ? lo_zi : hi_zi, z1 = lo_z < hi_z ? hi_zi : lo_zi;

    // 0x0889D934: the ray into C410 and C420, as the faces' test reads it.
    hot::set_column<17u>(ctx, start);
    hot::set_column<18u>(ctx, direction);

    const std::uint32_t across = m.u32(size, 12);
    const std::uint32_t layer = m.u32(size, 4) * across;
    const std::uint32_t cells = m.u32(stage + grid * 4u, 40);
    const std::uint32_t faces = m.u32(stage, 20), lists_at = m.u32(stage, 52), materials = m.u32(stage, 112);
    const std::uint32_t vertices = m.u32(stage, 8);
    const float miss = m.f32(0x089D0000u, -25784);   // what 0x088735E4 returns for a miss (0x089C9B48)
    float best = limit;
    std::int32_t best_face = -1;
    std::uint32_t best_list = 0u;
    for (std::int32_t y = y0; !(y1 < y); ++y) {
        const std::uint32_t base = layer * static_cast<std::uint32_t>(y);
        for (std::int32_t x = x0; !(x1 < x); ++x) {
            const std::uint32_t row = base + across * static_cast<std::uint32_t>(x);
            for (std::int32_t z = z0; !(z1 < z); ++z) {
                const std::uint32_t at = cells + (row + static_cast<std::uint32_t>(z)) * 72u;
                if (!(ray_box(m, at, start, direction, miss) < best)) continue;
                for (std::uint32_t list = 0u; list < 6u; ++list) {
                    if (((lists >> list) & 1u) == 0u) continue;
                    const std::int32_t count = static_cast<std::int32_t>(m.u32(at, 28 + 8 * static_cast<std::int32_t>(list)));
                    std::uint32_t entry = lists_at + m.u32(at, 24 + 8 * static_cast<std::int32_t>(list)) * 2u;
                    for (std::int32_t i = 0; i < count; ++i, entry += 2u) {
                        const std::int32_t index = m.s16(entry, 0);
                        const std::uint32_t face = faces + static_cast<std::uint32_t>(index) * 24u;
                        const std::uint32_t material = materials + m.u8(face, 0) * 76u;
                        if ((m.s16(material, 36) & 1) == 0) continue;
                        if ((m.u32(face, 0) & mask) != wanted) continue;
                        const float distance =
                            std::bit_cast<float>(ray_face(memory, face, vertices, both_sides, start, direction));
                        if (distance < best) {
                            best = distance;
                            best_list = list;
                            best_face = index;
                            if (record == 0u) return 1u;
                        }
                    }
                }
            }
        }
    }
    if (best_face < 0) return 0u;
    if (record == 0u) return 1u;
    // The record: the distance, the point (vscl, vadd), the list, then 0x088972C4.
    m.wf(record, 4, best);
    const float px = direction.x * best, py = direction.y * best, pz = direction.z * best;
    m.wf(record, 12, px + start.x), m.wf(record, 16, py + start.y), m.wf(record, 20, pz + start.z);
    m.w16(record, 8, best_list);
    write_hit(m, stage, record, faces + static_cast<std::uint32_t>(best_face) * 24u, static_cast<std::uint32_t>(best_face));
    return 1u;
}

// 0x0889BEB0(a0 stage, a1 hit record or 0, a2 ray (start, direction), a3 which of a cell's six face lists,
// t0 the grid (0-2), t1 back faces too (low byte), t2 a callback (declined), t3 its argument; the caller's
// stack: +0 a mask, +4 the value a face's first word must have under it; f12 the longest distance).
// Returns v0: 1 for a hit (the nearest one in the record when there is one), else 0.
[[gnu::noinline]] inline bool native_0889BEB0(AllegrexContext &ctx, AotFastView &memory) {
    tally(0u, ctx.gpr[10] != 0u);
    if (!g_natives_on.load(std::memory_order_relaxed)) return false;
    if (ctx.gpr[10] != 0u) return false;   // a callback: the generated code
    if (!ctx.vfpu_prefixes_default()) return false;
    const Memory m{memory.ram_base()};
    const std::uint32_t ray = ctx.gpr[6];
    ctx.gpr[2] = ray_query(ctx, memory, ctx.gpr[4], ctx.gpr[5], m.v3(ray, 0), m.v3(ray, 12), ctx.gpr[7], ctx.gpr[8],
                           ctx.gpr[9] & 0xFFu, m.u32(ctx.gpr[29], 0), m.u32(ctx.gpr[29], 4), ctx.fpr[12]);
    ctx.pc = ctx.gpr[31];
    return true;
}

// 0x0889DDBC: a sphere (center `c`, radius `r`) against one face: the distance from the center to the face's
// nearest point, and that point, when the distance is at most `r`; FLT_MAX otherwise (the point is then not
// written). First the face's plane (its normal at +6, as u16, in `normals`: x, y, z and the plane's offset):
// too far from it, a miss; the center's foot on the plane inside the triangle (or the quad's other half):
// the distance to the plane. Otherwise the nearest point on the triangle's edges and corners, then on the
// quad's other half (a quad skips the third edge's region, as the game's code does).
[[gnu::always_inline]] inline float sphere_face(const Memory &m, std::uint32_t face, std::uint32_t vertices,
                                                std::uint32_t normals, const V3 &c, float r, V3 &point) {
    using namespace hot;
    const float miss = std::bit_cast<float>(0x7F7FFFFFu);
    const std::uint32_t at = normals + ((m.u32(face, 4) >> 16u) << 4u);
    const V3 n = m.v3(at, 0);
    const float d = dot(c, n) - m.f32(at, 12);
    if (std::fabs(d) > r) return miss;
    float distance = std::fabs(d);
    // The foot: the normal negated (a VFPU prefix), times d, plus the center.
    const V3 foot{flip(n.x) * d + c.x, flip(n.y) * d + c.y, flip(n.z) * d + c.z};
    const std::uint32_t g9 = m.u32(face, 8), g10 = m.u32(face, 12);
    const std::uint32_t fourth = g10 >> 16u;
    const bool quad = fourth != 0xFFFFu;
    V3 v0 = m.v3(((g9 & 0xFFFFu) << 4u) + vertices, 0), v1 = m.v3(((g9 >> 16u) << 4u) + vertices, 0);
    V3 v2 = m.v3(((g10 & 0xFFFFu) << 4u) + vertices, 0), v3{};
    const auto side = [&](const V3 &a, const V3 &b) { return dot(cross(sub(a, foot), sub(b, foot)), n); };
    const float e0 = side(v2, v0);
    if (!(e0 < 0.0f) && !(side(v0, v1) < 0.0f) && !(side(v1, v2) < 0.0f)) {
        point = foot;
        return distance;
    }
    if (quad) {
        v3 = m.v3((fourth << 4u) + vertices, 0);
        if (!(e0 > 0.0f) && !(side(v0, v3) > 0.0f) && !(side(v3, v2) > 0.0f)) {
            point = foot;
            return distance;
        }
    }
    // The nearest point on the triangle (v1, v2, v0): corners, edges, in the game's order.
    std::uint32_t second = fourth;
    for (;;) {
        const V3 ab = sub(v2, v1), ac = sub(v0, v1);
        V3 x;
        bool found = true;
        const V3 ap = sub(c, v1);
        const float d1 = dot(ab, ap), d2 = dot(ac, ap);
        if (!(d1 > 0.0f) && !(d2 > 0.0f)) {
            x = v1;
        } else {
            const V3 bp = sub(c, v2);
            const float d3 = dot(ab, bp), d4 = dot(ac, bp);
            if (!(d3 < 0.0f) && !(d4 > d3)) {
                x = v2;
            } else if (!((d1 * d4 - d2 * d3) > 0.0f) && !(d1 < 0.0f) && !(d3 > 0.0f)) {
                const float v = d1 / (d1 - d3);
                x = {ab.x * v + v1.x, ab.y * v + v1.y, ab.z * v + v1.z};
            } else {
                const V3 cp = sub(c, v0);
                const float d5 = dot(ab, cp), d6 = dot(ac, cp);
                if (!(d6 < 0.0f) && !(d5 > d6)) {
                    x = v0;
                } else if (!((d5 * d2 - d1 * d6) > 0.0f) && !(d2 < 0.0f) && !(d6 > 0.0f)) {
                    const float w = d2 / (d2 - d6);
                    x = {ac.x * w + v1.x, ac.y * w + v1.y, ac.z * w + v1.z};
                } else if (quad || (d3 * d6 - d5 * d4) > 0.0f) {
                    found = false;
                } else {
                    const float t = d4 - d3;
                    float u;
                    if (t < 0.0f || (u = d5 - d6) < 0.0f) {
                        found = false;
                    } else {
                        const float w = t / (u + t);
                        const V3 cb = sub(v0, v2);
                        x = {cb.x * w + v2.x, cb.y * w + v2.y, cb.z * w + v2.z};
                    }
                }
            }
        }
        if (found) {
            const V3 to = sub(x, c);
            distance = std::fabs(std::sqrt(dot(to, to)));
            if (distance <= r) {
                point = x;
                return distance;
            }
        }
        if (second == 0xFFFFu) return miss;
        second = 0xFFFFu;
        const V3 first = v0;   // the quad's other half: (v3, v0, v2) as (v1, v2, v0)
        v0 = v2;
        v1 = v3;
        v2 = first;
    }
}

// The sphere test's work, for the native and for 0x0889CF04: the sphere's values, the mask and value (the
// value's bits 8-9 the grid), the lists, the record's address or 0, and where the game's frame keeps the face
// test's point (its stale value is what a face that writes none leaves). Returns v0.
[[gnu::always_inline]] inline std::uint32_t sphere_query(AllegrexContext &ctx, const Memory &m, std::uint32_t stage,
                                                         std::uint32_t record, const V3 &center, float radius,
                                                         std::uint32_t mask, std::uint32_t wanted, std::uint32_t lists,
                                                         std::uint32_t point_slot) {
    if (m.u32(stage, 4) == 0u) return 0u;
    if (queries_off(m, stage)) return 0u;
    if (radius <= 0.0f) return 0u;
    const std::uint32_t grid = (wanted & 0x300u) >> 8u;
    if (grid >= 3u) return 0u;

    float best = radius, reach = psprecomp::psprecomp_mul_s(radius, radius);
    // The sphere's box in cells: (center - origin) -/+ (radius + 1e-4), over the cell size, clamped.
    const float widen = radius + std::bit_cast<float>(0x38D1B717u);
    const V3 origin = m.v3(stage, 216), cell = m.v3(stage, 228);
    const V3 local = hot::sub(center, origin);
    const std::uint32_t size = m.u32(stage, 4);
    const float last_x = static_cast<float>(static_cast<std::int32_t>(m.u32(size, 4) - 1u));
    const float last_y = static_cast<float>(static_cast<std::int32_t>(m.u32(size, 8) - 1u));
    const float last_z = static_cast<float>(static_cast<std::int32_t>(m.u32(size, 12) - 1u));
    const float lo_x = clamp_cell((local.x - widen) / cell.x, last_x);
    const float lo_y = clamp_cell((local.y - widen) / cell.y, last_y);
    const float lo_z = clamp_cell((local.z - widen) / cell.z, last_z);
    const float hi_x = clamp_cell((local.x + widen) / cell.x, last_x);
    const float hi_y = clamp_cell((local.y + widen) / cell.y, last_y);
    const float hi_z = clamp_cell((local.z + widen) / cell.z, last_z);
    const auto word = [&ctx](float value) { return static_cast<std::int32_t>(ctx.fpu_float_to_word_ct<1u>(value)); };
    const std::int32_t x0 = word(lo_x), y0 = word(lo_y), z0 = word(lo_z);
    const std::int32_t x1 = word(hi_x), y1 = word(hi_y), z1 = word(hi_z);

    // 0x0889D954: the sphere into C400 (center and radius).
    hot::scalar<16u>(ctx) = center.x;
    hot::scalar<48u>(ctx) = center.y;
    hot::scalar<80u>(ctx) = center.z;
    hot::scalar<112u>(ctx) = radius;

    const std::uint32_t across = m.u32(size, 12);
    const std::uint32_t layer = m.u32(size, 4) * across;
    const std::uint32_t cells = m.u32(stage + grid * 4u, 40);
    const std::uint32_t faces = m.u32(stage, 20), lists_at = m.u32(stage, 52), materials = m.u32(stage, 112);
    const std::uint32_t vertices = m.u32(stage, 8), normals = m.u32(stage, 12);
    // The face test's point lives in the game's stack frame: before any write it holds what was there.
    V3 point = m.v3(point_slot, 0), best_point{};
    std::int32_t best_face = -1;
    std::uint32_t best_list = 0u;
    const auto pick = [](float s, float t) {
        return std::bit_cast<float>(AllegrexContext::vfpu_minmax_bits(std::bit_cast<std::uint32_t>(s),
                                                                      std::bit_cast<std::uint32_t>(t), true));
    };
    for (std::int32_t y = y0; !(y1 < y); ++y) {
        const std::uint32_t base = layer * static_cast<std::uint32_t>(y);
        for (std::int32_t x = x0; !(x1 < x); ++x) {
            const std::uint32_t row = base + across * static_cast<std::uint32_t>(x);
            for (std::int32_t z = z0; !(z1 < z); ++z) {
                const std::uint32_t at = cells + (row + static_cast<std::uint32_t>(z)) * 72u;
                // The cell's box: how far outside it the center is, squared, against the sphere's reach.
                const V3 low = m.v3(at, 0), high = m.v3(at, 12);
                const V3 below = hot::sub(low, center), above = hot::sub(center, high);
                const V3 out{pick(pick(below.x, above.x), 0.0f), pick(pick(below.y, above.y), 0.0f),
                             pick(pick(below.z, above.z), 0.0f)};
                if (!(hot::dot(out, out) <= reach)) continue;
                for (std::uint32_t list = 0u; list < 6u; ++list) {
                    if (((lists >> list) & 1u) == 0u) continue;
                    const std::int32_t count = static_cast<std::int32_t>(m.u32(at, 28 + 8 * static_cast<std::int32_t>(list)));
                    std::uint32_t entry = lists_at + m.u32(at, 24 + 8 * static_cast<std::int32_t>(list)) * 2u;
                    for (std::int32_t i = 0; i < count; ++i, entry += 2u) {
                        const std::int32_t index = m.s16(entry, 0);
                        const std::uint32_t face = faces + static_cast<std::uint32_t>(index) * 24u;
                        const std::uint32_t material = materials + m.u8(face, 0) * 76u;
                        if ((m.s16(material, 36) & 1) == 0) continue;
                        if ((m.u32(face, 0) & mask) != wanted) continue;
                        const float distance = sphere_face(m, face, vertices, normals, center, radius, point);
                        if (distance < best) {
                            best = distance;
                            reach = psprecomp::psprecomp_mul_s(distance, distance);
                            best_point = point;
                            best_list = list;
                            best_face = index;
                            if (record == 0u) {
                                m.wf(point_slot, 0, point.x), m.wf(point_slot, 4, point.y), m.wf(point_slot, 8, point.z);
                                return 1u;
                            }
                        }
                    }
                }
            }
        }
    }
    // (The game's frame keeps the last point the face test wrote: a later query's stale point reads it.)
    m.wf(point_slot, 0, point.x), m.wf(point_slot, 4, point.y), m.wf(point_slot, 8, point.z);
    if (best_face < 0) return 0u;
    if (record == 0u) return 1u;
    m.wf(record, 12, best_point.x), m.wf(record, 16, best_point.y), m.wf(record, 20, best_point.z);
    m.wf(record, 4, best);
    m.w16(record, 8, best_list);
    write_hit(m, stage, record, faces + static_cast<std::uint32_t>(best_face) * 24u, static_cast<std::uint32_t>(best_face));
    return 1u;
}

// 0x0889C708(a0 stage, a1 hit record or 0, a2 sphere (center, radius at +12), a3 a mask and t0 the value a
// face's first word must have under it (t0's bits 8-9: the grid), t1 which of a cell's six face lists, t2 a
// callback (declined), t3 its argument). Every face the sphere touches; the nearest one in the record (the
// distance at +4, the nearest point at +12), each nearer face shrinking the sphere. Returns v0: 1 for a
// touch, else 0. (Called through 0x088978C4 and 0x08897924.)
[[gnu::noinline]] inline bool native_0889C708(AllegrexContext &ctx, AotFastView &memory) {
    tally(1u, ctx.gpr[10] != 0u);
    if (!g_natives_on.load(std::memory_order_relaxed)) return false;
    if (ctx.gpr[10] != 0u) return false;   // a callback: the generated code
    if (!ctx.vfpu_prefixes_default()) return false;
    const Memory m{memory.ram_base()};
    const std::uint32_t sphere = ctx.gpr[6];
    // (the face test's point: 8 bytes into the game's 288-byte frame)
    ctx.gpr[2] = sphere_query(ctx, m, ctx.gpr[4], ctx.gpr[5], m.v3(sphere, 0), m.f32(sphere, 12), ctx.gpr[7], ctx.gpr[8],
                              ctx.gpr[9], ctx.gpr[29] - 288u + 8u);
    ctx.pc = ctx.gpr[31];
    return true;
}

// 0x089A37DC / 0x089A3718 / 0x089A3748 / 0x089A377C, the maths library's helpers the movement uses.
[[gnu::always_inline]] inline float length(const V3 &v) { return std::fabs(std::sqrt(hot::dot(v, v))); }
[[gnu::always_inline]] inline bool is_zero(const V3 &v) {
    return ((std::bit_cast<std::uint32_t>(v.x) | std::bit_cast<std::uint32_t>(v.y) | std::bit_cast<std::uint32_t>(v.z)) &
            0x7FFFFFFFu) == 0u;
}
[[gnu::always_inline]] inline V3 scaled(const V3 &v, float s) { return {v.x * s, v.y * s, v.z * s}; }
[[gnu::always_inline]] inline V3 add(const V3 &s, const V3 &t) { return {s.x + t.x, s.y + t.y, s.z + t.z}; }
// The game's VFPU normalization: the length; the vector times its reciprocal (0 for a zero vector), each
// lane clamped to [-1, 1].
[[gnu::always_inline]] inline float normalize(V3 &v) {
    const float square = hot::dot(v, v);
    const float size = std::fabs(std::sqrt(square));
    const float inverse = square == 0.0f ? 0.0f : 1.0f / size;
    v = {psprecomp::vfpu_saturate_m1_1(v.x * inverse), psprecomp::vfpu_saturate_m1_1(v.y * inverse),
         psprecomp::vfpu_saturate_m1_1(v.z * inverse)};
    return size;
}

// 0x0889CF04(a0 stage, a1 hit record or 0, a2 sphere (center, radius at +12), a3 the movement, t0 where the
// sphere's new center goes, t1 which of a cell's face lists, t2 the grid, t3 a callback for the sphere test
// (declined), the caller's stack +0 its argument). Moves the sphere by the movement in steps no longer than
// its radius; at each step, up to five times, the sphere test (0x0889C708 through 0x088978C4): the sphere is
// pushed out along the contact's normal, or, at a second contact, put on the line where the two contact
// planes (moved out by the radius) meet. Five contacts in one step end the movement there. After any
// contact, a ray (0x0889BEB0, back faces too) from the old center to the new one: a hit puts the sphere back
// where it started. The last record the queries wrote goes to the caller's. Returns v0: 1 after any contact.
[[gnu::noinline]] inline bool native_0889CF04(AllegrexContext &ctx, AotFastView &memory) {
    tally(2u, ctx.gpr[11] != 0u);
    if (!g_natives_on.load(std::memory_order_relaxed)) return false;
    if (ctx.gpr[11] != 0u) return false;   // t3, a callback for the sphere test: the generated code
    if (!ctx.vfpu_prefixes_default()) return false;
    const Memory m{memory.ram_base()};
    const std::uint32_t stage = ctx.gpr[4], record = ctx.gpr[5], sphere = ctx.gpr[6], movement = ctx.gpr[7];
    const std::uint32_t out = ctx.gpr[8], lists = ctx.gpr[9], grid = ctx.gpr[10];
    // The game's frame (416 bytes): its hit record at +16 is where the queries write, and what reaches the
    // caller (stale when no query wrote it). The sphere test's own frame is under the wrapper's 16 bytes.
    const std::uint32_t frame = ctx.gpr[29] - 416u, local = frame + 16u;
    const std::uint32_t point_slot = frame - 16u - 288u + 8u;
    const auto finish = [&ctx](std::uint32_t result) {
        ctx.gpr[2] = result;
        ctx.pc = ctx.gpr[31];
        return true;
    };
    const auto put = [&m](std::uint32_t at, const V3 &v) { m.wf(at, 0, v.x), m.wf(at, 4, v.y), m.wf(at, 8, v.z); };

    const V3 move = m.v3(movement, 0), origin = m.v3(sphere, 0);
    const float distance = length(move);
    if (queries_off(m, stage)) {
        put(out, add(origin, move));
        return finish(0u);
    }
    if (m.u32(stage, 4) == 0u) {
        put(out, origin);
        return finish(0u);
    }
    const float radius = m.f32(sphere, 12);
    const float epsilon = std::bit_cast<float>(0x38D1B717u);   // 1e-4
    const std::int32_t steps = static_cast<std::int32_t>(ctx.fpu_float_to_word_ct<1u>(distance / radius) + 1u);
    const V3 step = steps == 1 ? move : scaled(move, 1.0f / static_cast<float>(steps));
    V3 center = origin;
    put(out, origin);
    std::int32_t contacts = 0;
    bool touched = false;
    const std::uint32_t value = (grid & 3u) << 8u;
    V3 first_normal{}, first_point{};   // the step's first contact (the game's frame +92, +104)
    for (std::int32_t k = 0; k < steps; ++k) {
        center = add(center, step);
        bool on_line = false, more = true;
        for (std::int32_t tries = 0;;) {
            if (sphere_query(ctx, m, stage, local, center, radius, 0x300u, value, lists, point_slot) == 0u) break;
            const V3 point = m.v3(local, 12);
            V3 normal = hot::sub(center, point);
            if (is_zero(normal)) {
                normal = m.v3(m.u32(local, 24), 0);   // the face's own normal
            } else {
                normalize(normal);
                if (hot::dot(normal, m.v3(m.u32(local, 24), 0)) < std::bit_cast<float>(0xBF7FF972u))
                    normal = scaled(normal, -1.0f);
            }
            bool placed = false;
            if (tries > 0 && !on_line) {
                // A second contact: the two planes, moved out by the radius, meet on a line; the center goes
                // to the nearest point of it.
                const V3 &n1 = first_normal, &n2 = normal;
                const float n11 = hot::dot(n1, n1), n12 = hot::dot(n1, n2), n22 = hot::dot(n2, n2);
                const float det = psprecomp::psprecomp_mul_s(n11, n22) - psprecomp::psprecomp_mul_s(n12, n12);
                if (!(det < epsilon)) {
                    const float h1 = (hot::dot(n1, first_point) + m.f32(sphere, 12)) + epsilon;
                    const float h2 = (hot::dot(n2, point) + m.f32(sphere, 12)) + epsilon;
                    const float c2 = (psprecomp::psprecomp_mul_s(n11, h2) - psprecomp::psprecomp_mul_s(h1, n12)) / det;
                    const float c1 = (psprecomp::psprecomp_mul_s(h1, n22) - psprecomp::psprecomp_mul_s(n12, h2)) / det;
                    const V3 base = add(scaled(n1, c1), scaled(n2, c2));
                    const V3 line = hot::cross(n1, n2);
                    const float line_square = hot::dot(line, line);
                    if (!(line_square < epsilon)) {
                        const float t = hot::dot(hot::sub(center, base), line) / line_square;
                        center = add(scaled(line, t), base);
                        placed = true;
                        on_line = true;
                    }
                }
            }
            if (!placed) {
                // Out along the normal, the radius (and 1e-4) from the contact point.
                center = add(point, scaled(normal, m.f32(sphere, 12) + epsilon));
                first_normal = normal;
                first_point = point;
            }
            ++contacts;
            touched = true;
            if (!(++tries < 5)) {
                more = false;
                break;
            }
        }
        if (!more) break;   // five contacts: the movement ends at the last step's start
        put(out, center);
    }
    if (contacts > 0) {
        // (the sphere read again: the caller may have given the same place for the new center)
        const V3 start = m.v3(sphere, 0);
        V3 path = hot::sub(m.v3(out, 0), start);
        const float span = normalize(path);
        if (ray_query(ctx, memory, stage, local, start, path, lists, grid, 1u, 0u, 0u, span) != 0u)
            put(out, m.v3(sphere, 0));
    }
    if (record != 0u) {
        m.w32(record, 0, m.u32(local, 0));
        m.w32(record, 4, m.u32(local, 4));
        m.w16(record, 8, m.u16(local, 8));
        m.w32(record, 12, m.u32(local, 12)), m.w32(record, 16, m.u32(local, 16)), m.w32(record, 20, m.u32(local, 20));
        m.w16(record, 10, m.u16(local, 10));
        for (std::int32_t i = 24; i <= 44; i += 4) m.w32(record, i, m.u32(local, i));
    }
    return finish(touched ? 1u : 0u);
}

}  // namespace collision

using collision::native_0889BEB0;
using collision::native_0889C708;
using collision::native_0889CF04;

}  // namespace d012
