// 0x088D16F4's quad loop by hand (d012_native_088D16F4.hpp) against the game's statements for it, on random
// elements: both run on the same memory, and the vertices, the colour slots, the vertex and batch counts,
// f20/f22 and every VFPU lane are compared (test 329's check on the Vita, done here). Random: the corner path (offset, offset and scale,
// the matrix with and without the part's scale), the colour path (fixed, one colour, per corner), flips, rects
// inside and past the table (past it reads the rect at address 0), 1-12 quads, floats with NaN, infinity,
// signed zeros and values past the int range, VFPU prefixes pending or not.
// Usage: sprites_test [cases] [seed]. Built by sprites_test.sh against the local generated code (the
// statements are extracted from it: not in the source tree).
#include "fast_prelude.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <random>
#include <vector>
#include "psprecomp/corpus_abi.hpp"
#include "d012_hot_natives.hpp"
using namespace psprecomp;

namespace {
std::mt19937 g_rng;
std::uint32_t pick(std::uint32_t n) { return static_cast<std::uint32_t>(g_rng() % n); }
float any_float() {
    switch (pick(16)) {
    case 0: return std::numeric_limits<float>::quiet_NaN();
    case 1: return pick(2) ? std::numeric_limits<float>::infinity() : -std::numeric_limits<float>::infinity();
    case 2: return pick(2) ? 0.0f : -0.0f;
    case 3: return (pick(2) ? 1.0f : -1.0f) * std::ldexp(1.0f, 28 + static_cast<int>(pick(6)));
    case 4: return 1.0f;
    case 5: return static_cast<float>(static_cast<int>(pick(400)) - 200) + 0.5f;
    default: return std::uniform_real_distribution<float>(-300.0f, 300.0f)(g_rng);
    }
}
std::uint32_t bits(float v) { return std::bit_cast<std::uint32_t>(v); }
}  // namespace

