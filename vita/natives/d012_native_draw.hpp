// The model drawer by hand: 0x089B46F8 and everything under it (0x089B4480, 0x089B2DE8, 0x089BD8CC, the
// small list writers next to them, the seven VFPU helpers at 0x089BA200-0x089BA46C, and the graphics
// library's matrix upload, 0x089A0144/0180/04F4/1508/2568/25C0/296C/2B3C).
//
// 0x089B46F8(model, flags, a2, a3, t0) draws one model into the graphics library's current display list:
//   - the library flushes its pending matrices (0x089A25C0 > 0x089A2B3C, each through 0x089A1508);
//   - the list's write pointer and the room left are read (0x089A0144);
//   - 0x089B4480 builds a drawing context on its stack (the list, its end, the model, a state mask from the
//     model's +60 cut by the flags), then draws each of the model's parts through 0x089B2DE8: either the
//     a3 parts listed at t0 (stride t2, 2 by default), or the part lists at model+84 picked by flags 0x100
//     (the first lhu(model+88)) and 0x200 (the next lhu(model+90));
//   - four material words close the list (0x4A, 0x4B, 0x48, 0x49), and the write pointer goes back to the
//     library (0x089A0180), which then selects and re-uploads the view matrix (0x089A296C(2), 0x089A2568).
//
// 0x089B2DE8(context, model, state, part) walks the part's groups, each group's meshes and each mesh's
// primitives. For each primitive it works out which GE state changed since the last one (the bits of the
// state word: world matrix 0x10000, bone matrices 0x20000, morph weights 0x40000, ... 0x4000000, material
// 0x80000000) and writes only those commands: the world matrix, the bones (directly, or as sub-lists it builds
// once and CALLs after that), the texture and CLUT (0x089BD8CC), lighting, blending and the rest, then the
// vertex and index addresses and the draw call. Room is checked the way the game checks it: when a block
// doesn't fit, the pointer still moves past it and nothing is written (or the state commands go to a 256-byte
// buffer in the context and are copied over when they fit).
//
// Matrices go through the matrix bypass (d012_matrix_bypass.hpp) exactly like the spliced generated code.
//
// The VFPU is used through the same context calls as the generated code, so its registers and prefixes end as
// the game's code leaves them. The FPU condition is left the same, and so are v0 and v1. The frames are the
// game's (the context, the matrices and the colours the helpers read are on its stack); the saved-register
// slots aren't written. A draw hook ([0x09AF71A0], called for models with flag 0x100) is game code and is
// called through the runtime.
//
// kCheck: every call is made both ways and the generated code's result is kept. The native's writes are
// logged and undone, the generated code runs from the same registers, and v0, v1, the VFPU registers and
// their control registers, the FPU condition and every address the native wrote are compared. Calls that
// would run the draw hook are left to the generated code (its writes can't be undone). The log gets a
// [draw-check] line every 4,096 calls.
#pragma once
#include "d012_natives_switch.hpp"

#include "psprecomp/corpus_abi.hpp"
#include "psprecomp/log_printf.hpp"

#include "d012_matrix_bypass.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>
#include <vector>

namespace d012 {
}

