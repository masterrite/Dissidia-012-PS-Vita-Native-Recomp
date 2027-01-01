// 0x08831994 by hand: places an object's points, each a record of its model transformed by a bone matrix.
// The whole subtree is here (24 functions, no indirect calls, no calls back into game code).
//
// 0x08831994(a0 = object):
// - Each non-zero word in +1128..+1164 is a point list, handled by 0x0883E79C(list):
//   +0 model, +4 (halfword) placed points, +6 record key, +7 record count, +8 record pointers (allocated on
//   the first call), +12 placed points (28 bytes each).
//   If +8 is 0, the model's records for the key are counted (0x08835134). If there are any, the game
//   allocates the pointers (0x08842100), so the whole call is left to the generated code (decided before
//   anything is written); if none, +7 = 0.
//   Then +4 = 0, and each record passing the model's filter (0x08837D18) is placed (0x08812664) at
//   +12 + 28 * (+4), counting +4 up.
// - The first key-1 record passing the filter (0x08835358, 0x08835174 with -1, 0x088350AC) is placed in the
//   stack frame and its position (x, y, z, 1) written to +256; if none, +128 is copied there.
// - Same for record n of key 10 (0x08835418, 0x088352E8; n = bit 3 of the byte at +406) into +272, copying
//   +256 if none. v0 = object + 272 (from 0x089A3868).
//
// A model's records (0x08811F44) are in the table at lw24(lw912(model)): +8 count, +16 the 32-byte records.
// A record's key is at +4; key 0x12 matches anything. The filter takes the bit given by the record's byte +0
// from the 64-bit mask at 0x089C7EF8, shifted by 0x089985B0 (MIPS shift behaviour), and tests it against the
// model's masks at +1112 (shown), +1120 (hidden), +1096 (shown), +1104 (hidden) in that order, then against
// the table's own +0.
//
// Placing (0x08812664(out, model, record)): out+0 = record byte +5, +12 = the record, +4/+8 = record +24/+28.
// The point (+8, +12, +16, 1) is multiplied by the bone matrix with VTFM (0x088369A4: the record's halfword
// +6 is the bone; 0x4000 alone means the model's own matrix at +0, other values with 0x4000 identity,
// otherwise the model's matrix at +816 times the bone's from 0x0886B590: lw8(lw132(lw916(model))), 256-byte
// entries from +12, +128, if below the count at +32). x, y, z go to out+16, and out+20 minus record +20.
//
// The VFPU is one local register file (d012_vfpu_local.hpp), loaded at entry and written back if used.
// Memory is read and written in the game's order. Callers see the same v0, v1 (whatever 0x089985B0,
// 0x089B0E78 or 0x089A3EFC left last), memory and VFPU. Callee-saved registers are untouched; other
// caller-saved registers, FPU scratch registers and the stack below sp are scratch.
#pragma once
#include "d012_natives_switch.hpp"

#include "d012_native_collision.hpp"
#include "d012_vfpu_local.hpp"

#include <atomic>
#include <bit>
#include <cstdint>
#include <cstring>

namespace d012 {


namespace points {

using collision::Memory;
using psprecomp::AllegrexContext;
using psprecomp::AotFastView;

struct Run {
    explicit Run(std::uint8_t *ram) : m{ram} {}
    Memory m;
    vf::File f;
    bool vfpu = false;   // the VFPU was used, so the file needs writing back
    bool v1_set = false;   // v1 as whichever of 0x089985B0, 0x089B0E78, 0x089A3EFC last set it
    std::uint32_t v1 = 0u;

