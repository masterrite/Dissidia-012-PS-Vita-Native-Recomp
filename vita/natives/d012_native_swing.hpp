// Swing bones by hand: 0x0880EA20 and its subtree. REWRITE_0880EA20.md describes what it does.
//
// Everything is computed the way the generated code does it (VFPU through d012_vfpu_local.hpp, FPU mul.s
// through psprecomp_mul_s), but vectors the game's helpers pass through the stack stay in locals. What the
// function writes into its own frame, below the caller's stack pointer, is dead at return and isn't written.
#pragma once
#include "d012_natives_switch.hpp"


#include "d012_native_model.hpp"
#include "d012_vfpu_local.hpp"

#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace d012 {

namespace swing {

using vf::File;

// Guest memory, addressed like the generated code does.
struct Mem {
    std::uint8_t *ram;
    [[gnu::always_inline]] std::uint8_t *at(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_host(ram, b) + o; }
    [[nodiscard]] std::uint32_t u8(std::uint32_t b, std::int32_t o) const { return *at(b, o); }
    [[nodiscard]] std::uint32_t u16(std::uint32_t b, std::int32_t o) const {
        std::uint16_t v;
        std::memcpy(&v, at(b, o), 2u);
        return v;
    }
    [[nodiscard]] std::int32_t s16(std::uint32_t b, std::int32_t o) const { return static_cast<std::int16_t>(u16(b, o)); }
    [[nodiscard]] std::uint32_t u32(std::uint32_t b, std::int32_t o) const {
        std::uint32_t v;
        std::memcpy(&v, at(b, o), 4u);
        return v;
    }
    [[nodiscard]] float f32(std::uint32_t b, std::int32_t o) const {
        float v;
        std::memcpy(&v, at(b, o), 4u);
        return v;
    }
    void w8(std::uint32_t b, std::int32_t o, std::uint32_t v) const { *at(b, o) = static_cast<std::uint8_t>(v); }
    void w16(std::uint32_t b, std::int32_t o, std::uint32_t v) const {
        const auto h = static_cast<std::uint16_t>(v);
        std::memcpy(at(b, o), &h, 2u);
    }
    void w32(std::uint32_t b, std::int32_t o, std::uint32_t v) const { std::memcpy(at(b, o), &v, 4u); }
    void wf(std::uint32_t b, std::int32_t o, float v) const { std::memcpy(at(b, o), &v, 4u); }
    void read(std::uint32_t address, std::uint8_t *to, std::uint32_t bytes) const { std::memcpy(to, at(address, 0), bytes); }
    void write(std::uint32_t address, const std::uint8_t *from, std::uint32_t bytes) const {
        std::memcpy(at(address, 0), from, bytes);
    }
};

[[gnu::always_inline]] inline void load4(const Mem &m, std::uint32_t at, float *v) {
    for (int i = 0; i < 4; ++i) v[i] = m.f32(at, 4 * i);
}
[[gnu::always_inline]] inline void store4(const Mem &m, std::uint32_t at, const float *v) {
    for (int i = 0; i < 4; ++i) m.wf(at, 4 * i, v[i]);
}
[[gnu::always_inline]] inline void load16(const Mem &m, std::uint32_t at, float *v) {
    for (int i = 0; i < 16; ++i) v[i] = m.f32(at, 4 * i);
}

// 0x089A38E0: out = a - b (C010 = a, C020 = b, C000 = C010 - C020).
[[gnu::always_inline]] inline void sub4(File &shared, float *out, const float *a, const float *b) {
    vf::File &f = shared;
    vf::put<1u, 4u>(f, a);
    vf::put<2u, 4u>(f, b);
    float x[4], y[4], d[4];
    vf::get<1u, 4u>(f, x);
    vf::get<2u, 4u>(f, y);
    for (int i = 0; i < 4; ++i) d[i] = x[i] - y[i];
    vf::put<0u, 4u>(f, d);
    vf::get<0u, 4u>(f, out);
}

// 0x089A3BC8: out = a's xyz normalized (a zero vector stays zero, each lane clamped to [-1, 1]), w kept.
[[gnu::always_inline]] inline void normalize3(File &shared, float *out, const float *a) {
    vf::File &f = shared;
    vf::put<0u, 4u>(f, a);
    vf::vdot<1u, 0u, 0u, 3u>(f);
    vf::s<33u>(f) = 0.0f;
    vf::vcmp<1u, 1u, 1u, 8u>(f);
    vf::s<1u>(f) = psprecomp::psp_maths::vrsq(vf::s<1u>(f));
    vf::vcmov<1u, 33u, 1u, 0u, false>(f);
    vf::vscl<0u, 0u, 1u, 3u, 0x83Fu>(f);
    vf::get<0u, 4u>(f, out);
}

// 0x089A3F68: out = the 3x3 part of the matrix at m3 (three rows of four) times v's xyz; out's w is C000's w.
[[gnu::always_inline]] inline void transform3(File &shared, float *out, const float *m3, const float *v) {
    vf::File &f = shared;
    vf::put<4u, 4u>(f, m3);
    vf::put<5u, 4u>(f, m3 + 4);
    vf::put<6u, 4u>(f, m3 + 8);
    vf::put<8u, 4u>(f, v);
    vf::s<96u>(f) = vf::s<104u>(f);
    vf::vtfm<0u, 36u, 8u, 3u, 3u, 3u>(f);
    vf::get<0u, 4u>(f, out);
}

// 0x089A3F40: out = the 4x4 matrix at m4 times v.
[[gnu::always_inline]] inline void transform4(File &shared, float *out, const float *m4, const float *v) {
    vf::File &f = shared;
    vf::put<4u, 4u>(f, m4);
    vf::put<5u, 4u>(f, m4 + 4);
    vf::put<6u, 4u>(f, m4 + 8);
    vf::put<7u, 4u>(f, m4 + 12);
    vf::put<8u, 4u>(f, v);
    vf::vtfm<0u, 36u, 8u, 4u, 4u, 4u>(f);
    vf::get<0u, 4u>(f, out);
}

// 0x089A3FB8: out = a * b, 4x4 (out may be a or b).
[[gnu::always_inline]] inline void multiply4(File &shared, float *out, const float *a, const float *b) {
    vf::File &f = shared;
    vf::put<4u, 4u>(f, a);
    vf::put<5u, 4u>(f, a + 4);
    vf::put<6u, 4u>(f, a + 8);
    vf::put<7u, 4u>(f, a + 12);
    vf::put<8u, 4u>(f, b);
    vf::put<9u, 4u>(f, b + 4);
    vf::put<10u, 4u>(f, b + 8);
    vf::put<11u, 4u>(f, b + 12);
    vf::vmmul<32u, 8u, 36u, 4u>(f);
    vf::get<0u, 4u>(f, out);
    vf::get<1u, 4u>(f, out + 4);
    vf::get<2u, 4u>(f, out + 8);
    vf::get<3u, 4u>(f, out + 12);
}

// 0x089A3B30: out = a x b over xyz (C000's w kept, S300 zeroed first).
[[gnu::always_inline]] inline void cross(File &shared, float *out, const float *a, const float *b) {
    vf::File &f = shared;
    vf::put<1u, 4u>(f, a);
    vf::put<2u, 4u>(f, b);
    vf::s<96u>(f) = 0.0f;
    vf::vcrsp<0u, 1u, 2u>(f);
    vf::get<0u, 4u>(f, out);
}

// 0x089A47A4 / 0x089A46DC: sin and cos of an angle in radians, via S000 and S200.
[[gnu::always_inline]] inline float sine(File &shared, float x) {
    vf::File &f = shared;
    vf::s<0u>(f) = x;
    vf::s<32u>(f) = std::bit_cast<float>(0x3F22F983u);
    vf::s<0u>(f) = vf::s<0u>(f) * vf::s<32u>(f);
    vf::s<0u>(f) = psprecomp::psp_maths::vsin(vf::s<0u>(f));
    return vf::s<0u>(f);
}
[[gnu::always_inline]] inline float cosine(File &shared, float x) {
    vf::File &f = shared;
    vf::s<0u>(f) = x;
    vf::s<32u>(f) = std::bit_cast<float>(0x3F22F983u);
    vf::s<0u>(f) = vf::s<0u>(f) * vf::s<32u>(f);
    vf::s<0u>(f) = psprecomp::psp_maths::vcos(vf::s<0u>(f));
    return vf::s<0u>(f);
}

// 0x089A38A8: out = a + b (C010, C020, C000).
[[gnu::always_inline]] inline void add4(File &shared, float *out, const float *a, const float *b) {
    vf::File &f = shared;
    vf::put<1u, 4u>(f, a);
    vf::put<2u, 4u>(f, b);
    float x[4], y[4], d[4];
    vf::get<1u, 4u>(f, x);
    vf::get<2u, 4u>(f, y);
    for (int i = 0; i < 4; ++i) d[i] = x[i] + y[i];
    vf::put<0u, 4u>(f, d);
    vf::get<0u, 4u>(f, out);
}

// 0x089A3A44: out = a * k (S010 = k, C000 = a, vscl.q).
[[gnu::always_inline]] inline void scale4(File &shared, float *out, const float *a, float k) {
    vf::File &f = shared;
    vf::s<1u>(f) = k;
    vf::put<0u, 4u>(f, a);
    vf::vscl<0u, 0u, 1u, 4u>(f);
    vf::get<0u, 4u>(f, out);
}

// 0x089A3B50: are a and b equal in all four lanes (vcmp.q EQ, the "all" bit).
[[gnu::always_inline]] inline bool equal4(File &shared, const float *a, const float *b) {
    vf::File &f = shared;
    vf::put<0u, 4u>(f, a);
    vf::put<1u, 4u>(f, b);
    vf::vcmp<0u, 1u, 4u, 1u>(f);
    return ((f.cc >> 5u) & 1u) != 0u;
}

// 0x089A3C18: distance between a and b over xyz.
[[gnu::always_inline]] inline float distance(File &shared, const float *a, const float *b) {
    vf::File &f = shared;
    vf::put<0u, 4u>(f, a);
    vf::put<1u, 4u>(f, b);
    float x[4], y[4], d[4];
    vf::get<0u, 3u>(f, x);
    vf::get<1u, 3u>(f, y);
    for (int i = 0; i < 3; ++i) d[i] = x[i] - y[i];
    vf::put<0u, 3u>(f, d);
    vf::vdot<1u, 0u, 0u, 3u>(f);
    vf::s<1u>(f) = psprecomp::psp_maths::vsqrt(vf::s<1u>(f));
    return vf::s<1u>(f);
}

// 0x089A3B10: dot product of a and b over xyz, via S000.
[[gnu::always_inline]] inline float dot3(File &shared, const float *a, const float *b) {
    vf::File &f = shared;
    vf::put<1u, 4u>(f, a);
    vf::put<2u, 4u>(f, b);
    vf::vdot<0u, 1u, 2u, 3u>(f);
    return vf::s<0u>(f);
}

// 0x0880BF5C: where x falls along segment a-b, as a fraction in [0, 1] (0 at a, 1 at b, 0 for a zero-length
// segment). *condition gets the FPU condition bit; the first two returns leave it unchanged.
inline float along(File &shared, const float *a, const float *b, const float *x, bool *condition) {
    vf::File &f = shared;
    if (equal4(f, x, a)) return 0.0f;
    if (equal4(f, x, b)) return 1.0f;
    const float length = distance(f, a, b);
    *condition = length == 0.0f;
    if (*condition) return 0.0f;
    float xa[4], ba[4];
    sub4(f, xa, x, a);
    sub4(f, ba, b, a);
    const float r = dot3(f, xa, ba) / psprecomp::psprecomp_mul_s(length, length);
    *condition = r < 0.0f;
    if (*condition) return 0.0f;
    *condition = r <= 1.0f;
    return *condition ? r : 1.0f;
}

// The length constraint 0x0880EA20 applies repeatedly: put the node at its length from the parent, w = 1.
[[gnu::always_inline]] inline void constrain(File &f, float *pos, const float *par, float length) {
    float d[4];
    sub4(f, d, pos, par);
    normalize3(f, d, d);
    scale4(f, d, d, length);
    add4(f, pos, d, par);
    pos[3] = 1.0f;
}

inline float angle(File &f, const Mem &m, const float *a, const float *b, bool *condition);

// The VFPU sequence that 0x0880D370, 0x0880CEB4 and 0x0880BEC0 inline: normalize v (xyz clamped to [-1, 1],
// w kept) and return its length.
[[gnu::always_inline]] inline float normalize_measured(File &f, float *v) {
    vf::put<0u, 4u>(f, v);
    vf::vdot<1u, 0u, 0u, 3u>(f);
    vf::s<33u>(f) = 0.0f;
    vf::vcmp<1u, 0u, 1u, 8u>(f);
    vf::s<1u>(f) = psprecomp::psp_maths::vsqrt(vf::s<1u>(f));
    const float length = vf::s<1u>(f);
    vf::s<1u>(f) = psprecomp::psp_maths::vrcp(vf::s<1u>(f));
    vf::vcmov<1u, 33u, 1u, 0u, false>(f);
    vf::vscl<0u, 0u, 1u, 3u, 0x83Fu>(f);
    vf::get<0u, 4u>(f, v);
    return length;
}

// 0x089A47CC: sqrt, computed as fabs(sqrt), via S000.
[[gnu::always_inline]] inline float root(File &shared, float x) {
    vf::File &f = shared;
    vf::s<0u>(f) = x;
    vf::s<0u>(f) = psprecomp::psp_maths::vsqrt(vf::s<0u>(f));
    return vf::s<0u>(f);
}

// 0x08868C14: out = a + direction * dot(x - a, direction).
[[gnu::always_inline]] inline void project(File &shared, float *out, const float *a, const float *x, const float *direction) {
    vf::File &f = shared;
    float d[4], s[4];
    sub4(f, d, x, a);
    scale4(f, s, direction, dot3(f, d, direction));
    add4(f, out, a, s);
}

// 0x0880CEB4: where a segment of `length` from `from` touches the sphere (`centre`, `radius`), on the side
// facing `earlier`; w = 1.
inline void tangent(File &shared, float *out, const float *from, const float *earlier, const float *centre,
                    float length, float radius, bool *condition) {
    vf::File &f = shared;
    using psprecomp::psprecomp_mul_s;
    float v[4];
    sub4(f, v, centre, from);
    const float D = normalize_measured(f, v);
    float along_v, across = radius;
    const float x = root(f, psprecomp_mul_s(D, D) - psprecomp_mul_s(across, across));
    *condition = x <= length;
    if (*condition) {
        along_v = psprecomp_mul_s(x, x) / D;
        across = psprecomp_mul_s(x, across) / D;
    } else {
        // 0x0880CE88
        along_v = ((psprecomp_mul_s(length, length) - psprecomp_mul_s(radius, radius)) + psprecomp_mul_s(D, D)) /
                  psprecomp_mul_s(D, 2.0f);
        float h = psprecomp_mul_s(length, length) - psprecomp_mul_s(along_v, along_v);
        *condition = h <= 0.0f;
        if (*condition) h = 0.0f;
        across = root(f, h);
    }
    float b[4], q[4], n[4], o[4];
    scale4(f, b, v, along_v);
    add4(f, b, b, from);
    project(f, q, earlier, b, v);  // 0x08868C14(earlier, b, v)
    sub4(f, n, q, b);
    normalize_measured(f, n);  // 0x0880BEC0
    scale4(f, o, n, across);
    add4(f, out, o, b);
    out[3] = 1.0f;
}

// 0x0880D370: keeps the node out of the character's body capsules. There are C+24 of them at C+28 (20 bytes
// each: bone id at +0, radius at +16), with centres at C+48 (16 bytes each); only capsules whose bone is one
// of the two in the node's definition (+2, +4) count. For each, it finds the closest point on the
// parent-node segment to the centre (and the same fraction along the previous segment). If the capsule
// reaches it, the node is pushed out: along the tangent from the parent if the parent is outside the capsule,
// or with 0x08868C14 if it's inside (unless the node has no partner at +340, or its bend is within 90 degrees'
// worth of the limit). Then it's put back at its length.
inline bool body_local(File &shared, const Mem &m, std::uint32_t controller, std::uint32_t node, const float *par,
                       bool *condition) {
    vf::File &f = shared;
    using psprecomp::psprecomp_mul_s;
    const std::int32_t count = static_cast<std::int32_t>(m.u32(controller, 24));
    if (count <= 0) return true;
    const std::uint32_t definition = m.u32(node, 344);
    const std::int32_t bone_a = m.s16(definition, 2), bone_b = m.s16(definition, 4);
    const std::uint32_t capsules = m.u32(controller, 28), centres = m.u32(controller, 48);
    float prev[4], pprev[4];
    load4(m, node + 224u, prev);
    load4(m, node + 240u, pprev);
    for (std::int32_t i = 0; i < count; ++i) {
        const std::uint32_t capsule = capsules + 20u * static_cast<std::uint32_t>(i);
        const std::int32_t bone = m.s16(capsule, 0);
        if (bone_a != bone && bone_b != bone) continue;
        float pos[4], centre[4], seg[4], d[4], closest[4], e[4], earlier[4];
        load4(m, node, pos);
        load4(m, centres + 16u * static_cast<std::uint32_t>(i), centre);
        const float t = along(f, par, pos, centre, condition);
        sub4(f, seg, pos, par);
        scale4(f, d, seg, t);
        add4(f, closest, par, d);
        sub4(f, e, prev, pprev);
        scale4(f, e, e, t);
        add4(f, earlier, pprev, e);
        const float radius = m.f32(capsule, 16);
        const float gap = distance(f, centre, closest);
        *condition = radius <= gap;
        if (*condition) continue;
        const float length = m.f32(node, 352);
        float out[4];
        sub4(f, out, par, centre);
        const float inside = normalize_measured(f, out);
        *condition = radius <= inside;
        if (!*condition) {
            // The parent is inside the capsule.
            if (m.s16(node, 340) == -1) continue;
            const float bend = angle(f, m, out, seg, condition);
            const float limit = psprecomp_mul_s(m.f32(0x089C0000u, 27984) / 180.0f, 90.0f);
            *condition = bend <= limit;
            if (*condition) continue;
            project(f, pos, pos, par, out);
            constrain(f, pos, par, length);
            store4(m, node, pos);
            continue;
        }
        float touch[4], dir[4], q[4], w[4];
        tangent(f, touch, par, earlier, centre, length, radius, condition);
        sub4(f, dir, touch, centre);
        normalize3(f, dir, dir);
        project(f, q, closest, touch, dir);
        const float shift = distance(f, closest, touch);
        sub4(f, w, q, touch);
        normalize3(f, w, w);
        scale4(f, w, w, psprecomp_mul_s(shift, 1.0f - m.f32(m.u32(node, 348), 20)));
        add4(f, pos, w, touch);
        constrain(f, pos, par, m.f32(node, 352));
        store4(m, node, pos);
    }
    return true;
}

// body_local() with the parent's position read from guest memory, the way 0x0880D370 takes it.
inline bool body(File &f, const Mem &m, std::uint32_t controller, std::uint32_t node, std::uint32_t parent,
                 bool *condition) {
    float par[4];
    load4(m, parent, par);
    return body_local(f, m, controller, node, par, condition);
}

// 0x08867FEC: the angle between a and b, like native_08867FEC in d012_hot_natives.hpp but on the local file.
// Both are normalized into its frame, then the dot product gives 0, pi or the VFPU's arc cosine. Returns the
// angle; *condition gets the FPU condition bit it leaves.
inline float angle(File &shared, const Mem &m, const float *a, const float *b, bool *condition) {
    vf::File &f = shared;
    float na[4], nb[4];
    const auto normalize = [&](const float *from, float *to) {
        vf::put<0u, 4u>(f, from);
        vf::vdot<1u, 0u, 0u, 3u>(f);
        vf::s<33u>(f) = 0.0f;
        vf::vcmp<1u, 1u, 1u, 8u>(f);
        vf::s<1u>(f) = psprecomp::psp_maths::vrsq(vf::s<1u>(f));
        vf::vcmov<1u, 33u, 1u, 0u, false>(f);
        vf::vscl<0u, 0u, 1u, 3u, 0x83Fu>(f);
        vf::get<0u, 4u>(f, to);
    };
    normalize(a, na);
    normalize(b, nb);
    vf::put<1u, 4u>(f, na);
    vf::put<2u, 4u>(f, nb);
    vf::vdot<0u, 1u, 2u, 3u>(f);
    const float dot = vf::s<0u>(f);
    if (!(dot < 1.0f)) {
        *condition = false;
        return 0.0f;
    }
    if (dot <= -1.0f) {
        *condition = true;
        return m.f32(0x089D0000u, -27544);  // pi
    }
    *condition = false;
    auto &s0 = vf::s<0u>(f);
    s0 = dot;
    vf::s<32u>(f) = std::bit_cast<float>(0x3F3504F3u);  // 1/sqrt(2)
    vf::s<64u>(f) = std::bit_cast<float>(0x3FC90FDBu);  // pi/2
    const bool small = std::fabs(s0) < vf::s<32u>(f);    // vcmp.s LT on |S000|
    f.cc = (f.cc & ~0x31u) | (small ? 0x31u : 0u);
    vf::s<96u>(f) = s0 * s0;
    {
        const float v = s0;
        vf::s<32u>(f) = v > 0.0f ? 1.0f : (v < 0.0f ? -1.0f : 0.0f);  // vsgn
    }
    if (small) {
        s0 = psprecomp::psp_maths::vasin(s0);
    } else {
        auto &s96 = vf::s<96u>(f);
        s96 = psprecomp::vfpu_saturate_0_1(vf::vocp(s96));
        s96 = psprecomp::psp_maths::vsqrt(s96);
        s96 = psprecomp::psp_maths::vasin(s96);
        s0 = vf::vocp(s96);
        s0 = s0 * vf::s<32u>(f);
    }
    s0 = vf::vocp(s0);
    s0 = s0 * vf::s<64u>(f);
    return s0;
}

// 0x089A405C: out = the rigid inverse of the 4x4 at m (3x3 transposed, translation -R^T t, w kept).
[[gnu::always_inline]] inline void inverse_rigid(File &shared, float *out, const float *m) {
    vf::File &f = shared;
    vf::put<4u, 4u>(f, m);
    vf::put<5u, 4u>(f, m + 4);
    vf::put<6u, 4u>(f, m + 8);
    vf::put<0u, 4u>(f, m + 12);
    const float zero[4]{};
    vf::put<7u, 3u>(f, zero);
    vf::vtfm<1u, 4u, 0u, 3u, 3u, 3u>(f);
    vf::get<36u, 4u>(f, out);
    vf::get<37u, 4u>(f, out + 4);
    float t[4], d[4];
    vf::get<1u, 3u>(f, t);
    for (int i = 0; i < 3; ++i) d[i] = -t[i];
    vf::put<0u, 3u>(f, d);
    vf::get<38u, 4u>(f, out + 8);
    vf::get<0u, 4u>(f, out + 12);
}

// 0x089A40C8 (Z) / 0x089A4124 (Y): rotation by `radians` about one axis, times the 4x4 at `by` (always given
// here).
template <bool AboutY>
inline void rotation(File &shared, float *out, float radians, const float *by) {
    vf::File &f = shared;
    vf::s<4u>(f) = radians;
    vf::s<36u>(f) = std::bit_cast<float>(0x3F22F983u);
    vf::s<4u>(f) = vf::s<4u>(f) * vf::s<36u>(f);
    const float x = vf::s<4u>(f);
    const float sine = psprecomp::psp_maths::vsin(x), cosine = psprecomp::psp_maths::vcos(x);
    const float negative = std::bit_cast<float>(std::bit_cast<std::uint32_t>(sine) ^ 0x80000000u);
    if constexpr (!AboutY) {
        const float r0[4]{cosine, sine, 0.0f, 0.0f}, r1[4]{negative, cosine, 0.0f, 0.0f};
        const float r2[4]{0.0f, 0.0f, 1.0f, 0.0f}, r3[4]{0.0f, 0.0f, 0.0f, 1.0f};
        vf::put<0u, 4u>(f, r0);
        vf::put<1u, 4u>(f, r1);
        vf::put<2u, 4u>(f, r2);
        vf::put<3u, 4u>(f, r3);
    } else {
        const float r0[4]{cosine, 0.0f, negative, 0.0f}, r1[4]{0.0f, 1.0f, 0.0f, 0.0f};
        const float r2[4]{sine, 0.0f, cosine, 0.0f}, r3[4]{0.0f, 0.0f, 0.0f, 1.0f};
        vf::put<0u, 4u>(f, r0);
        vf::put<1u, 4u>(f, r1);
        vf::put<2u, 4u>(f, r2);
        vf::put<3u, 4u>(f, r3);
    }
    vf::put<4u, 4u>(f, by);
    vf::put<5u, 4u>(f, by + 4);
    vf::put<6u, 4u>(f, by + 8);
    vf::put<7u, 4u>(f, by + 12);
    vf::vmmul<40u, 4u, 32u, 4u>(f);
    vf::get<8u, 4u>(f, out);
    vf::get<9u, 4u>(f, out + 4);
    vf::get<10u, 4u>(f, out + 8);
    vf::get<11u, 4u>(f, out + 12);
}

// 0x0886808C: signed angle from a to b, negative when a x b points away from `up` (its angle to `up` is over
// the limit at 0x089C9468, in degrees, times 90).
inline float signed_angle(File &shared, const Mem &m, const float *a, const float *b, const float *up, bool *condition) {
    vf::File &f = shared;
    float r = angle(f, m, a, b, condition);
    float c[4];
    cross(f, c, a, b);
    const float t = angle(f, m, c, up, condition);
    const float limit = psprecomp::psprecomp_mul_s(m.f32(0x089D0000u, -27544) / 180.0f, 90.0f);
    *condition = t <= limit;
    if (!*condition) r = -r;
    return r;
}

// 0x089941C0 (fmodf) for the values 0x0880C150 passes it. Returns false, leaving it to the generated code, if x isn't finite.
[[gnu::always_inline]] inline bool remainder_of(float x, float y, float *out) {
    if (!std::isfinite(x) || !std::isfinite(y) || y == 0.0f) return false;
    *out = std::fmod(x, y);
    return true;
}

// 0x0880C150: clamp a to whichever of lo and hi is nearer around the circle (a itself if it's inside).
inline bool clamp_angle(File &shared, const Mem &m, float a, float lo, float hi, float *out, bool *condition) {
    vf::File &f = shared;
    *condition = a < lo;
    if (!*condition) {
        *condition = a <= hi;
        if (*condition) { *out = a; return true; }
    }
    const float pi = m.f32(0x089C0000u, 27984);
    const auto wrap = [&](float d, float *w) {
        const float negative = -pi;
        *condition = negative < d;
        if (*condition) {
            *condition = pi <= d;
            if (!*condition) { *w = d; return true; }
        }
        const float two_pi = psprecomp::psprecomp_mul_s(pi, 2.0f);
        *condition = d <= 0.0f;
        float r;
        if (!*condition) {
            if (!remainder_of(pi + d, two_pi, &r)) return false;
            *w = r - pi;
        } else {
            if (!remainder_of(pi - d, two_pi, &r)) return false;
            *w = pi - r;
        }
        return true;
    };
    float to_lo, to_hi;
    if (!wrap(a - lo, &to_lo)) return false;
    if (!wrap(a - hi, &to_hi)) return false;
    const float near_lo = std::fabs(to_lo);  // 0x089A4500, via S000
    vf::s<0u>(f) = std::fabs(to_hi);
    *condition = near_lo < vf::s<0u>(f);
    *out = *condition ? lo : hi;
    return true;
}

// 0x0880C838: keep a node inside its definition's two angle ranges (+8/+12 about Z, +16/+20 about Y) in the
// frame of `matrix`, then at its length from the parent. Returns false without writing anything if fmodf
// would get a value that isn't finite.
inline bool limit_local(File &shared, const Mem &m, const float *par, std::uint32_t node, const float *M,
                        bool *condition) {
    vf::File &f = shared;
    const std::uint32_t definition = m.u32(node, 344);
    float inv[16], pos[4], v[4], t[4], R[16], by[16], a[4], up[4], up2[4];
    load4(m, node, pos);
    load16(m, 0x09AF8AC0u, by);
    load4(m, 0x09AF8AA0u, a);
    load4(m, 0x09AF8AB0u, up);
    load4(m, 0x09AF84E0u, up2);
    inverse_rigid(f, inv, M);
    sub4(f, v, pos, par);
    transform3(f, v, inv, v);
    t[0] = v[0]; t[1] = v[1]; t[2] = 0.0f; t[3] = 0.0f;
    float z = signed_angle(f, m, a, t, up, condition);
    float lo = m.f32(definition, 8), hi = m.f32(definition, 12);
    *condition = z < lo;
    if (*condition || !(*condition = z <= hi)) {
        float c;
        if (!clamp_angle(f, m, z, lo, hi, &c, condition)) return false;
        rotation<false>(f, R, c, by);
        vf::s<0u>(f) = std::fabs(v[0]);  // 0x089A4500
        v[0] = vf::s<0u>(f); v[1] = 0.0f; v[3] = 0.0f;
        transform4(f, v, R, v);
    }
    t[0] = v[0]; t[1] = 0.0f; t[2] = v[2]; t[3] = 0.0f;
    *condition = v[0] < 0.0f;
    if (*condition) {
        for (float &e : t) e = std::bit_cast<float>(std::bit_cast<std::uint32_t>(e) ^ 0x80000000u);
    }
    float y = signed_angle(f, m, a, t, up2, condition);
    lo = m.f32(definition, 16);
    hi = m.f32(definition, 20);
    *condition = y < lo;
    if (*condition || !(*condition = y <= hi)) {
        float c;
        if (!clamp_angle(f, m, y, lo, hi, &c, condition)) return false;
        rotation<true>(f, R, c, by);
        v[2] = 0.0f; v[3] = 0.0f;
        transform4(f, v, R, v);
    }
    v[3] = 0.0f;
    float o[4], d[4];
    transform3(f, o, M, v);
    add4(f, pos, o, par);
    const float length = m.f32(node, 352);
    sub4(f, d, pos, par);
    normalize3(f, d, d);
    scale4(f, d, d, length);
    add4(f, pos, d, par);
    pos[3] = 1.0f;
    store4(m, node, pos);
    return true;
}

// limit_local() with the parent's position and the matrix read from guest memory, the way 0x0880C838 takes them.
inline bool limit(File &f, const Mem &m, std::uint32_t parent_at, std::uint32_t node, std::uint32_t matrix_at,
                  bool *condition) {
    float M[16], par[4];
    load16(m, matrix_at, M);
    load4(m, parent_at, par);
    return limit_local(f, m, par, node, M, condition);
}

// 0x0880CAB4: aim a node's bone. `out` (a1) receives its 4x4; `node` (a2); `frame` (a3) is the root's rigid
// inverse; `parent` (t0) the parent's position; `world` (t1) the parent bone's world matrix.
// The rest direction (0x09AF8AA0) is rotated by the parent's rotation, and the normalized direction to the node
// is brought into the root's frame. The axis (their normalized cross product) and the angle between them give
// a Rodrigues rotation matrix, which is stored at node+16, multiplied by the parent's world matrix and by
// node+144, and given the parent's position (through `frame`) as its translation. `sp` is 0x0880CAB4's own
// frame; its stack word at +60 is read, because it becomes the w lane of the axis loaded into the VFPU.
inline void aim_local(File &shared, const Mem &m, float stale_w, float *out, std::uint32_t node, const float *Q,
                      const float *par, const float *W, bool *condition) {
    vf::File &f = shared;
    float rest[4], pos[4];
    load4(m, 0x09AF8AA0u, rest);
    load4(m, node, pos);
    float s5[4], s6[4], axis[4];
    transform3(f, s5, W, rest);
    sub4(f, s6, pos, par);
    normalize3(f, s6, s6);
    transform4(f, s6, Q, s6);
    cross(f, axis, s5, s6);
    const float theta = angle(f, m, s6, s5, condition);
    // The axis goes to sp+48 (its w is the frame's old word) and is normalized in the VFPU: sqrt, then reciprocal.
    {
        const float a4[4]{axis[0], axis[1], axis[2], stale_w};
        vf::put<0u, 4u>(f, a4);
        vf::vdot<1u, 0u, 0u, 3u>(f);
        vf::s<33u>(f) = 0.0f;
        vf::vcmp<1u, 0u, 1u, 8u>(f);
        vf::s<1u>(f) = psprecomp::psp_maths::vsqrt(vf::s<1u>(f));
        vf::s<1u>(f) = psprecomp::psp_maths::vrcp(vf::s<1u>(f));
        vf::vcmov<1u, 33u, 1u, 0u, false>(f);
        vf::vscl<0u, 0u, 1u, 3u, 0x83Fu>(f);
        vf::get<0u, 4u>(f, axis);
    }
    const float x = axis[0], y = axis[1], z = axis[2];
    const float sn = sine(f, theta);
    const float cs = cosine(f, theta);
    using psprecomp::psprecomp_mul_s;
    float r[16];
    const float k = 1.0f - cs;
    float t = psprecomp_mul_s(psprecomp_mul_s(x, x), k);
    r[0] = t + cs;
    float xy = psprecomp_mul_s(psprecomp_mul_s(x, y), k);
    const float sz = psprecomp_mul_s(sn, z);
    r[1] = xy + sz;
    float xz = psprecomp_mul_s(psprecomp_mul_s(x, z), k);
    const float sy = psprecomp_mul_s(sn, y);
    r[2] = xz - sy;
    r[3] = 0.0f;
    r[4] = xy - sz;
    t = psprecomp_mul_s(psprecomp_mul_s(y, y), k);
    r[5] = t + cs;
    float yz = psprecomp_mul_s(psprecomp_mul_s(y, z), k);
    const float sx = psprecomp_mul_s(sn, x);
    r[6] = yz + sx;
    r[7] = 0.0f;
    r[8] = xz + sy;
    r[9] = yz - sx;
    t = psprecomp_mul_s(psprecomp_mul_s(z, z), k);
    r[10] = t + cs;
    r[11] = 0.0f;
    r[12] = 0.0f;
    r[13] = 0.0f;
    r[14] = 0.0f;
    r[15] = 1.0f;
    for (int i = 0; i < 16; ++i) m.wf(node + 16u, 4 * i, r[i]);  // 0x089A3EFC: copy it to node+16
    float extra[16];
    multiply4(f, r, r, W);
    load16(m, node + 144u, extra);
    multiply4(f, r, r, extra);
    for (int i = 0; i < 12; ++i) out[i] = r[i];
    transform4(f, out + 12, Q, par);
}

// aim_local() with inputs and output in guest memory, the way 0x0880CAB4 takes them.
inline void aim(File &f, const Mem &m, std::uint32_t sp, std::uint32_t out, std::uint32_t node, std::uint32_t frame,
                std::uint32_t parent, std::uint32_t world, bool *condition) {
    float W[16], Q[16], par[4], o[16];
    load16(m, world, W);
    load16(m, frame, Q);
    load4(m, parent, par);
    aim_local(f, m, m.f32(sp, 60), o, node, Q, par, W, condition);
    for (int i = 0; i < 16; ++i) m.wf(out, 4 * i, o[i]);
}

// ---- All of 0x0880EA20: the per-frame loop over initialized nodes, with no runtime calls inside ----

// 0x08838300: the owner's time step for this frame.
[[gnu::always_inline]] inline float step(const Mem &m, std::uint32_t owner) {
    const std::uint32_t a = m.u32(owner, 908) & m.u32(0x089C0000u, 32732);
    const std::uint32_t b = m.u32(owner, 904) & m.u32(0x089C0000u, 32728);
    if ((a | b) != 0u) return m.f32(owner, 972);
    return psprecomp::psprecomp_mul_s(m.f32(owner, 968), m.f32(0x089D0000u, 24236));
}

// 0x089B0E78: the model's bone record by id (0 past the end or with no model; ids below -1 are used as given).
[[gnu::always_inline]] inline std::uint32_t bone(const Mem &m, std::uint32_t model, std::uint32_t id) {
    if (model == 0u) return 0u;
    if (((id + 1u) & 0xFFFF0000u) != 0u) return id;
    if ((id & 0xFFFFu) >= m.u16(model, 32)) return 0u;
    return m.u32(model, 12) + (id << 8u);
}

// 0x089B0F98, then the 12 bits 0x0880EA20 keeps of it.
[[gnu::always_inline]] inline std::uint32_t parent_of(const Mem &m, std::uint32_t record) {
    return record == 0u ? 0u : (static_cast<std::uint32_t>(m.s16(record, 64)) & 0xFFFu);
}

// 0x089A3BF8: length of v over xyz, via S001.
[[gnu::always_inline]] inline float length3(File &shared, const float *v) {
    vf::File &f = shared;
    vf::put<0u, 4u>(f, v);
    vf::vdot<1u, 0u, 0u, 3u>(f);
    vf::s<1u>(f) = psprecomp::psp_maths::vsqrt(vf::s<1u>(f));
    return vf::s<1u>(f);
}

// 0x089A3A64: out = v * k over xyz (w from v).
[[gnu::always_inline]] inline void scale3(File &shared, float *out, const float *v, float k) {
    vf::File &f = shared;
    vf::s<1u>(f) = k;
    vf::put<0u, 4u>(f, v);
    vf::vscl<0u, 0u, 1u, 3u>(f);
    vf::get<0u, 4u>(f, out);
}

// 0x089A38C4: out = a + b over xyz (w from a).
[[gnu::always_inline]] inline void add3(File &shared, float *out, const float *a, const float *b) {
    vf::File &f = shared;
    vf::put<0u, 4u>(f, a);
    vf::put<1u, 4u>(f, b);
    float x[4], y[4], d[4];
    vf::get<0u, 3u>(f, x);
    vf::get<1u, 3u>(f, y);
    for (int i = 0; i < 3; ++i) d[i] = x[i] + y[i];
    vf::put<0u, 3u>(f, d);
    vf::get<0u, 4u>(f, out);
}


// 0x0880C31C: fills C+48's vectors: each entry's offset times the root matrix times its bone's world matrix.
inline void refresh(File &shared, const Mem &m, std::uint32_t controller, std::uint32_t owner) {
    vf::File &f = shared;
    const std::int32_t count = static_cast<std::int32_t>(m.u32(controller, 24));
    if (count <= 0) return;
    float root[16];
    load16(m, owner + 816u, root);
    for (std::int32_t i = 0; i < count; ++i) {
        const std::uint32_t entry = m.u32(controller, 28) + 20u * static_cast<std::uint32_t>(i);
        const std::uint32_t model = m.u32(m.u32(m.u32(owner, 916), 132), 8);
        const std::uint32_t record = bone(m, model, static_cast<std::uint32_t>(m.s16(entry, 2)));
        float W[16], M[16], v[4]{m.f32(entry, 4), m.f32(entry, 8), m.f32(entry, 12), 1.0f}, o[4];
        load16(m, record + 128u, W);
        multiply4(f, M, root, W);
        transform4(f, o, M, v);
        store4(m, m.u32(controller, 48) + 16u * static_cast<std::uint32_t>(i), o);
    }
}

// 0x0880C5A4: pull the node toward its attachment points (node+339 of them).
inline void attach(File &shared, const Mem &m, std::uint32_t controller, std::uint32_t node, std::uint32_t model,
                   std::uint32_t owner, bool *condition) {
    vf::File &f = shared;
    const std::uint32_t definition = m.u32(node, 344);
    const float half = psprecomp::psprecomp_mul_s(step(m, owner), 0.5f);
    float root[16];
    load16(m, owner + 816u, root);
    for (std::int32_t k = 0; k < static_cast<std::int8_t>(m.u8(node, 339)); ++k) {
        const std::uint32_t d = definition + 4u * static_cast<std::uint32_t>(k);
        const std::uint32_t at = node + 16u * static_cast<std::uint32_t>(k);
        const std::uint32_t entry = m.u32(controller, 44) + 8u * m.u8(d, 35);
        const std::uint32_t record = bone(m, model, static_cast<std::uint32_t>(m.s16(d, 32)));
        float t[4]{};
        if (m.u8(d, 34) != 0u) {
            const std::uint32_t table = m.u32(m.u32(owner, 916), 0);
            t[0] = table == 0u ? 0.0f : m.f32(table + 4u * static_cast<std::uint32_t>(m.s16(d, 32)), 0);
            t[3] = 1.0f;
        }
        const float offset[4]{m.f32(at, 272), m.f32(at, 276), m.f32(at, 280), 0.0f};
        add4(f, t, t, offset);
        float W[16], M[16], p[4], pos[4];
        load16(m, record + 128u, W);
        multiply4(f, M, root, W);
        transform4(f, p, M, t);
        load4(m, node, pos);
        sub4(f, t, p, pos);
        const float gap = length3(f, t);
        *condition = gap <= m.f32(at, 284);
        float k2 = psprecomp::psprecomp_mul_s(m.f32(entry, *condition ? 4 : 0), half);
        *condition = k2 <= 1.0f;
        if (!*condition) k2 = 1.0f;
        scale4(f, t, t, k2);
        add4(f, pos, pos, t);
        store4(m, node, pos);
    }
}

// 0x089A3A84 with 0 and 1: clamp each lane (vmax with lo, then vmin with hi).
[[gnu::always_inline]] inline void clamp01(File &shared, float *v) {
    vf::File &f = shared;
    vf::s<1u>(f) = 0.0f;
    vf::s<33u>(f) = 1.0f;
    vf::put<0u, 4u>(f, v);
    float r[4];
    for (int i = 0; i < 4; ++i) {
        const std::uint32_t lo = psprecomp::AllegrexContext::vfpu_minmax_bits(
            std::bit_cast<std::uint32_t>(v[i]), std::bit_cast<std::uint32_t>(0.0f), true);
        r[i] = std::bit_cast<float>(psprecomp::AllegrexContext::vfpu_minmax_bits(
            lo, std::bit_cast<std::uint32_t>(1.0f), false));
    }
    vf::put<0u, 4u>(f, r);
    for (int i = 0; i < 4; ++i) v[i] = r[i];
}

// Saves what 0x0880EA20 writes above its frame, so it can be put back if part of the work has to go to the
// generated code.
struct Undo {
    const Mem *m;
    std::uint32_t at[40]{}, size[40]{};
    std::uint8_t *copy[40]{};
    std::uint8_t *buffer = nullptr;
    std::uint32_t capacity = 0, used = 0, count = 0;
    bool keep(std::uint32_t address, std::uint32_t bytes) {
        if (count == 40u || used + bytes > capacity) return false;
        copy[count] = buffer + used;
        m->read(address, copy[count], bytes);
        at[count] = address;
        size[count] = bytes;
        used += bytes;
        ++count;
        return true;
    }
    void restore() const {
        for (std::uint32_t i = count; i-- > 0;) m->write(at[i], copy[i], size[i]);
    }
};

// Wind gusts, when the wind strength (C+12) is above 0. The slots are at C+56, C+62 of them, 24 bytes each:
// +0 length, +4 time, +8 start, +12 target, +16 value. A slot whose time has reached its length picks a new
// target (up to the strength) and length (between C+16 and C+20) with the game's rand (state at 0x09AF8B00,
// multiplier 214013, increment 2531011). The value eases from start to target over the length, and the time
// advances by the frame step.
inline void gusts(const Mem &m, std::uint32_t controller, std::uint32_t owner) {
    using psprecomp::psprecomp_mul_s;
    if (m.f32(controller, 12) <= 0.0f) return;
    constexpr std::uint32_t seed_at = 0x09AF8B00u;
    const float unit = std::bit_cast<float>(0x38000100u);
    for (std::int32_t k = 0; k < static_cast<std::int8_t>(m.u8(controller, 62)); ++k) {
        const std::uint32_t slot = m.u32(controller, 56) + 24u * static_cast<std::uint32_t>(k);
        if (m.f32(slot, 0) <= m.f32(slot, 4)) {
            m.wf(slot, 8, m.f32(slot, 12));
            std::uint32_t seed = m.u32(seed_at, 0) * 214013u + 2531011u;
            float r = static_cast<float>(static_cast<std::int32_t>((seed >> 16u) & 0x7FFFu));
            m.w32(seed_at, 0, seed);
            m.wf(slot, 12, psprecomp_mul_s(psprecomp_mul_s(r, unit), m.f32(controller, 12)));
            seed = m.u32(seed_at, 0) * 214013u + 2531011u;
            r = static_cast<float>(static_cast<std::int32_t>((seed >> 16u) & 0x7FFFu));
            m.w32(seed_at, 0, seed);
            m.wf(slot, 4, 0.0f);
            const float range = m.f32(controller, 20) - m.f32(controller, 16);
            m.wf(slot, 0, psprecomp_mul_s(psprecomp_mul_s(r, unit), range) + m.f32(controller, 16));
        }
        float t = 1.0f;
        if (!(m.f32(slot, 0) <= 0.0f)) t = m.f32(slot, 4) / m.f32(slot, 0);
        const float start = m.f32(slot, 8);
        m.wf(slot, 16, psprecomp_mul_s(t, m.f32(slot, 12) - start) + start);
        m.wf(slot, 4, m.f32(slot, 4) + step(m, owner));
    }
}

// Returns 0 if all of 0x0880EA20 can run here, otherwise a reason code. Needs: time running, not the first
// frame, every node initialized, no local rotation to rebuild, no stiffness, no drift helper, a bone for each
// node.
inline unsigned not_covered(const Mem &m, std::uint32_t controller, std::uint32_t model, std::uint32_t owner) {
    if (!(step(m, owner) > 0.0f)) return 3u;  // paused
    const std::int32_t n = static_cast<std::int32_t>(m.u32(controller, 32));
    if (n <= 0 || n > 32) return 9u;
    for (std::int32_t i = 0; i < n; ++i) {
        const std::uint32_t node = m.u32(controller, 52) + 368u * static_cast<std::uint32_t>(i);
        const std::uint32_t definition = m.u32(node, 344);
        if (m.u8(node, 337) != 0u) return 6u;  // local rotation to rebuild
        if (m.u8(definition, 25) != 0u && m.u8(definition, 26) != 0u) return 8u;  // drift helper
        if (!(m.f32(m.u32(node, 348), 0) <= 0.0f)) return 7u;  // stiffness
        const std::uint32_t own = bone(m, model, static_cast<std::uint32_t>(m.s16(definition, 0)));
        if (own == 0u || bone(m, model, parent_of(m, own)) == 0u) return 9u;
        for (std::int32_t k = 0; k < static_cast<std::int8_t>(m.u8(node, 339)); ++k)
            if (bone(m, model, static_cast<std::uint32_t>(m.s16(definition + 4u * static_cast<std::uint32_t>(k), 32))) == 0u)
                return 9u;
    }
    const std::int32_t entries = static_cast<std::int32_t>(m.u32(controller, 24));
    if (entries > 0) {
        const std::uint32_t other = m.u32(m.u32(m.u32(owner, 916), 132), 8);
        for (std::int32_t i = 0; i < entries; ++i)
            if (bone(m, other, static_cast<std::uint32_t>(m.s16(m.u32(controller, 28) + 20u * static_cast<std::uint32_t>(i), 2))) == 0u)
                return 9u;
    }
    return 0u;
}

// 0x0880EA20 for frames that not_covered() accepts. `frame` is where its stack frame would be (sp - 1184), used
// the way the game uses it, as scratch below the caller's sp. Returns false, with everything above the frame
// restored, if it hits a case it doesn't handle (a capsule reaching a node, or fmodf on a non-finite value).
inline bool update(File &shared, const Mem &m, Undo &undo, std::uint32_t controller, std::uint32_t model,
                   std::uint32_t owner, std::uint32_t frame, std::uint32_t *v0, std::uint32_t *v1,
                   unsigned *why) {
    vf::File &f = shared;
    const std::int32_t n = static_cast<std::int32_t>(m.u32(controller, 32));
    const std::uint32_t nodes = m.u32(controller, 52);
    if (!undo.keep(nodes, 368u * static_cast<std::uint32_t>(n))) return false;
    const std::int32_t entries = static_cast<std::int32_t>(m.u32(controller, 24));
    if (entries > 0 && !undo.keep(m.u32(controller, 48), 16u * static_cast<std::uint32_t>(entries))) return false;
    if (!undo.keep(controller + 60u, 2u)) return false;
    bool condition = false;
    float dt = step(m, owner) / 60.0f;
    if (m.u8(controller, 60) != 0u) dt = 0.0f;
    m.w8(controller, 60, 0u);
    refresh(f, m, controller, owner);
    float root[16], inverse[16];
    load16(m, owner + 816u, root);
    inverse_rigid(f, inverse, root);
    // What the generated code puts in its frame (parent's position at +352, parent-relative matrix at +64,
    // root's inverse at +256, aimed matrix at +0) stays in locals here. Only the stack word 0x0880CAB4 reads
    // (frame - 68) comes from the guest stack.
    const float stale_w = m.f32(frame - 128u, 60);
    const std::int32_t slots = static_cast<std::int8_t>(m.u8(controller, 62));
    if (!(m.f32(controller, 12) <= 0.0f) && slots > 0) {
        if (!undo.keep(m.u32(controller, 56), 24u * static_cast<std::uint32_t>(slots))) return false;
        if (!undo.keep(0x09AF8B00u, 4u)) return false;
    }
    gusts(m, controller, owner);
    // Bone world matrices are written one node at a time and saved just before.
    for (std::int32_t i = 0; i < n; ++i) {
        const std::uint32_t node = nodes + 368u * static_cast<std::uint32_t>(i);
        const std::uint32_t definition = m.u32(node, 344);
        const std::uint32_t own = bone(m, model, static_cast<std::uint32_t>(m.s16(definition, 0)));
        float par[4];
        const std::int32_t up = m.s16(node, 342);
        if (up != -1) {
            load4(m, nodes + 368u * static_cast<std::uint32_t>(up), par);
        } else {
            float W[16], M[16];
            load16(m, own + 128u, W);
            multiply4(f, M, root, W);
            for (int k = 0; k < 4; ++k) par[k] = M[12 + k];
        }
        const std::uint32_t parent_world = bone(m, model, parent_of(m, own)) + 128u;
        float local[16], PW[16];
        load16(m, node + 80u, local);
        load16(m, parent_world, PW);
        multiply4(f, local, PW, local);
        multiply4(f, local, root, local);
        if (m.u8(controller, 61) != 0u) {
            // First frame: place the node at its length along its rest direction from the parent.
            float t[4]{m.f32(node, 352), 0.0f, 0.0f, 1.0f}, rest[16], at[4];
            load16(m, node + 16u, rest);
            transform3(f, t, PW, t);
            transform3(f, t, rest, t);
            transform3(f, t, root, t);
            add4(f, at, t, par);
            store4(m, node, at);
            store4(m, node + 224u, at);
            store4(m, node + 240u, par);
        }
        if (m.u8(node, 336) == 0u) {
            // Not initialized yet: the node settles toward its rest position over a few frames
            // (+356: 0 = place at once, 1 = turn by at most +360 a frame toward it, 2 = arrived).
            float W[16], M[16], target[4], rest[4], toward[4], now[4], at[4], a[4];
            const float placed[4]{m.f32(node, 352), 0.0f, 0.0f, 1.0f};
            load16(m, own + 128u, W);
            *v1 = std::bit_cast<std::uint32_t>(W[12]);  // last word 0x089A3EFC read
            load4(m, 0x09AF8AA0u, a);
            multiply4(f, M, root, W);
            transform4(f, target, M, a);
            multiply4(f, M, root, W);
            transform4(f, rest, M, placed);
            sub4(f, toward, target, par);
            load4(m, node, at);
            sub4(f, now, at, par);
            const float bend = angle(f, m, toward, now, &condition);
            bool turned = false;
            if (m.s16(node, 356) != 1) {
                store4(m, node, rest);
                store4(m, node + 224u, rest);
            } else {
                condition = bend < m.f32(node, 360);
                if (condition) {
                    store4(m, node, rest);
                    m.w16(node, 356, 2u);
                } else {
                    // Turn by +360 about (now x toward) with Rodrigues, put it back at its length, aim it.
                    using psprecomp::psprecomp_mul_s;
                    const float step_angle = m.f32(node, 360);
                    float axis[4];
                    cross(f, axis, now, toward);
                    axis[3] = 0.0f;
                    normalize_measured(f, axis);
                    const float x = axis[0], y = axis[1], z = axis[2];
                    const float sn = sine(f, step_angle);
                    const float cs = cosine(f, step_angle);
                    const float oc = 1.0f - cs;
                    const float xy = psprecomp_mul_s(psprecomp_mul_s(x, y), oc), sz = psprecomp_mul_s(sn, z);
                    const float xz = psprecomp_mul_s(psprecomp_mul_s(x, z), oc), sy = psprecomp_mul_s(sn, y);
                    const float yz = psprecomp_mul_s(psprecomp_mul_s(y, z), oc), sx = psprecomp_mul_s(sn, x);
                    const float R[16]{psprecomp_mul_s(psprecomp_mul_s(x, x), oc) + cs, xy + sz, xz - sy, 0.0f,
                                      xy - sz, psprecomp_mul_s(psprecomp_mul_s(y, y), oc) + cs, yz + sx, 0.0f,
                                      xz + sy, yz - sx, psprecomp_mul_s(psprecomp_mul_s(z, z), oc) + cs, 0.0f,
                                      0.0f, 0.0f, 0.0f, 1.0f};
                    transform4(f, now, R, now);
                    add4(f, at, now, par);
                    constrain(f, at, par, m.f32(node, 352));
                    store4(m, node, at);
                    float aimed[16];
                    aim_local(f, m, stale_w, aimed, node, inverse, par, PW, &condition);
                    if (!undo.keep(own + 128u, 64u)) return false;
                    for (int k = 0; k < 16; ++k) m.wf(own + 128u, 4 * k, aimed[k]);
                    *v1 = std::bit_cast<std::uint32_t>(aimed[13]);
                    turned = true;
                }
            }
            (void)turned;
            const float zero[4]{};
            store4(m, node + 256u, zero);
            store4(m, node + 240u, par);
            m.w8(node, 336, 1u);
            *v0 = node + 240u;
            continue;
        }
        m.w16(node, 356, 0u);
        float gravity[4];
        if (m.u8(definition, 25) != 0u) {
            float direction[4];
            load4(m, node + 208u, direction);
            transform3(f, gravity, root, direction);
        } else {
            load4(m, 0x09AF8B10u, gravity);
        }
        float pos[4], previous[4], velocity[4], t[4];
        load4(m, node, pos);
        for (int k = 0; k < 4; ++k) previous[k] = pos[k];
        load4(m, node + 256u, velocity);
        scale4(f, t, velocity, dt);
        add4(f, pos, pos, t);
        scale4(f, t, gravity, psprecomp::psprecomp_mul_s(psprecomp::psprecomp_mul_s(dt, std::bit_cast<float>(0x409CCCCDu)), dt));
        add4(f, pos, pos, t);
        constrain(f, pos, par, m.f32(node, 352));
        condition = dt == 0.0f;
        if (!condition) {
            sub4(f, t, pos, previous);
            scale4(f, velocity, t, 1.0f / dt);
        }
        scale4(f, t, gravity, psprecomp::psprecomp_mul_s(dt, std::bit_cast<float>(0x411CCCCDu)));
        add4(f, velocity, velocity, t);
        if (m.u32(controller, 56) != 0u && m.u8(definition, 27) == 0u) {
            const std::uint32_t slot = m.u32(controller, 56) +
                24u * static_cast<std::uint32_t>(m.s16(m.u32(controller, 36) + 64u * static_cast<std::uint32_t>(i), 6));
            condition = m.f32(slot, 16) <= 0.0f;
            if (!condition) {
                float wind[4]{m.f32(controller, 0), m.f32(controller, 4), m.f32(controller, 8), 1.0f};
                const float k = psprecomp::psprecomp_mul_s(psprecomp::psprecomp_mul_s(m.f32(slot, 16), m.f32(slot, 20)),
                                                          step(m, owner));
                scale3(f, wind, wind, k);
                add3(f, velocity, velocity, wind);
            }
        }
        store4(m, node, pos);
        store4(m, node + 256u, velocity);
        if (static_cast<std::int8_t>(m.u8(node, 339)) > 0) attach(f, m, controller, node, model, owner, &condition);
        if (!body_local(f, m, controller, node, par, &condition)) { *why = 10u; return false; }
        if (m.u8(node, 338) != 0u && !limit_local(f, m, par, node, local, &condition)) { *why = 11u; return false; }
        bool skip = false;
        if (static_cast<std::int8_t>(m.u8(m.u32(0x089E0000u, -31256), 0)) == 1) {
            const std::uint32_t w = m.u32(m.u32(0x08A40000u, 1504), 632);
            skip = w != 0u && w != 1u;
        }
        if (!skip && m.u8(definition, 24) != 0u) {
            const float floor = m.f32(owner, 132) + m.f32(definition, 28);
            load4(m, node, pos);
            condition = pos[1] < floor;
            if (condition) {
                pos[1] = m.f32(owner, 132) + m.f32(definition, 28);
                constrain(f, pos, par, m.f32(node, 352));
                store4(m, node, pos);
            }
        }
        float aimed[16], inv[16], v[4], w[4], damp[4];
        aim_local(f, m, stale_w, aimed, node, inverse, par, PW, &condition);
        inverse_rigid(f, inv, aimed);
        load4(m, node + 256u, velocity);
        transform3(f, v, inv, velocity);
        const std::uint32_t limits = m.u32(node, 348);
        damp[0] = m.f32(limits, 8);
        damp[1] = m.f32(limits, 12);
        damp[2] = m.f32(limits, 16);
        damp[3] = 0.0f;
        {   // 0x089A3934 twice, 0x089A3950, 0x089A39B4, 0x089A3A84, 0x089A3918, 0x089A38E0
            for (int pass = 0; pass < 2; ++pass) {
                vf::put<0u, 4u>(f, damp);
                vf::put<1u, 4u>(f, v);
                for (int k = 0; k < 3; ++k) damp[k] = damp[k] * v[k];
                vf::put<0u, 3u>(f, damp);
            }
            vf::put<1u, 4u>(f, damp);
            vf::put<2u, 4u>(f, v);
            for (int k = 0; k < 4; ++k) damp[k] = damp[k] / v[k];
            vf::put<0u, 4u>(f, damp);
            for (float &e : damp) e = std::bit_cast<float>(std::bit_cast<std::uint32_t>(e) & 0x7FFFFFFFu);
            clamp01(f, damp);
            vf::put<1u, 4u>(f, v);
            vf::put<2u, 4u>(f, damp);
            for (int k = 0; k < 4; ++k) w[k] = v[k] * damp[k];
            vf::put<0u, 4u>(f, w);
            sub4(f, v, v, w);
        }
        transform3(f, velocity, aimed, v);
        velocity[3] = 1.0f;
        store4(m, node + 256u, velocity);
        if (!undo.keep(own + 128u, 64u)) return false;
        for (int k = 0; k < 16; ++k) m.wf(own + 128u, 4 * k, aimed[k]);
        load4(m, node, pos);
        store4(m, node + 224u, pos);
        store4(m, node + 240u, par);
        *v0 = node + 240u;
        *v1 = std::bit_cast<std::uint32_t>(aimed[13]);
    }
    m.w8(controller, 61, 0u);
    return true;
}

} // namespace swing