namespace d012::draw {

using psprecomp::AllegrexContext;
using psprecomp::AotFastView;
using psprecomp::CorpusRuntime;

#if !defined(D012_DRAW_CHECK)
#define D012_DRAW_CHECK 0
#endif
inline constexpr bool kCheck = D012_DRAW_CHECK != 0;

// The graphics library's globals.
inline constexpr std::uint32_t kList = 0x09AF6830u;        // the current list: +4 start, +8 write pointer, +12 end
inline constexpr std::uint32_t kMatrixIndex = 0x09AF7130u; // which matrix kind is selected
inline constexpr std::uint32_t kMatrixNow = 0x09AF7134u;   // its matrix
inline constexpr std::uint32_t kMatrixSlots = 0x09AF7138u; // 12 bytes per kind, the matrix at +8
inline constexpr std::uint32_t kMatrixDirty = 0x09AF7168u; // a word per kind (0-3): upload pending
// The model module's.
inline constexpr std::uint32_t kDrawHook = 0x09AF71A0u;    // called after each primitive (models with flag 0x100)
inline constexpr std::uint32_t kEnvironment = 0x09AF71A4u; // environment mapping mode (0: each material's own)
inline constexpr std::uint32_t kEnvironmentMatrix = 0x09AF71B0u;
inline constexpr std::uint32_t kIdentity = 0x089D2650u;
inline constexpr std::uint32_t kOne = 0x089D21CCu;          // the morph weights' 1.0
inline constexpr std::uint32_t kShadeScale = 0x089D21D0u;
inline constexpr std::uint32_t kCloseMaterial = 0x089D21D8u; // the float in the four closing words
inline constexpr std::uint32_t kTestFunctions = 0x089D21C0u; // a byte per alpha/stencil test kind
inline constexpr std::uint32_t kShadeModes = 0x089D21BCu;    // a byte per shade mode
inline constexpr std::uint32_t kBack = 0x089B3A48u;          // where the draw hook returns to

// (kCheck) One write: where, how wide, the bytes before and after.
struct Write {
    std::uint8_t *host;
    std::uint32_t size, before, after;
};

[[gnu::always_inline]] inline std::uint32_t bits(float v) { return std::bit_cast<std::uint32_t>(v); }
[[gnu::always_inline]] inline float as_float(std::uint32_t w) { return std::bit_cast<float>(w); }
[[gnu::always_inline]] inline std::uint32_t smax(std::uint32_t a, std::uint32_t b) {
    return static_cast<std::int32_t>(a) > static_cast<std::int32_t>(b) ? a : b;
}
[[gnu::always_inline]] inline std::uint32_t smin(std::uint32_t a, std::uint32_t b) {
    return static_cast<std::int32_t>(a) < static_cast<std::int32_t>(b) ? a : b;
}
[[gnu::always_inline]] inline bool positive(std::uint32_t v) { return static_cast<std::int32_t>(v) > 0; }
// BASE and the 24-bit part of an address, for CALL/JUMP/VADDR/IADDR words.
[[gnu::always_inline]] inline std::uint32_t base_word(std::uint32_t a) { return 0x10000000u | (((a >> 24u) & 0xFu) << 16u); }
[[gnu::always_inline]] inline std::uint32_t low_word(std::uint32_t command, std::uint32_t a) {
    return (command << 24u) | (a & 0x00FFFFFFu);
}
// The GE's float24 of a float: the command, then the float's top three bytes.
[[gnu::always_inline]] inline std::uint32_t float_word(std::uint32_t command, float v) { return (command << 24u) | (bits(v) >> 8u); }
// count leading zeros (clz of 0 is 32)
[[gnu::always_inline]] inline std::uint32_t clz(std::uint32_t v) { return v == 0u ? 32u : static_cast<std::uint32_t>(std::countl_zero(v)); }

// Where the walk reads and writes. GuestMem: the game's memory, on the game thread (the native and its check).
// The reader's model packets (d012_model_packet.hpp) bring their own: copies of what the game changes from
// frame to frame, the words in a buffer of their own.
struct GuestMem {
    AotFastView &mem;
    std::uint8_t *ram;
    std::vector<Write> *log;   // (kCheck) every write, to be undone

    [[nodiscard]] std::uint32_t u32(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_load32(psprecomp::aot_host(ram, b), o); }
    [[nodiscard]] std::uint32_t u16(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_load16(psprecomp::aot_host(ram, b), o); }
    [[nodiscard]] std::uint32_t u8(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_load8(psprecomp::aot_host(ram, b), o); }
    [[nodiscard]] float f32(std::uint32_t b, std::int32_t o) const { return psprecomp::aot_at_loadf(psprecomp::aot_host(ram, b), o); }
    [[nodiscard]] std::uint32_t load32(std::uint32_t a) const { return mem.aot_load32(a); }   // the VFPU's and the bypass's
    [[nodiscard]] std::uint32_t lwr(std::uint32_t a, std::uint32_t reg) const { return mem.aot_load_word_right(a, reg); }
    void note(std::uint32_t a, std::uint32_t size) {
        Write x{psprecomp::aot_host(ram, a), size, 0u, 0u};
        std::memcpy(&x.before, x.host, size);
        log->push_back(x);
    }
    void st32(std::uint32_t b, std::int32_t o, std::uint32_t v) {
        if (log != nullptr) note(b + static_cast<std::uint32_t>(o), 4u);
        psprecomp::aot_at_store32(psprecomp::aot_host(ram, b), o, v);
    }
    void st8(std::uint32_t a, std::uint32_t v) {
        if (log != nullptr) note(a, 1u);
        psprecomp::aot_at_store8(psprecomp::aot_host(ram, a), 0, static_cast<std::uint8_t>(v));
    }
};

template <class Mem>
struct DrawT {
    CorpusRuntime *rt;   // (the game thread only: the draw hook, a division trap)
    AllegrexContext &ctx;
    Mem &io;
    std::uint32_t v1 = 0u;   // what the game's code leaves in v1
    bool stopped = false;    // the draw hook didn't come back (the runtime carries on from ctx)