    [[gnu::always_inline]] std::uint32_t u32(std::uint32_t a) const { return m.u32(a, 0); }
    [[gnu::always_inline]] std::uint32_t u16(std::uint32_t a) const { return m.u16(a, 0); }
    [[gnu::always_inline]] std::uint32_t u8(std::uint32_t a) const { return m.u8(a, 0); }
    [[gnu::always_inline]] float f32(std::uint32_t a) const { return m.f32(a, 0); }
    void w32(std::uint32_t a, std::uint32_t v) {
        m.w32(a, 0, v);
    }
    void w16(std::uint32_t a, std::uint32_t v) {
        m.w16(a, 0, v);
    }
    void w8(std::uint32_t a, std::uint32_t v) {
        psprecomp::aot_at_store8(psprecomp::aot_host(m.ram, a), 0, static_cast<std::uint8_t>(v));
    }
};

// 0x089985B0: (a1:a0) << a2, computed like the game does (MIPS shifts use the low five bits of the amount).
[[gnu::always_inline]] inline void shift64(std::uint32_t lo, std::uint32_t hi, std::uint32_t n, std::uint32_t &out_lo,
                                           std::uint32_t &out_hi) {
    if (n == 0u) {
        out_lo = lo;
        out_hi = hi;
        return;
    }
    const std::uint32_t rest = 32u - n;
    const std::uint32_t high = hi << (n & 31u), carried = lo >> (rest & 31u);
    std::uint32_t t0 = 0u, t1 = lo << ((0u - rest) & 31u);
    if (static_cast<std::int32_t>(rest) > 0) {
        t0 = lo << (n & 31u);
        t1 = high | carried;
    }
    out_lo = t0;
    out_hi = t1;
}

// lw24(lw912(model)): the model's record table.
[[gnu::always_inline]] inline std::uint32_t table_of(const Run &r, std::uint32_t model) {
    return r.u32(r.u32(model + 912u) + 24u);
}

// 0x08837D18(model, bit): does the model show records with this bit.
inline bool shown(Run &r, std::uint32_t model, std::uint32_t bit) {
    const std::uint32_t table = table_of(r, model);
    if (table == 0u) return false;
    std::uint32_t lo, hi;
    shift64(r.u32(0x089C7EF8u), r.u32(0x089C7EFCu), bit, lo, hi);
    r.v1 = hi, r.v1_set = true;
    const auto any = [&](std::uint32_t at) { return ((r.u32(at + 4u) & hi) | (r.u32(at) & lo)) != 0u; };
    if (any(model + 1112u)) return true;
    if (any(model + 1120u)) return false;
    if (any(model + 1096u)) return true;
    if (any(model + 1104u)) return false;
    return any(table);
}

// 0x08811F44(table, key, previous): the next record with the key after previous (the first if 0), or 0.
inline std::uint32_t next_record(const Run &r, std::uint32_t table, std::uint32_t key, std::uint32_t previous) {
    const std::uint32_t first = table + 16u;
    const std::uint32_t end = first + (r.u32(table + 8u) << 5u);
    for (std::uint32_t p = previous != 0u ? previous + 32u : first; p < end; p += 32u)
        if (key == 0x12u || r.u8(p + 4u) == key) return p;
    return 0u;
}

// 0x08835134(model, key, previous): same, through the model, without the filter.
[[gnu::always_inline]] inline std::uint32_t next_any(const Run &r, std::uint32_t model, std::uint32_t key, std::uint32_t previous) {
    const std::uint32_t table = table_of(r, model);
    return table == 0u ? 0u : next_record(r, table, key, previous);
}

// 0x088350AC(model, key, previous): the next shown record with the key.
inline std::uint32_t next_shown(Run &r, std::uint32_t model, std::uint32_t key, std::uint32_t previous) {
    if (table_of(r, model) == 0u) return 0u;
    for (;;) {
        const std::uint32_t p = next_record(r, table_of(r, model), key, previous);
        if (p == 0u) return 0u;
        if (shown(r, model, r.u8(p))) return p;
        previous = p;
    }
}

// 0x088352E8(model, key, n): shown record number n (from 0), or 0.
inline std::uint32_t nth_shown(Run &r, std::uint32_t model, std::uint32_t key, std::uint32_t n) {
    std::uint32_t v = 0u;
    for (std::uint32_t i = 0;; ++i) {
        v = next_shown(r, model, key, v);
        if (i == n) return v;
        if (v == 0u) return 0u;
    }
}

// 0x088369A4(model, matrix, bone) plus 0x089A3F40 (point times matrix): the placed point's x, y, z.
inline void transform(Run &r, std::uint32_t model, std::uint32_t bone, const float (&point)[4], float (&out)[4]) {
    float matrix[16];
    if ((bone & 0x4000u) != 0u) {
        if (bone == 0x4000u) {
            // 0x089A3EFC: the model's own matrix, copied word by word.
            for (std::uint32_t i = 0; i < 16u; ++i) matrix[i] = r.f32(model + 4u * i);
            r.v1 = r.u32(model + 48u), r.v1_set = true;   // last load of its copy loop
        } else {
            // 0x089A3EBC: VMIDT.Q into M000 (identity, so order doesn't matter), stored from R000..R003.
            static constexpr float kIdentity[16]{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
                                                 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
            vf::put_matrix<32u, 4u>(r.f, kIdentity);
            vf::get<0u, 4u>(r.f, matrix + 0);
            vf::get<1u, 4u>(r.f, matrix + 4);
            vf::get<2u, 4u>(r.f, matrix + 8);
            vf::get<3u, 4u>(r.f, matrix + 12);
            r.vfpu = true;
        }
    } else {
        // 0x0886B590: the bone's matrix (via 0x089B0E78, 0x089B1224).
        const std::uint32_t set = r.u32(r.u32(r.u32(model + 916u) + 132u) + 8u);
        std::uint32_t entry = 0u;
        r.v1 = (bone + 1u) & 0xFFFF0000u, r.v1_set = true;
        if (set != 0u) {
            if (((bone + 1u) & 0xFFFF0000u) != 0u) entry = bone;
            else if ((bone & 0xFFFFu) < r.u16(set + 32u)) entry = r.u32(set + 12u) + (bone << 8u);
        }
        const std::uint32_t bones = entry != 0u ? entry + 128u : 0u;
        // 0x089A3FB8: LV.Q R004..R007 from model +816, R008..R011 from the bone; VMMUL.Q M000, E200, M100 like
        // the generated code (execute_vfpu_vmmul_ct<32, 8, 36, 4>); SV.Q R000..R003.
        float v[4];
        const auto load = [&](std::uint32_t at, float (&to)[4]) {
            for (std::uint32_t i = 0; i < 4u; ++i) to[i] = r.f32(at + 4u * i);
        };
        load(model + 816u, v); vf::put<4u, 4u>(r.f, v);
        load(model + 832u, v); vf::put<5u, 4u>(r.f, v);
        load(model + 848u, v); vf::put<6u, 4u>(r.f, v);
        load(model + 864u, v); vf::put<7u, 4u>(r.f, v);
        load(bones, v); vf::put<8u, 4u>(r.f, v);
        load(bones + 16u, v); vf::put<9u, 4u>(r.f, v);
        load(bones + 32u, v); vf::put<10u, 4u>(r.f, v);
        load(bones + 48u, v); vf::put<11u, 4u>(r.f, v);
        vf::vmmul<32u, 8u, 36u, 4u>(r.f);
        vf::get<0u, 4u>(r.f, matrix + 0);
        vf::get<1u, 4u>(r.f, matrix + 4);
        vf::get<2u, 4u>(r.f, matrix + 8);
        vf::get<3u, 4u>(r.f, matrix + 12);
    }
    // 0x089A3F40: LV.Q R004..R007 = matrix, R008 = point; VTFM4 (execute_vfpu_vtfm_ct<0, 36, 8, 4, 4, 4>);
    // SV.Q R000.
    vf::put<4u, 4u>(r.f, matrix + 0);
    vf::put<5u, 4u>(r.f, matrix + 4);
    vf::put<6u, 4u>(r.f, matrix + 8);
    vf::put<7u, 4u>(r.f, matrix + 12);
    vf::put<8u, 4u>(r.f, point);
    vf::vtfm<0u, 36u, 8u, 4u, 4u, 4u>(r.f);
    vf::get<0u, 4u>(r.f, out);
    r.vfpu = true;
}

// 0x08812664(out, model, record) into guest memory.
inline void place(Run &r, std::uint32_t out, std::uint32_t model, std::uint32_t record) {
    const std::uint32_t kind = r.u8(record + 5u);
    r.w32(out + 12u, record);
    r.w32(out + 0u, kind);
    r.w32(out + 4u, r.u32(record + 24u));
    r.w32(out + 8u, r.u32(record + 28u));
    const float point[4]{r.f32(record + 8u), r.f32(record + 12u), r.f32(record + 16u), 1.0f};
    float placed[4];
    transform(r, model, r.u16(record + 6u), point, placed);
    r.w32(out + 16u, std::bit_cast<std::uint32_t>(placed[0]));
    r.w32(out + 20u, std::bit_cast<std::uint32_t>(placed[1]));
    r.w32(out + 24u, std::bit_cast<std::uint32_t>(placed[2]));
    r.w32(out + 20u, std::bit_cast<std::uint32_t>(r.f32(out + 20u) - r.f32(record + 20u)));
}

// 0x08812664 into 0x08831994's own stack frame; only the position (x, y, z) is used.
inline void place_local(Run &r, std::uint32_t model, std::uint32_t record, float (&position)[3]) {
    const float point[4]{r.f32(record + 8u), r.f32(record + 12u), r.f32(record + 16u), 1.0f};
    float placed[4];
    transform(r, model, r.u16(record + 6u), point, placed);
    position[0] = placed[0];
    position[1] = placed[1] - r.f32(record + 20u);
    position[2] = placed[2];
}

// Would the generated code allocate here (first call for a list that has records to point at)? Checked
// before anything is written.
inline bool allocates(const Run &r, std::uint32_t object) {
    for (std::uint32_t k = 0; k < 10u; ++k) {
        const std::uint32_t list = r.u32(object + 1128u + 4u * k);
        if (list == 0u || r.u32(list + 8u) != 0u) continue;
        if (next_any(r, r.u32(list), r.u8(list + 6u), 0u) != 0u) return true;
    }
    return false;
}

// 0x0883E79C(list), for lists already allocated or with nothing to point at.
inline void place_list(Run &r, std::uint32_t list) {
    if (r.u32(list + 8u) == 0u) {
        // No records (allocates() checked), so the count is 0.
        r.w8(list + 7u, 0u);
    }
    r.w16(list + 4u, 0u);
    for (std::uint32_t i = 0; static_cast<std::int32_t>(i) < static_cast<std::int32_t>(r.u8(list + 7u)); ++i) {
        const std::uint32_t record = r.u32(r.u32(list + 8u) + 4u * i);
        if (!shown(r, r.u32(list), r.u8(record))) continue;
        const std::int32_t placed = static_cast<std::int16_t>(r.u16(list + 4u));
        const std::uint32_t out = list + static_cast<std::uint32_t>(placed * 28) + 12u;
        place(r, out, r.u32(list), r.u32(r.u32(list + 8u) + 4u * i));
        r.w16(list + 4u, static_cast<std::uint32_t>(static_cast<std::int16_t>(r.u16(list + 4u))) + 1u);
    }
}

// 0x089A3868: copies four words, reading them all first.
inline void copy16(Run &r, std::uint32_t to, std::uint32_t from) {
    const std::uint32_t a = r.u32(from), b = r.u32(from + 4u), c = r.u32(from + 8u), d = r.u32(from + 12u);
    r.w32(to, a);
    r.w32(to + 4u, b);
    r.w32(to + 8u, c);
    r.w32(to + 12u, d);
}
inline void put_position(Run &r, std::uint32_t to, const float (&position)[3]) {
    r.w32(to, std::bit_cast<std::uint32_t>(position[0]));
    r.w32(to + 4u, std::bit_cast<std::uint32_t>(position[1]));
    r.w32(to + 8u, std::bit_cast<std::uint32_t>(position[2]));
    r.w32(to + 12u, 0x3F800000u);
}

// 0x08831994(object); returns v0.
inline std::uint32_t object_points(Run &r, std::uint32_t object) {
    for (std::uint32_t k = 0; k < 10u; ++k) {
        const std::uint32_t list = r.u32(object + 1128u + 4u * k);
        if (list != 0u) place_list(r, list);
    }
    const std::uint32_t first = next_shown(r, object, 1u, 0u);
    if (first != 0u) {
        float position[3];
        place_local(r, object, first, position);
        put_position(r, object + 256u, position);
    } else {
        copy16(r, object + 256u, object + 128u);
    }
    const std::uint32_t second = nth_shown(r, object, 10u, (r.u8(object + 406u) & 8u) != 0u ? 1u : 0u);
    if (second != 0u) {
        float position[3];
        place_local(r, object, second, position);
        put_position(r, object + 272u, position);
    } else {
        copy16(r, object + 272u, object + 256u);
    }
    return object + 272u;
}

}  // namespace points

// 0x08831994 entered at its start.
inline bool native_08831994(psprecomp::AllegrexContext &ctx, psprecomp::AotFastView &memory) {
    using namespace points;
    if (!natives_on() || !ctx.vfpu_prefixes_default()) return false;
    Run r(memory.ram_base());
    const std::uint32_t object = ctx.gpr[4];
    if (allocates(r, object)) return false;
    r.f.load(ctx);
    ctx.gpr[2] = object_points(r, object);
    if (r.v1_set) ctx.gpr[3] = r.v1;
    if (r.vfpu) r.f.store(ctx);
    ctx.pc = ctx.gpr[31];
    return true;
}

}  // namespace d012