// 0x0880CAB4, entered at its start: aim(), then the registers callers can see, set the way the generated code
// leaves them (v0 = out + 48 from 0x089A3F40, v1 = word 12 of the matrix 0x089A3EFC copied, which is +0), plus
// the VFPU and FPU condition.
inline bool native_0880CAB4(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    if (!natives_on() || !ctx.vfpu_prefixes_default()) return false;
    const swing::Mem m{memory.ram_base()};
    vf::File f;
    f.load(ctx);
    const std::uint32_t out = ctx.gpr[5];
    bool condition = false;
    swing::aim(f, m, ctx.gpr[29] - 128u, out, ctx.gpr[6], ctx.gpr[7], ctx.gpr[8], ctx.gpr[9], &condition);
    f.store(ctx);
    ctx.set_fpu_condition(condition);
    ctx.gpr[2] = out + 48u;
    ctx.gpr[3] = 0u;  // word 12 of the Rodrigues matrix, always +0
    ctx.pc = ctx.gpr[31];
    return true;
}

// 0x0880D370, entered at its start: body() on the local file. If a capsule reaches the node, it declines
// before writing anything and the generated code runs.
inline bool native_0880D370(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    if (!natives_on() || !ctx.vfpu_prefixes_default()) return false;
    const swing::Mem m{memory.ram_base()};
    vf::File f;
    f.load(ctx);
    bool condition = ctx.fpu_condition();
    if (!swing::body(f, m, ctx.gpr[4], ctx.gpr[5], ctx.gpr[7], &condition)) return false;
    f.store(ctx);
    ctx.set_fpu_condition(condition);
    ctx.pc = ctx.gpr[31];
    return true;
}

