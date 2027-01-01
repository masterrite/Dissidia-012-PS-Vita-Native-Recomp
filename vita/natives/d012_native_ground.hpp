// The battle overlay's two ground queries by hand, 0x08896CBC and 0x088976E4, with everything they call
// (leaf functions of the collision module and the maths library). Together they were about a third of the
// per-character update (0x08A64400, under 0x08B37604).
//
// 0x08896CBC: the face of a probe mesh under a point (a vertical line through x, z): the highest face whose
// height there is below the point; its number, or -1. Calls 0x0889D96C (point into C430), 0x0889D980
// (-FLT_MAX into S733), 0x08935524 (memcpy) and the VFPU face test 0x0889DAD8.
//
// 0x088976E4: the stage's ground height under a point: the highest face below it on the 2D grid, or, if none,
// the same from three points 1 cm around it. Returns the height in f0 (-FLT_MAX for none; -100 if the stage
// takes no queries) and fills the hit record on a hit. Calls 0x0889740C, 0x08935828 (memset), 0x089A34C0 /
// 0x089A34F4 (vector copy, add) and the query 0x08899D14, which calls 0x089A3528 / 0x089A3590 (vector sub,
// div), 0x0889D96C, 0x0885BE40 (point in a cell's box), 0x0889877C (material check), 0x08899968 (the face's
// height under the point, via the VFPU test 0x0889D994) and 0x088972C4 (the record).
//
// Same float operations in the same order as the generated code (mul.s through psprecomp_mul_s, plain VFPU
// products and sums, vmin / vmax with the VFPU's rules, trunc.w.s with the context's conversion). The 2D test
// keeps a game quirk: when a triangle fails only on its winding, the quad's other half is tested from its
// first corner instead of the point, because the game's code leaves that corner in the registers it reads
// the point from. Callers see the same v0 (down to a vector helper's returned address), f0, hit record, C430
// and S733. Callee-saved registers are untouched; caller-saved registers, f1-f19, hi/lo, the rest of the VFPU
// and the stack below sp are scratch.
#pragma once
#include "d012_natives_switch.hpp"

#include "d012_native_collision.hpp"

#include <atomic>
#include <bit>
#include <cstdint>
#include <cstring>