int main(int argc, char **argv) {
    const unsigned cases = argc > 1 ? static_cast<unsigned>(std::atoi(argv[1])) : 20000u;
    g_rng.seed(argc > 2 ? static_cast<unsigned>(std::atoi(argv[2])) : 1u);
    std::vector<std::uint8_t> mem((64u << 20u) + (1u << 20u));
    std::uint8_t *const ram = mem.data();
    AotFastView view(nullptr, nullptr, ram, 0x03FFFFFFu, 0x03FFFFFEu, 0x03FFFFFCu, false);
    const d012::sprites::Guest g{ram};
    constexpr std::uint32_t f = 0x09F00000u - 384u, table = 0x08A00000u, rects = 0x08A01000u, list = 0x08A10000u,
                            quads = 0x08A20000u, material = 0x08A30000u, part = 0x08A40000u, matrix = 0x08A50000u;
    unsigned counted[4] = {}, quads_compared = 0, different = 0, by_statements = 0;
    std::vector<std::uint8_t> vertices, before(384);
    for (unsigned n = 0; n < cases; ++n) {
        AllegrexContext ctx{};
        for (float &v : ctx.vfpu) v = any_float();
        ctx.vfpu_ctrl[0] = ctx.vfpu_ctrl[1] = 0xE4u;
        if (pick(20) == 0) ctx.vfpu_ctrl[pick(3)] ^= 1u + pick(200);
        // Low memory: the rect read when the index is past the table.
        for (std::uint32_t k = 0; k < 32u; ++k) ram[k] = static_cast<std::uint8_t>(g_rng());
        // The frame.
        const std::uint32_t colour_range = pick(3) == 0 ? 0xFFFFFFFFu : 300u;
        for (int k = 0; k < 4; ++k) g.w32(f, 4 * k, colour_range == 300u ? pick(300) : static_cast<std::uint32_t>(g_rng()));
        for (int k = 144; k < 160; ++k) g.w8(f, k, g_rng());
        g.w32(f, 88, 0u); g.w32(f, 92, 0x3F800000u); g.w32(f, 104, 0u); g.w32(f, 108, 0x3F800000u);
        g.w32(f, 120, 0u); g.w32(f, 124, 0x3F800000u); g.w32(f, 136, 0u); g.w32(f, 140, 0x3F800000u);
        for (int k : {208, 212, 224, 228, 232, 236}) g.wf(f, k, any_float());
        g.w32(f, 300, table);
        const std::uint32_t start = pick(40);
        g.w32(f, 304, start * 4u);
        g.w8(f, 316, pick(2));
        g.w32(f, 320, list);
        g.w8(f, 324, pick(3) == 0 ? 1u : 0u);
        // The rect table: entries (kind, offset from the table's base), 24-byte rects.
        const std::uint32_t count = pick(12);
        g.w32(table, 32, count);
        g.w32(table, 0, rects);
        for (std::uint32_t k = 0; k < count; ++k) {
            g.w16(rects + 4u * k, 0, pick(3));
            g.w16(rects + 4u * k, 2, 0x100u + 24u * k);
            for (int b = 0; b < 24; ++b) g.w8(rects + 0x100u + 24u * k, b, g_rng());
        }
        // The quads.
        const std::uint32_t nq = 1u + pick(12);
        g.w32(list, 0, nq);
        g.w32(list, 4, quads);
        for (std::uint32_t q = 0; q < nq; ++q) {
            g.w8(quads + 10u * q, 0, pick(8));
            g.w8(quads + 10u * q, 1, pick(count + 3u));
            for (int k = 0; k < 4; ++k)
                g.w16(quads + 10u * q, 2 + 2 * k, pick(4) == 0 ? g_rng() : static_cast<std::uint32_t>(static_cast<int>(pick(600)) - 300));
        }
        const std::uint32_t mflags = pick(2) * 4u | pick(2) * 16u;
        g.w16(material, 6, mflags);
        g.w16(part, 32, pick(2) * 1024u);
        g.wf(part, 24, any_float());
        g.wf(part, 28, pick(2) ? g.f32(part, 24) : any_float());
        for (int k = 0; k < 16; ++k) g.wf(matrix, 4 * k, pick(4) == 0 ? any_float() : std::uniform_real_distribution<float>(-2.0f, 2.0f)(g_rng));
        d012::sprites::Regs r{0x08B00000u, 0x08A60000u, part, material, matrix + 0u, pick(10), 0x08A70000u, pick(0x10000u),
                              pick(50), any_float(), any_float()};
        const bool flat = (mflags & 16u) != 0u && g.u8(f, 324) == 0u;
        ++counted[flat ? (g.u8(f, 316) ? 0 : 1) : (g.u16(part, 32) ? 2 : 3)];
        const std::int32_t last = static_cast<std::int32_t>(nq) - 1;
        if (!flat && !ctx.vfpu_prefixes_default()) {   // the native runs the statements alone
            ++by_statements;
            continue;
        }
        // The hand-written loop first (on a copy of the frame and the VFPU), then the statements.
        const std::uint32_t at = r.s0 + (g.u32(f, 304) << 4u);
        std::memcpy(before.data(), g.host(f), 384);
        d012::sprites::Regs mine = r;
        AllegrexContext predicted = ctx;
        d012::sprites::element_quads(g, predicted, view, f, mine, last, flat);
        vertices.assign(g.host(at), g.host(at) + nq * 64u);
        std::uint8_t colours[16];
        std::memcpy(colours, g.host(f) + 144, 16);
        const std::uint32_t mine_count = g.u32(f, 304);
        std::memcpy(g.host(f), before.data(), 384);
        d012::sprites::quads_statements(ctx, view, f, r, last);
        quads_compared += nq;
        const char *what = nullptr;
        if (std::memcmp(vertices.data(), g.host(at), nq * 64u) != 0) what = "vertices";
        else if (std::memcmp(colours, g.host(f) + 144, 16) != 0) what = "colours";
        else if (mine_count != g.u32(f, 304)) what = "vertex count";
        else if (mine.s5 != r.s5) what = "batch count";
        else if (bits(mine.f20) != bits(r.f20) || bits(mine.f22) != bits(r.f22)) what = "f20/f22";
        else {
            for (int k = 0; k < 128 && what == nullptr; ++k)
                if (bits(predicted.vfpu[k]) != bits(ctx.vfpu[k]) &&
                    !(predicted.vfpu[k] != predicted.vfpu[k] && ctx.vfpu[k] != ctx.vfpu[k]))
                    what = "VFPU";
            if (what == nullptr && predicted.vfpu_ctrl != ctx.vfpu_ctrl) what = "VFPU control";
        }
        if (what != nullptr && ++different <= 5u)
            std::printf("case %u (%u quads, %s): %s differ\n", n, nq, flat ? "flat" : "matrix", what);
    }
    std::printf("sprites_test: %u elements (offset %u, offset and scale %u, matrix %u, matrix and scale %u), %u quads "
                "compared, %u different, %u by the statements alone (a VFPU prefix)\n",
                cases, counted[0], counted[1], counted[2], counted[3], quads_compared, different, by_statements);
    return different == 0u ? 0 : 1;
}