// 0x0880C838, entered at its start (a1 = parent's position, a2 = node, a3 = matrix).
inline bool native_0880C838(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    if (!natives_on() || !ctx.vfpu_prefixes_default()) return false;
    const swing::Mem m{memory.ram_base()};
    vf::File f;
    f.load(ctx);
    bool condition = ctx.fpu_condition();
    if (!swing::limit(f, m, ctx.gpr[5], ctx.gpr[6], ctx.gpr[7], &condition)) return false;
    f.store(ctx);
    ctx.set_fpu_condition(condition);
    ctx.gpr[2] = ctx.gpr[6];
    ctx.pc = ctx.gpr[31];
    return true;
}

// 0x0880EA20, entered at its start. Runs the whole subtree here (swing::update) for frames that
// swing::not_covered() accepts. Otherwise, or when update() gives up (with everything it wrote put back), the
// generated code runs.
inline bool native_0880EA20_whole(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    using namespace swing;
    if (!natives_on() || !ctx.vfpu_prefixes_default()) return false;
    const Mem m{memory.ram_base()};
    const std::uint32_t controller = ctx.gpr[4], model = ctx.gpr[5], owner = ctx.gpr[6];
    if (not_covered(m, controller, model, owner) != 0u) return false;
    static thread_local std::uint8_t kept[16384];
    Undo undo{&m};
    undo.buffer = kept;
    undo.capacity = sizeof kept;
    vf::File f;
    f.load(ctx);
    std::uint32_t v0 = 0u, v1 = 0u;
    unsigned why = 9u;
    if (!update(f, m, undo, controller, model, owner, ctx.gpr[29] - 1184u, &v0, &v1, &why)) {
        undo.restore();
        return false;
    }
    f.store(ctx);
    ctx.gpr[2] = v0;
    ctx.gpr[3] = v1;
    ctx.pc = ctx.gpr[31];
    return true;
}

} // namespace d012