    // Loads.
    [[nodiscard]] std::uint32_t u32(std::uint32_t b, std::int32_t o = 0) const { return io.u32(b, o); }
    [[nodiscard]] std::uint32_t u16(std::uint32_t b, std::int32_t o = 0) const { return io.u16(b, o); }
    [[nodiscard]] std::uint32_t s16(std::uint32_t b, std::int32_t o = 0) const {
        return static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(u16(b, o))));
    }
    [[nodiscard]] std::uint32_t u8(std::uint32_t b, std::int32_t o = 0) const { return io.u8(b, o); }
    [[nodiscard]] std::uint32_t s8(std::uint32_t b, std::int32_t o = 0) const {
        return static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int8_t>(u8(b, o))));
    }
    [[nodiscard]] float f32(std::uint32_t b, std::int32_t o = 0) const { return io.f32(b, o); }

    // The walk's own memory (the context c and the frame f under it): the same loads and stores, but an
    // expansion knows where they are without looking.
    [[nodiscard]] std::uint32_t own32(std::uint32_t b, std::int32_t o = 0) const {
        if constexpr (std::is_same_v<Mem, GuestMem>) return io.u32(b, o);
        else return io.own32(b, o);
    }
    void set_own(std::uint32_t b, std::int32_t o, std::uint32_t v) {
        if constexpr (std::is_same_v<Mem, GuestMem>) io.st32(b, o, v);
        else io.set_own(b, o, v);
    }
    // Stores.
    void st32(std::uint32_t b, std::int32_t o, std::uint32_t v) { io.st32(b, o, v); }
    void st8(std::uint32_t a, std::uint32_t v) { io.st8(a, v); }
    // For the matrix bypass (d012_matrix_bypass.hpp): its View.
    struct View {
        DrawT &d;
        [[nodiscard]] std::uint32_t aot_load32(std::uint32_t a) const { return d.io.load32(a); }
        void aot_store32(std::uint32_t a, std::uint32_t v) const { d.st32(a, 0, v); }
    };

    // lwr at an address one past a word start, into a register holding the command in its top byte.
    [[nodiscard]] std::uint32_t lwr(std::uint32_t a, std::uint32_t reg) { return io.lwr(a, reg); }
    // Twelve lwr-made words from a 4x4 (each row's first three floats) to `list`, the command in each.
    // Returns the last three (t2-t4) like the game's sequence leaves them.
    void matrix_words(std::uint32_t list, std::uint32_t matrix, std::uint32_t command, std::uint32_t &t2,
                      std::uint32_t &t3, std::uint32_t &t4) {
        t2 = t3 = t4 = command << 24u;
        for (std::uint32_t row = 0; row < 4u; ++row) {
            t2 = lwr(matrix + 16u * row + 1u, t2);
            t3 = lwr(matrix + 16u * row + 5u, t3);
            t4 = lwr(matrix + 16u * row + 9u, t4);
            st32(list, static_cast<std::int32_t>(12u * row + 0u), t2);
            st32(list, static_cast<std::int32_t>(12u * row + 4u), t3);
            st32(list, static_cast<std::int32_t>(12u * row + 8u), t4);
        }
    }

    // ---- VFPU (the same context operations as the generated code) ----
    template <std::uint32_t R> void lvq(std::uint32_t a, std::int32_t o = 0) {
        if constexpr (std::is_same_v<Mem, GuestMem>) return ctx.template load_vfpu_quad_ct<R>(io.mem, a, o);
        a += static_cast<std::uint32_t>(o);
        float v[4]{as_float(io.load32(a + 0u)), as_float(io.load32(a + 4u)), as_float(io.load32(a + 8u)),
                   as_float(io.load32(a + 12u))};
        ctx.write_vfpu_vector_ct<R, 4u>(v);
    }
    template <std::uint32_t R> void svq(std::uint32_t a, std::int32_t o = 0) {
        if constexpr (std::is_same_v<Mem, GuestMem>)
            if (io.log == nullptr) return ctx.template store_vfpu_quad_ct<R>(io.mem, a, o);
        float v[4]{};
        ctx.read_vfpu_vector_ct<R, 4u>(v);
        for (std::int32_t i = 0; i < 4; ++i) st32(a, o + i * 4, bits(v[i]));
    }
    template <std::uint32_t R0> void lvm(std::uint32_t a) {
        lvq<R0 + 0u>(a);
        lvq<R0 + 1u>(a, 16);
        lvq<R0 + 2u>(a, 32);
        lvq<R0 + 3u>(a, 48);
    }
    void store_m000(std::uint32_t d) {
        svq<0u>(d);
        svq<1u>(d, 16);
        svq<2u>(d, 32);
        svq<3u>(d, 48);
    }
    // 0x089BA200: d = a times b.
    void multiply(std::uint32_t d, std::uint32_t a, std::uint32_t b) {
        lvm<4u>(a);
        lvm<8u>(b);
        ctx.execute_vfpu_vmmul_ct<32u, 8u, 36u, 4u>();
        store_m000(d);
    }
    // 0x089BA240: d = a with its rows scaled by v.w and translated by v (v.w row).
    void scale_translate(std::uint32_t d, std::uint32_t a, std::uint32_t v) {
        lvm<4u>(a);
        lvq<11u>(v);
        ctx.execute_vfpu_vscl_ct<0u, 4u, 107u, 4u>();
        ctx.execute_vfpu_vscl_ct<1u, 5u, 107u, 4u, 228u, 228u, 0u>();
        ctx.execute_vfpu_vscl_ct<2u, 6u, 107u, 4u, 228u, 228u, 0u>();
        ctx.execute_vfpu_vtfm_ct<3u, 36u, 11u, 4u, 4u, 3u>();
        store_m000(d);
    }
    // 0x089BA280: d = a with rows 0 and 1 scaled by v.x and v.y and the translation transformed.
    void scale_xy(std::uint32_t d, std::uint32_t a, std::uint32_t v) {
        lvm<4u>(a);
        lvq<11u>(v);
        ctx.execute_vfpu_vscl_ct<0u, 4u, 75u, 4u>();
        ctx.execute_vfpu_vscl_ct<1u, 5u, 107u, 4u, 228u, 228u, 0u>();
        ctx.vfpu_ctrl[2u] = 0x00000300u;
        {
            float value[4]{};
            value[3u] = 1.0f;
            ctx.write_vfpu_vector_with_destination_prefix_ct<11u, 4u, 768u>(value);
        }
        ctx.execute_vfpu_vtfm_ct<3u, 36u, 11u, 4u, 4u, 4u>();
        svq<0u>(d);
        svq<1u>(d, 16);
        svq<6u>(d, 32);
        svq<3u>(d, 48);
    }
    // 0x089BA2C4: a bone's matrix: d = (b with its rows scaled by the scale its translation gets from v) times a.
    void bone(std::uint32_t d, std::uint32_t a, std::uint32_t b, std::uint32_t v) {
        lvq<12u>(v);
        lvm<0u>(b);
        lvm<4u>(a);
        ctx.execute_vfpu_vtfm_ct<11u, 32u, 12u, 4u, 4u, 3u>();
        ctx.execute_vfpu_vscl_ct<8u, 0u, 108u, 4u, 228u, 228u, 0u>();
        ctx.execute_vfpu_vscl_ct<9u, 1u, 108u, 4u, 228u, 228u, 0u>();
        ctx.execute_vfpu_vscl_ct<10u, 2u, 108u, 4u, 228u, 228u, 0u>();
        ctx.execute_vfpu_vmmul_ct<32u, 8u, 36u, 4u>();
        store_m000(d);
    }
    // 0x089BA318: d = a's 3x3 with each row normalized, no translation.
    void normalize(std::uint32_t d, std::uint32_t a) {
        lvq<4u>(a);
        lvq<5u>(a, 16);
        lvq<6u>(a, 32);
        ctx.execute_vfpu_vdot_ct<8u, 4u, 4u, 3u>();
        ctx.execute_vfpu_vdot_ct<40u, 5u, 5u, 3u, 228u, 228u, 0u>();
        ctx.execute_vfpu_vdot_ct<72u, 6u, 6u, 3u, 228u, 228u, 0u>();
        {
            float s[4]{}, r[4]{};
            ctx.read_vfpu_vector_ct<8u, 3u>(s);
            for (std::uint32_t i = 0; i < 3u; ++i) r[i] = psprecomp::psp_maths::vrsq(s[i]);
            ctx.write_vfpu_vector_ct<8u, 3u>(r);
        }
        ctx.execute_vfpu_vscl_ct<0u, 4u, 8u, 4u, 228u, 228u, 0u>();
        ctx.execute_vfpu_vscl_ct<1u, 5u, 40u, 4u, 228u, 228u, 0u>();
        ctx.execute_vfpu_vscl_ct<2u, 6u, 72u, 4u, 228u, 228u, 0u>();
        {
            float value[4]{};
            value[3u] = 1.0f;
            ctx.write_vfpu_vector_ct<3u, 4u>(value);
        }
        store_m000(d);
    }
    // 0x089BA3F0: d.xy = a.xy * b.zw + b.xy (a texture offset applied to a scale/offset pair). Returns d.
    std::uint32_t uv(std::uint32_t d, std::uint32_t a, std::uint32_t b) {
        lvq<1u>(a);
        lvq<2u>(b);
        ctx.vfpu_ctrl[1u] = 0x000000EEu;
        {
            float s[4]{}, t[4]{}, r[4]{};
            ctx.read_vfpu_vector_ct<2u, 4u>(s);
            ctx.read_vfpu_vector_with_source_prefix_ct<1u, 4u, 1u, 238u>(t);
            for (std::uint32_t i = 0; i < 4u; ++i) r[i] = s[i] * t[i];
            ctx.write_vfpu_vector_ct<0u, 4u>(r);
            ctx.eat_vfpu_prefixes();
        }
        {
            float s[4]{}, t[4]{}, r[4]{};
            ctx.read_vfpu_vector_ct<0u, 2u>(s);
            ctx.read_vfpu_vector_ct<1u, 2u>(t);
            for (std::uint32_t i = 0; i < 2u; ++i) r[i] = s[i] + t[i];
            ctx.write_vfpu_vector_ct<0u, 2u>(r);
        }
        svq<0u>(d);
        return d;
    }
    // 0x089BA430: [d] = the RGBA8 colour [a] times the colour [b] (each channel x*y/255, truncated).
    void modulate(std::uint32_t d, std::uint32_t a, std::uint32_t b) {
        ctx.set_vfpu_scalar_bits_ct<1u>(u32(a));
        ctx.set_vfpu_scalar_bits_ct<2u>(u32(b));
        ctx.execute_vfpu_vx2i(1u, 1u, 1u, 0u);
        ctx.execute_vfpu_vx2i(2u, 2u, 1u, 0u);
        for (const std::uint32_t r : {1u, 2u}) {
            float s[4]{}, out[4]{};
            if (r == 1u) ctx.read_vfpu_vector_ct<1u, 4u>(s);
            else ctx.read_vfpu_vector_ct<2u, 4u>(s);
            const float scale = std::ldexp(1.0f, -31);
            for (std::uint32_t i = 0; i < 4u; ++i) out[i] = static_cast<float>(static_cast<std::int32_t>(bits(s[i]))) * scale;
            if (r == 1u) ctx.write_vfpu_vector_ct<1u, 4u>(out);
            else ctx.write_vfpu_vector_ct<2u, 4u>(out);
        }
        {
            float s[4]{}, t[4]{}, r[4]{};
            ctx.read_vfpu_vector_ct<1u, 4u>(s);
            ctx.read_vfpu_vector_ct<2u, 4u>(t);
            for (std::uint32_t i = 0; i < 4u; ++i) r[i] = s[i] * t[i];
            ctx.write_vfpu_vector_ct<0u, 4u>(r);
        }
        {
            const float value[1]{255.0f};
            ctx.write_vfpu_vector_ct<1u, 1u>(value);
        }
        ctx.execute_vfpu_vscl_ct<0u, 0u, 1u, 4u, 228u, 228u, 0u>();
        {   // vf2iz.q C000, C000, 23
            float s[4]{};
            std::int32_t r[4]{};
            ctx.read_vfpu_vector_ct<0u, 4u>(s);
            const float scale = std::ldexp(1.0f, 23);
            for (std::uint32_t i = 0; i < 4u; ++i) {
                if (std::isnan(s[i])) {
                    r[i] = std::numeric_limits<std::int32_t>::max();
                    continue;
                }
                const double scaled = static_cast<double>(s[i] * scale);
                if (scaled > static_cast<double>(std::numeric_limits<std::int32_t>::max())) r[i] = std::numeric_limits<std::int32_t>::max();
                else if (scaled <= static_cast<double>(std::numeric_limits<std::int32_t>::min())) r[i] = std::numeric_limits<std::int32_t>::min();
                else r[i] = static_cast<std::int32_t>(std::trunc(scaled));
            }
            const std::uint32_t prefix = ctx.vfpu_ctrl[2];
            for (std::uint32_t i = 0; i < 4u; ++i)
                if (((prefix >> (8u + i)) & 1u) == 0u)
                    ctx.vfpu[AllegrexContext::vfpu_vector_lane_index(0u, 4u, i)] = as_float(static_cast<std::uint32_t>(r[i]));
            ctx.eat_vfpu_prefixes();
        }
        ctx.execute_vfpu_vi2uc(0u, 0u, 4u);
        st32(d, 0, ctx.vfpu_scalar_bits_ct<0u>());
    }

    // ---- the graphics library ----
    // 0x089A1508 (through 0x089A04F4): matrix kind 0 (projection, 16 words), 1 (view), 2 (world) or 3
    // (texture) from m into the current list.
    void upload(std::uint32_t kind, std::uint32_t m) {
        const std::uint32_t list = u32(kList);
        static constexpr std::uint32_t kNumber[4] = {0x3Eu, 0x3Cu, 0x3Au, 0x40u};
        if (kind > 3u) {
            v1 = static_cast<std::int32_t>(kind) < 2 ? 1u : 0u;
            return;
        }
        v1 = kind < 2u ? 1u : 0u;
        const std::uint32_t p = u32(list, 8);
        const std::uint32_t command = kNumber[kind];
        st32(p, 0, command << 24u);
        if (kind == 0u) {
            for (std::uint32_t row = 0; row < 4u; ++row) {
                std::uint32_t w[4];
                for (std::uint32_t k = 0; k < 4u; ++k) w[k] = lwr(m + 16u * row + 4u * k + 1u, (command + 1u) << 24u);
                for (std::uint32_t k = 0; k < 4u; ++k) st32(p, static_cast<std::int32_t>(4u + 16u * row + 4u * k), w[k]);
            }
            st32(list, 8, p + 68u);
            return;
        }
        std::uint32_t t2, t3, t4;
        matrix_words(p + 4u, m, command + 1u, t2, t3, t4);
        st32(list, 8, p + 52u);
    }
    // 0x089A2B3C (through 0x089A25C0): the pending matrix uploads.
    void flush_matrices() {
        for (std::uint32_t kind = 0; kind < 4u; ++kind) {
            if (u32(kMatrixDirty + 4u * kind) == 0u) continue;
            st32(kMatrixSlots + 12u * u32(kMatrixIndex), 8, u32(kMatrixNow));
            const std::uint32_t m = u32(kMatrixSlots + 12u * kind, 8);
            if (m != 0u) upload(kind, m);
            st32(kMatrixDirty + 4u * kind, 0, 0u);
        }
    }
    // 0x089A296C: select matrix kind k (if it has one).
    void select_matrix(std::uint32_t k) {
        st32(kMatrixSlots + 12u * u32(kMatrixIndex), 8, u32(kMatrixNow));
        const std::uint32_t m = u32(kMatrixSlots + 12u * k, 8);
        if (m != 0u) {
            st32(kMatrixIndex, 0, k);
            st32(kMatrixNow, 0, m);
        }
    }
    // 0x089A2568: upload the selected matrix again.
    void reupload() {
        v1 = 0x09AF0000u;
        const std::uint32_t k = u32(kMatrixIndex), m = u32(kMatrixNow);
        st32(kMatrixSlots + 12u * k, 8, m);
        if (m != 0u) upload(k, m);
    }

    // ---- the list writers next to 0x089B2DE8 (the context's +0 is the write pointer) ----
    void put(std::uint32_t c, std::uint32_t word) {   // 0x089B2DD0 (data only) / 0x089B2DBC (0)
        const std::uint32_t p = own32(c);
        set_own(c, 0, p + 4u);
        st32(p, 0, word);
    }
    void put_data(std::uint32_t c, std::uint32_t data) { put(c, data & 0x00FFFFFFu); }
    // 0x089B2D64 (0xDB) / 0x089B2D90 (0xDC): a, b, cc packed under the command.
    void put_packed(std::uint32_t c, std::uint32_t command, std::uint32_t a, std::uint32_t b, std::uint32_t cc) {
        put(c, (command << 24u) | (cc << 16u) | (b << 8u) | a);
    }

    // A table entry: an address as is, or an index into the model's table (16-byte entries) when it fits.
    std::uint32_t resolve(std::uint32_t model, std::uint32_t value, std::int32_t count_at, std::int32_t table_at) {
        if (((value + 1u) & 0xFFFF0000u) != 0u) return value;
        if ((value & 0xFFFFu) < u16(model, count_at)) return u32(model, table_at) + (value << 4u);
        return 0u;
    }

    // 0x089B2DE8 and its pieces.
    std::uint32_t part(std::uint32_t c, std::uint32_t model, std::uint32_t state, std::uint32_t number);
    std::uint32_t primitive(std::uint32_t c, std::uint32_t model, std::uint32_t s0, float one);
    void bones(std::uint32_t c, std::uint32_t s3);
    void states(std::uint32_t c, std::uint32_t model, std::uint32_t s3, float one);
    // 0x089BD8CC.
    std::uint32_t texture(std::uint32_t material, std::uint32_t list_at, std::uint32_t room_at, std::uint32_t flags);
    // 0x089B4480 and 0x089B46F8.
    std::uint32_t parts(std::uint32_t sp, std::uint32_t model, std::uint32_t list_at, std::uint32_t room_at,
                        std::uint32_t flags, std::uint32_t chosen, std::uint32_t count, std::uint32_t stride);
    std::uint32_t draw(std::uint32_t sp, std::uint32_t model, std::uint32_t flags, std::uint32_t chosen,
                       std::uint32_t count, std::uint32_t stride);

    // A word, then the pointer (most of 0x089B2DE8's own writes).
    void emit(std::uint32_t c, std::uint32_t word) {
        const std::uint32_t p = own32(c);
        st32(p, 0, word);
        set_own(c, 0, p + 4u);
    }
};
using Draw = DrawT<GuestMem>;

}  // namespace d012::draw