namespace d012 {

namespace ground {

using collision::Memory;
using hot::V3;
using psprecomp::AllegrexContext;
using psprecomp::AotFastView;

[[gnu::always_inline]] inline float pick(float s, float t, bool maximum) {
    return std::bit_cast<float>(
        AllegrexContext::vfpu_minmax_bits(std::bit_cast<std::uint32_t>(s), std::bit_cast<std::uint32_t>(t), maximum));
}

// 2D signed area the VFPU way: VCRSP.T of S = (s0, s1, s2) and T = (t0, t1, t2), lanes summed in order.
[[gnu::always_inline]] inline float area(float s0, float s1, float s2, float t0, float t1, float t2) {
    const V3 c = hot::cross(V3{s0, s1, s2}, V3{t0, t1, t2});
    return (c.x + c.y) + c.z;
}

// ---- 0x08896CBC, the probe ---------------------------------------------------------------------------------

// 0x0889DAD8: is the face (three u16 vertex numbers at +0, vertices 12 bytes each) under the point (px, pz)
// lower than py and higher than the best so far? If so its height there becomes the new best.
[[gnu::always_inline]] inline bool probe_face(const Memory &m, std::uint32_t face, std::uint32_t vertices, float px,
                                              float py, float pz, float &best) {
    const auto at = [vertices](std::uint32_t i) { return (i << 3u) + (i << 2u) + vertices; };
    const std::uint32_t a = at(m.u16(face, 0)), b = at(m.u16(face, 2)), c = at(m.u16(face, 4));
    const float ax = m.f32(a, 0), ay = m.f32(a, 4), az = m.f32(a, 8);
    const float bx = m.f32(b, 0), by = m.f32(b, 4), bz = m.f32(b, 8);
    const float cx = m.f32(c, 0), cy = m.f32(c, 4), cz = m.f32(c, 8);
    if (!(pick(pick(cy, ay, false), by, false) <= py)) return false;
    if (!(pick(pick(cy, ay, true), by, true) > best)) return false;
    const float e0 = area(px, ax, bx, pz, az, bz);
    if (0.0f < e0) return false;
    const float e1 = area(px, bx, cx, pz, bz, cz);
    if (0.0f < e1) return false;
    const float e2 = area(px, cx, ax, pz, cz, az);
    if (0.0f < e2) return false;
    const float whole = area(bx, cx, ax, bz, cz, az);
    if (0.0f <= whole) return false;
    const float height = hot::dot(V3{cy, ay, by}, V3{e0, e1, e2}) / whole;
    if (!(height > best)) return false;
    best = height;
    return true;
}

struct ProbeResult {
    std::uint32_t v0;
    bool loaded;            // C430 and S733 were written (the probe ran)
    std::uint32_t point[3]; // C430, the point as bits
    float best;             // S733
};

// Can this handle the call? If not, nothing is done and the generated code runs. Mode 1 copies a 256-byte
// table to its stack frame and writes a byte per box, so more boxes than that would overrun it.
[[gnu::always_inline]] inline bool probe_covered(const Memory &m, std::uint32_t query) {
    if (m.u8(query, 20) == 0u || m.u32(query, 24) != 1u) return true;
    return static_cast<std::int32_t>(m.u32(m.u32(query, 0), 0)) <= 256;
}

// 0x08896CBC(a0 = probe mesh, a1 = point). The mesh: +0 counts (+0 boxes, +4 faces); +4 materials (36 bytes
// each, +32 non-zero means solid); +8 faces (16 bytes: three vertex numbers, +12 material and box); +12
// vertices; +16 boxes (16 bytes: min x, min z, max x, max z) or the grid; +20 enabled; +24 mode. Mode 2 uses
// the grid (a cell's face list), mode 1 the boxes (faces in boxes containing the point), anything else every
// solid face.
[[gnu::always_inline]] inline ProbeResult probe(const Memory &m, std::uint32_t query, std::uint32_t point) {
    ProbeResult r{0xFFFFFFFFu, false, {}, 0.0f};
    if (m.u8(query, 20) == 0u) return r;
    r.loaded = true;
    for (int i = 0; i < 3; ++i) r.point[i] = m.u32(point, 4 * i);
    const float px = std::bit_cast<float>(r.point[0]), py = std::bit_cast<float>(r.point[1]),
                pz = std::bit_cast<float>(r.point[2]);
    float best = std::bit_cast<float>(0xFF7FFFFFu);
    std::int32_t found = -1;
    const std::uint32_t mode = m.u32(query, 24);
    if (mode == 2u) {
        const std::uint32_t grid = m.u32(query, 16);
        const float x = m.f32(point, 0), z = m.f32(point, 8);
        if (m.f32(grid, 0) <= x && m.f32(grid, 4) <= z && !(m.f32(grid, 8) < x) && !(m.f32(grid, 12) < z)) {
            const float fx = (x - m.f32(grid, 0)) / m.f32(grid, 16);
            const float fz = (z - m.f32(grid, 4)) / m.f32(grid, 20);
            const AllegrexContext convert{};
            const std::uint32_t ix = convert.fpu_float_to_word_ct<1u>(fx);
            const std::uint32_t iz = convert.fpu_float_to_word_ct<1u>(fz);
            const std::uint32_t cell = static_cast<std::uint32_t>(static_cast<std::int32_t>(ix) *
                                                                  static_cast<std::int32_t>(m.u32(grid, 28))) + iz;
            std::uint32_t entry = m.u16(m.u32(grid, 40) + cell * 2u, 0) * 2u;
            for (std::int32_t k = 0; k < static_cast<std::int32_t>(m.u16(m.u32(grid, 36) + cell * 2u, 0));
                 ++k, entry += 2u) {
                const std::int32_t index = m.s16(m.u32(grid, 44) + entry, 0);
                const std::uint32_t face = m.u32(query, 8) + (static_cast<std::uint32_t>(index) << 4u);
                if (m.s16(m.u32(query, 4) + m.u8(face, 12) * 36u, 32) == 0) continue;
                if (probe_face(m, face, m.u32(query, 12), px, py, pz, best)) found = index;
            }
        }
    } else if (mode == 1u) {
        std::uint8_t inside[256];
        std::memcpy(inside, psprecomp::aot_host(m.ram, 0x089D6AF8u), 256u);
        const std::uint32_t counts = m.u32(query, 0);
        const std::uint32_t boxes = m.u32(query, 16);
        for (std::int32_t i = 0; i < static_cast<std::int32_t>(m.u32(counts, 0)); ++i) {
            bool in = false;
            if (m.s16(m.u32(query, 4) + static_cast<std::uint32_t>(i) * 36u, 32) != 0) {
                const std::uint32_t box = boxes + static_cast<std::uint32_t>(i) * 16u;
                in = m.f32(box, 0) <= px && m.f32(box, 4) <= pz && !(m.f32(box, 8) < px) && !(m.f32(box, 12) < pz);
            }
            inside[i] = in ? 1u : 0u;
        }
        for (std::int32_t j = 0; j < static_cast<std::int32_t>(m.u32(counts, 4)); ++j) {
            const std::uint32_t face = m.u32(query, 8) + static_cast<std::uint32_t>(j) * 16u;
            if (inside[m.u8(face, 12)] == 0u) continue;
            if (probe_face(m, face, m.u32(query, 12), px, py, pz, best)) found = j;
        }
    } else {
        for (std::int32_t j = 0; j < static_cast<std::int32_t>(m.u32(m.u32(query, 0), 4)); ++j) {
            const std::uint32_t face = m.u32(query, 8) + static_cast<std::uint32_t>(j) * 16u;
            if (m.s16(m.u32(query, 4) + m.u8(face, 12) * 36u, 32) == 0) continue;
            if (probe_face(m, face, m.u32(query, 12), px, py, pz, best)) found = j;
        }
    }
    r.v0 = static_cast<std::uint32_t>(found);
    r.best = best;
    return r;
}

inline void put(AllegrexContext &ctx, const ProbeResult &r) {
    if (r.loaded) {
        hot::scalar<19u>(ctx) = std::bit_cast<float>(r.point[0]);
        hot::scalar<51u>(ctx) = std::bit_cast<float>(r.point[1]);
        hot::scalar<83u>(ctx) = std::bit_cast<float>(r.point[2]);
        hot::scalar<115u>(ctx) = r.best;
    }
    ctx.gpr[2] = r.v0;
    ctx.pc = ctx.gpr[31];
}

// ---- 0x088976E4, the ground height ---------------------------------------------------------------------

// 0x0889D994: where (x, z) falls in the face's triangle (or the quad's other half), as weights: the three
// signed corner areas and the total, written to a2's four floats. Returns 1 or 2 for the half, 0 for neither.
[[gnu::always_inline]] inline std::uint32_t face_weights(const Memory &m, std::uint32_t face, std::uint32_t vertices,
                                                         float x, float z, float (&w)[4]) {
    const std::uint32_t g9 = m.u32(face, 8), g10 = m.u32(face, 12);
    const auto vx = [&](std::uint32_t i) { return m.f32((i << 4u) + vertices, 0); };
    const auto vz = [&](std::uint32_t i) { return m.f32((i << 4u) + vertices, 8); };
    float ax = vx(g9 & 0xFFFFu), az = vz(g9 & 0xFFFFu);
    float bx = vx(g9 >> 16u), bz = vz(g9 >> 16u);
    float cx = vx(g10 & 0xFFFFu), cz = vz(g10 & 0xFFFFu);
    std::uint32_t fourth = g10 >> 16u;
    for (std::uint32_t half = 1u;; ++half) {
        const float e0 = area(x, ax, bx, z, az, bz);
        if (!(0.0f < e0)) {
            const float e1 = area(x, bx, cx, z, bz, cz);
            if (!(0.0f < e1)) {
                const float e2 = area(x, cx, ax, z, cz, az);
                if (!(0.0f < e2)) {
                    // From here on, the registers the point was read from hold the second corner.
                    x = bx, z = bz;
                    const float whole = area(bx, cx, ax, bz, cz, az);
                    if (!(0.0f <= whole)) {
                        w[0] = e0, w[1] = e1, w[2] = e2, w[3] = whole;
                        return half;
                    }
                }
            }
        }
        if (fourth == 0xFFFFu) return 0u;
        // The quad's other half: C, the fourth corner, A.
        const float old_ax = ax, old_az = az;
        ax = cx, az = cz;
        bx = vx(fourth), bz = vz(fourth);
        cx = old_ax, cz = old_az;
        fourth = 0xFFFFu;
    }
}

// 0x08899968 with a2 = 0: the face's height under (x, z). Returns v0 = 0 or 1; the height is only written for 1.
[[gnu::always_inline]] inline std::uint32_t face_height(const Memory &m, std::uint32_t stage, std::uint32_t face,
                                                        float x, float z, float &height) {
    if (collision::queries_off(m, stage)) {
        height = std::bit_cast<float>(0xC2C80000u);   // -100
        return 1u;
    }
    const std::uint32_t vertices = m.u32(stage, 8);
    float w[4];
    const std::uint32_t half = face_weights(m, face, vertices, x, z, w);
    if (half != 1u && half != 2u) return 0u;
    const auto y = [&](std::int32_t offset) {
        return m.f32(m.u32(stage, 8) + (static_cast<std::uint32_t>(m.s16(face, offset)) << 4u), 4);
    };
    // First half: C (+12) w0 + A (+8) w1 + B (+10) w2. Second half: A (+8) w0 + C (+12) w1 + D (+14) w2.
    const float y0 = half == 1u ? y(12) : y(8), y1 = half == 1u ? y(8) : y(12), y2 = half == 1u ? y(10) : y(14);
    height = ((psprecomp::psprecomp_mul_s(y0, w[0]) + psprecomp::psprecomp_mul_s(y1, w[1])) +
              psprecomp::psprecomp_mul_s(y2, w[2])) / w[3];
    return 1u;
}

// 0x0885BE40: is the point inside the box's x and z ranges (min at +0 / +8, max at +12 / +20).
[[gnu::always_inline]] inline bool in_box(const Memory &m, std::uint32_t box, float x, float z) {
    if (x < m.f32(box, 0)) return false;
    if (!(x <= m.f32(box, 12))) return false;
    if (z < m.f32(box, 8)) return false;
    return z <= m.f32(box, 20);
}

// 0x0889877C: does the face's material (by number) count for queries.
[[gnu::always_inline]] inline bool material_ok(const Memory &m, std::uint32_t stage, std::uint32_t material) {
    const std::uint32_t materials = m.u32(stage, 112);
    if (materials == 0u) return false;
    if (static_cast<std::int32_t>(material) < 0) return false;
    if (!(static_cast<std::int32_t>(material) < static_cast<std::int32_t>(m.u32(m.u32(stage, 88), 20)))) return false;
    return (m.s16(materials + material * 76u, 36) & 1) != 0;
}

// What 0x08899D14 leaves behind: the height (f0), v0, and the last point it put in C430.
struct Height {
    float best;
    std::uint32_t v0;
    bool loaded;
    std::uint32_t point[3];
};

// 0x08899D14(a0 = stage, a1 = hit record or 0, a2 = point, a3 = which of a cell's six face lists, t0 = grid
// (0-2), t1 = mask, t2 = value a face's first word must have under the mask). The point is passed as bits,
// since the game reads them as is. `frame` is its sp; helpers it calls return addresses inside it as v0.
// Looks at every grid cell within 1e-4 of the point in x and z whose box contains it, and the solid faces of
// the chosen lists that pass the mask. Returns the highest height at or below the point's y.
[[gnu::always_inline]] inline void height_query(const Memory &m, std::uint32_t stage, std::uint32_t record,
                                                const std::uint32_t (&pbits)[3], std::uint32_t lists, std::uint32_t grid,
                                                std::uint32_t mask, std::uint32_t wanted, std::uint32_t frame,
                                                Height &h) {
    float best = hot::flip(m.f32(0x089D0000u, -21784));
    h.v0 = 0u;
    std::int32_t best_face = -1;
    std::uint32_t best_list = 0u;
    float last = 0.0f;   // frame +0: the height the face test wrote last
    const std::uint32_t size = m.u32(stage, 4);
    const float px = std::bit_cast<float>(pbits[0]), py = std::bit_cast<float>(pbits[1]),
                pz = std::bit_cast<float>(pbits[2]);
    if (size != 0u && grid < 3u) {
        const float epsilon = std::bit_cast<float>(0x38D1B717u);   // 1e-4
        const V3 origin = m.v3(stage, 216), cell = m.v3(stage, 228);
        const float lo_x = collision::clamp_cell(((px - epsilon) - origin.x) / cell.x,
                                                 static_cast<float>(static_cast<std::int32_t>(m.u32(size, 4) - 1u)));
        const float lo_z = collision::clamp_cell(((pz - epsilon) - origin.z) / cell.z,
                                                 static_cast<float>(static_cast<std::int32_t>(m.u32(size, 12) - 1u)));
        const float hi_x = collision::clamp_cell(((px + epsilon) - origin.x) / cell.x,
                                                 static_cast<float>(static_cast<std::int32_t>(m.u32(size, 4) - 1u)));
        const float hi_z = collision::clamp_cell(((pz + epsilon) - origin.z) / cell.z,
                                                 static_cast<float>(static_cast<std::int32_t>(m.u32(size, 12) - 1u)));
        h.v0 = frame + 16u;   // 0x089A3590's v0, where the high corner sits in the frame
        const AllegrexContext convert{};
        const auto word = [&convert](float v) { return static_cast<std::int32_t>(convert.fpu_float_to_word_ct<1u>(v)); };
        const std::int32_t lo_xi = word(lo_x), lo_zi = word(lo_z), hi_xi = word(hi_x), hi_zi = word(hi_z);
        const std::int32_t x0 = lo_x < hi_x ? lo_xi : hi_xi, x1 = lo_x < hi_x ? hi_xi : lo_xi;
        const std::int32_t z0 = lo_z < hi_z ? lo_zi : hi_zi, z1 = lo_z < hi_z ? hi_zi : lo_zi;
        const std::uint32_t across = m.u32(size, 12);
        if (!(x1 < x0)) {
            const std::uint32_t cells = m.u32(stage + grid * 4u, 24), boxes = m.u32(stage, 32);
            const std::uint32_t faces = m.u32(stage, 20), lists_at = m.u32(stage, 36);
            std::uint32_t row = static_cast<std::uint32_t>(static_cast<std::int32_t>(across) * x0);
            for (std::int32_t x = x0;; ++x, row += across) {
                if (!(z1 < z0)) {
                    for (std::int32_t z = z0;; ++z) {
                        const std::uint32_t index = row + static_cast<std::uint32_t>(z);
                        h.loaded = true;
                        for (int i = 0; i < 3; ++i) h.point[i] = pbits[i];
                        const bool in = in_box(m, boxes + index * 72u, px, pz);
                        h.v0 = in ? 1u : 0u;
                        if (in) {
                            for (std::uint32_t list = 0u; list < 6u; ++list) {
                                if ((lists & (1u << list)) == 0u) continue;
                                const std::uint32_t at = cells + index * 72u + list * 8u;
                                const std::int32_t count = static_cast<std::int32_t>(m.u32(at, 28));
                                if (count <= 0) continue;
                                std::uint32_t entry = lists_at + m.u32(at, 24) * 2u;
                                for (std::int32_t k = 0; k < count; ++k, entry += 2u) {
                                    const std::int32_t number = m.s16(entry, 0);
                                    const std::uint32_t face = faces + static_cast<std::uint32_t>(number) * 24u;
                                    const bool ok = material_ok(m, stage, m.u8(face, 0));
                                    h.v0 = ok ? 1u : 0u;
                                    if (!ok) continue;
                                    if ((m.u32(face, 0) & mask) != wanted) continue;
                                    float y;
                                    h.v0 = face_height(m, stage, face, px, pz, y);
                                    if (h.v0 == 0u) continue;
                                    last = y;
                                    if (!(y <= py)) continue;
                                    if (y <= best) continue;
                                    best = y;
                                    best_list = list;
                                    best_face = number;
                                }
                            }
                        }
                        if (z1 < z + 1) break;
                    }
                }
                if (x1 < x + 1) break;
            }
        }
    }
    if (best_face >= 0 && record != 0u) {
        m.w32(record, 12, pbits[0]), m.w32(record, 16, pbits[1]), m.w32(record, 20, pbits[2]);
        h.v0 = record + 12u;   // 0x089A34C0's v0
        m.wf(record, 16, last);
        m.w16(record, 8, best_list);
        m.wf(record, 4, py - last);
        collision::write_hit(m, stage, record, m.u32(stage, 20) + static_cast<std::uint32_t>(best_face) * 24u,
                             static_cast<std::uint32_t>(best_face));
    }
    h.best = best;
}

struct GroundResult {
    std::uint32_t v0;
    float f0;
    bool loaded;
    std::uint32_t point[3];
};

// 0x088976E4(a0 = stage, a1 = hit record or 0, a2 = point, a3 = lists, t0 = grid, t1 = mask, t2 = value).
// `sp` is the caller's.
[[gnu::always_inline]] inline GroundResult ground_height(const Memory &m, std::uint32_t stage, std::uint32_t record,
                                                  std::uint32_t point, std::uint32_t lists, std::uint32_t grid,
                                                  std::uint32_t mask, std::uint32_t wanted, std::uint32_t sp) {
    GroundResult r{record, std::bit_cast<float>(0xC2C80000u), false, {}};
    if (collision::queries_off(m, stage)) {
        if (record != 0u)
            for (std::uint32_t i = 0; i < 48u; i += 4u) m.w32(record, static_cast<std::int32_t>(i), 0u);
        return r;   // -100; v0 is the record (0x08935828's v0, or the record itself if it's 0)
    }
    const std::uint32_t frame = sp - 96u;   // 0x088976E4's frame; 0x08899D14's sits below it
    Height h{0.0f, 0u, false, {}};
    const std::uint32_t at[3]{m.u32(point, 0), m.u32(point, 4), m.u32(point, 8)};
    height_query(m, stage, record, at, lists, grid, mask, wanted, frame - 144u, h);
    // No face: try again from three points around it, using the game's table of 1 cm x/z offsets in its frame.
    // Each is offset + point (0x089A34F4, VADD.T with the offset as S), re-reading the point each time.
    static constexpr std::uint32_t kAround[3][3]{{0xBBA3D70Au, 0u, 0x3C0DE3BDu},
                                                 {0xBBA3D70Au, 0u, 0xBC0DE3BDu},
                                                 {0x3C23D70Au, 0u, 0u}};
    for (int i = 0; i < 3 && h.best == hot::flip(m.f32(0x089D0000u, -21784)); ++i) {
        std::uint32_t moved[3];
        for (int k = 0; k < 3; ++k)
            moved[k] = std::bit_cast<std::uint32_t>(std::bit_cast<float>(kAround[i][k]) + m.f32(point, 4 * k));
        height_query(m, stage, record, moved, lists, grid, mask, wanted, frame - 144u, h);
    }
    r.v0 = h.v0;
    r.f0 = h.best;
    r.loaded = h.loaded;
    for (int k = 0; k < 3; ++k) r.point[k] = h.point[k];
    return r;
}

inline void put(AllegrexContext &ctx, const GroundResult &r) {
    if (r.loaded) {
        hot::scalar<19u>(ctx) = std::bit_cast<float>(r.point[0]);
        hot::scalar<51u>(ctx) = std::bit_cast<float>(r.point[1]);
        hot::scalar<83u>(ctx) = std::bit_cast<float>(r.point[2]);
    }
    ctx.gpr[2] = r.v0;
    ctx.fpr[0] = r.f0;
    ctx.pc = ctx.gpr[31];
}

}  // namespace ground

// 0x08896CBC entered at its start.
inline bool native_08896CBC(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    using namespace ground;
    if (!natives_on() || !ctx.vfpu_prefixes_default())
        return false;
    const Memory m{memory.ram_base()};
    const std::uint32_t query = ctx.gpr[4], point = ctx.gpr[5];
    if (!probe_covered(m, query)) return false;
    put(ctx, probe(m, query, point));
    return true;
}

// 0x088976E4 entered at its start.
inline bool native_088976E4(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    using namespace ground;
    if (!natives_on() || !ctx.vfpu_prefixes_default())
        return false;
    const Memory m{memory.ram_base()};
    put(ctx, ground_height(m, ctx.gpr[4], ctx.gpr[5], ctx.gpr[6], ctx.gpr[7], ctx.gpr[8], ctx.gpr[9], ctx.gpr[10],
                           ctx.gpr[29]));
    return true;
}

}  // namespace d012