// Model packets (d012_model_packet.hpp): the game thread's part, which DrawT::draw calls.
namespace d012::packet {
#if defined(D012_PACKET_TEST)
inline bool g_model_packets = true;   // (packet_test.cpp compares with and without)
#else
inline constexpr bool g_model_packets = true;
#endif
template <class D>
std::uint32_t write(D &d, std::uint32_t f, std::uint32_t model, std::uint32_t flags, std::uint32_t chosen,
                    std::uint32_t count, std::uint32_t stride);
}  // namespace d012::packet

#include "d012_native_draw_part.hpp"
#include "d012_native_draw_texture.hpp"

namespace d012::draw {

// 0x089B4480(model, list_at, room_at, flags, chosen, count, stride): the parts, between the context's set-up
// and the closing words. sp is 0x089B4480's caller's.
template <class Mem>
inline std::uint32_t DrawT<Mem>::parts(std::uint32_t sp, std::uint32_t model, std::uint32_t list_at, std::uint32_t room_at,
                                 std::uint32_t flags, std::uint32_t chosen, std::uint32_t count, std::uint32_t stride) {
    const std::uint32_t c = sp - 512u;
    if (model == 0u) return 0u;
    {   // 0x089B2C1C
        std::uint32_t start = 0u, end = 0u;
        if (list_at != 0u) {
            start = u32(list_at);
            if (start != 0u) end = room_at != 0u ? (u32(room_at) & ~3u) + start : 0xFFFFFFFCu;
        }
        st32(c, 12, flags);
        st32(c, 4, start);
        st32(c, 8, end);
        st32(c, 0, start);
    }
    const std::uint32_t f = u32(c, 12);
    std::uint32_t mask = u32(model, 60);
    if ((f & 2u) == 0u) mask &= ~0x000F0000u;
    if ((f & 4u) == 0u) mask &= 0xF00F0000u;
    if ((f & 8u) == 0u) mask &= ~0x80000000u;
    if ((f & 1u) == 0u) mask &= ~0x40000000u;
    st32(c, 52, 0xFFFFFFFFu);
    st32(c, 56, mask);
    st32(c, 16, model);
    st32(c, 44, 0u);
    st32(c, 48, 0u);
    st32(c, 60, 0u);
    st32(c, 64, 0u);
    st32(c, 68, 0u);
    st32(c, 72, 0u);
    const std::uint32_t hook = (u32(model, 48) & 0x100u) != 0u ? u32(kDrawHook) : 0u;
    const std::uint32_t scale = u32(model, 76);
    st32(c, 80, hook);
    st32(c, 88, scale);
    st32(c, 84, 0u);

    std::uint32_t at, n, step;
    if (chosen != 0u) {
        at = chosen;
        n = count;
        step = stride != 0u ? stride : 2u;
    } else {
        const std::uint32_t total = u16(model, 88);
        const std::uint32_t first = (f & 0x100u) != 0u ? total : 0u;
        const std::uint32_t second = (f & 0x200u) != 0u ? u16(model, 90) : 0u;
        at = u32(model, 84) + (total - first) * 2u;
        n = first + second;
        step = 2u;
    }
    std::uint32_t last = 0xFFFFFFFFu;
    if (static_cast<std::int32_t>(n) > 0) {
        for (std::uint32_t i = 0; i != n; ++i) {
            const std::uint32_t number = s16(at);
            st32(c, 20, u32(model, 12) + (number << 8u));
            at += step;
            last = part(c, model, last, number);
            if (stopped) return 0u;
        }
    }
    {
        const std::uint32_t list = u32(c, 0);
        const std::uint32_t w = u32(kCloseMaterial) >> 8u;
        st32(list, 0, 0x4A000000u);
        st32(list, 4, 0x4B000000u);
        st32(list, 8, 0x48000000u | w);
        st32(list, 12, 0x49000000u | w);
        st32(c, 0, list + 16u);
    }
    // 0x089B2C5C
    const std::uint32_t p = u32(c, 0), end = u32(c, 8);
    if (list_at != 0u) {
        if (end < p) return 0u;
        st32(list_at, 0, p);
    }
    if (room_at != 0u) st32(room_at, 0, end - p);
    return p - u32(c, 4);
}

// 0x089B46F8(model, flags, chosen, count, stride). sp is the caller's.
template <class Mem>
inline std::uint32_t DrawT<Mem>::draw(std::uint32_t sp, std::uint32_t model, std::uint32_t flags, std::uint32_t chosen,
                                std::uint32_t count, std::uint32_t stride) {
    const std::uint32_t f = sp - 48u;
    flush_matrices();
    {   // 0x089A0144
        const std::uint32_t list = u32(kList);
        st32(f, 0, u32(list, 12) - (u32(list, 8) - u32(list, 4)));
    }
    st32(f, 4, u32(u32(kList), 8));
    std::uint32_t r = 0u;
    if constexpr (std::is_same_v<Mem, GuestMem> && !kCheck)   // a packet for the list reader (d012_model_packet.hpp)
        if (packet::g_model_packets) r = packet::write(*this, f, model, flags, chosen, count, stride);
    if (r == 0u) r = parts(f, model, f + 4u, f, flags, chosen, count, stride);
    if (stopped) return 0u;
    st32(u32(kList), 8, u32(f, 4));   // 0x089A0180
    select_matrix(2u);
    reupload();
    return r;
}

struct CheckState {
    std::uint32_t calls = 0, compared = 0, different = 0, hooked = 0;
    bool inside = false;   // the generated code is running for the comparison: decline
    std::vector<Write> log;
};
inline CheckState &check_state() {
    static CheckState s;
    return s;
}

[[gnu::always_inline]] inline bool same_bits(float a, float b) {
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b) || (a != a && b != b);
}

}  // namespace d012::draw

namespace d012 {

// 0x089B46F8, entered at its start.
inline bool native_089B46F8(psprecomp::CorpusRuntime &rt, psprecomp::AllegrexContext &ctx,
                            psprecomp::AotFastView &memory) {
    if (!natives_on()) return false;
    using namespace draw;
    const std::uint32_t ra = ctx.gpr[31], sp = ctx.gpr[29];
    const auto run = [&](std::vector<Write> *log, std::uint32_t &v1) {
        GuestMem gm{memory, memory.ram_base(), log};
        Draw d{&rt, ctx, gm};
        const std::uint32_t v0 = d.draw(sp, ctx.gpr[4], ctx.gpr[5], ctx.gpr[6], ctx.gpr[7], ctx.gpr[8]);
        v1 = d.v1;
        return std::pair<std::uint32_t, bool>{v0, d.stopped};
    };
    if constexpr (!kCheck) {
        std::uint32_t v1 = 0u;
        const auto [v0, stopped] = run(nullptr, v1);
        if (stopped) return true;   // the runtime carries on from ctx
        ctx.gpr[2] = v0;
        ctx.gpr[3] = v1;
        ctx.gpr[29] = sp;
        ctx.pc = ra;
        return true;
    } else {
        CheckState &s = check_state();
        if (s.inside) return false;
        {   // models whose draw hook would run: left to the generated code
            GuestMem gm{memory, memory.ram_base(), nullptr};
            Draw d{&rt, ctx, gm};
            const std::uint32_t model = ctx.gpr[4];
            if (model != 0u && (d.u32(model, 48) & 0x100u) != 0u && d.u32(kDrawHook) != 0u) {
                ++s.hooked;
                return false;
            }
        }
        if ((++s.calls & 4095u) == 0u)
            ::portablekit::log_printf("[draw-check] %u calls: %u compared, %u different, %u left to the game (draw hook)\n",
                                      s.calls, s.compared, s.different, s.hooked);
        const AllegrexContext entry = ctx;
        s.log.clear();
        std::uint32_t v1 = 0u;
        const auto [v0, stopped] = run(&s.log, v1);
        const AllegrexContext mine = ctx;
        for (Write &x : s.log) std::memcpy(&x.after, x.host, x.size);
        for (auto x = s.log.rbegin(); x != s.log.rend(); ++x) std::memcpy(x->host, &x->before, x->size);
        ctx = entry;
        ctx.pc = 0x089B46F8u;
        s.inside = true;
        const bool ok = rt.invoke_chained_call(ctx, &memory) && ctx.pc == ra;
        s.inside = false;
        if (!ok || stopped) return true;
        ++s.compared;
        const char *what = nullptr;
        if (ctx.gpr[2] != v0) what = "v0";
        else if (ctx.gpr[3] != v1) what = "v1";
        else if (ctx.fpu_condition() != mine.fpu_condition()) what = "the FPU condition";
        else if (ctx.hi != mine.hi || ctx.lo != mine.lo) what = "hi/lo";
        else if (ctx.vfpu_ctrl != mine.vfpu_ctrl) what = "VFPU control";
        else {
            for (int k = 0; k < 128 && what == nullptr; ++k)
                if (!same_bits(ctx.vfpu[k], mine.vfpu[k])) what = "VFPU";
            for (const Write &x : s.log) {
                if (what != nullptr) break;
                std::uint32_t now = 0u;
                std::memcpy(&now, x.host, x.size);
                if (now != x.after) what = "memory";
            }
        }
        if (what != nullptr) {
            ++s.different;
            if (s.different <= 5u)
                ::portablekit::log_printf("[draw-check] call %u (%u writes): %s differ\n", s.calls,
                                          static_cast<unsigned>(s.log.size()), what);
        }
        return true;
    }
}

}  // namespace d012

#include "d012_model_packet.hpp"
