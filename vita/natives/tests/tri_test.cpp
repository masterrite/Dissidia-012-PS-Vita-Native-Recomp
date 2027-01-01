// The wall-contact callback's triangle test 0x08860230 (with 0x0885FE94) and the segment's nearest point
// 0x0886871C, written by hand (d012_native_tri.hpp), against the generated code, bit for bit: v0 and the words
// written, every VFPU lane and the condition register (two NaNs count as the same value, as in the other
// harnesses; the VFPU starts random). The generated functions run with
// the vector helpers they call (their generated units, registered with a small runtime of the test's own).
// Cases: random triangle pairs (apart, crossing, touching at a corner or along an edge, on one plane, one
// degenerate, corners within 1e-6 of the other's plane, the fourth lanes 1 or random, the snap table zero or
// not); segments and points (the point on an end, the ends equal, before, inside and past the segment).
// Usage: tri_test [cases] [seed] [which: 1 triangles, 2 nearest point; default 3]
// Built by tri_test.sh against the local generated code (made from the game; not part of the source tree).
#include "fast_prelude.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <chrono>
#include <map>
#include <random>
#include <array>
#include <vector>
#include "psprecomp/corpus_abi.hpp"
#include "d012_hot_natives.hpp"
#include "d012_native_tri.hpp"
using namespace psprecomp;

namespace psprecomp {
#include "tri_units.inc"   // void register_recomp_unit_N(CorpusRuntime &); for the units the test links
}

namespace {
std::map<std::uint32_t, CorpusFunction> g_functions;
std::uint32_t g_unknown_pc = 0u;

bool chained_call(CorpusRuntime &rt, AllegrexContext &ctx, AotFastView *) {
    const auto found = g_functions.find(ctx.pc);
    if (found == g_functions.end()) {
        g_unknown_pc = ctx.pc;
        return false;
    }
    found->second(rt, ctx);
    return true;
}
bool chained_unit(CorpusRuntime &rt, AllegrexContext &ctx, std::uint32_t, AotFastView *view) {
    return chained_call(rt, ctx, view);
}
bool starvation_boundary(CorpusRuntime &, AllegrexContext &) { return true; }
[[noreturn]] void fail(const char *what) {
    std::fprintf(stderr, "tri_test: %s\n", what);
    std::exit(2);
}
void unsupported(CorpusRuntime &, std::uint32_t pc, std::uint32_t, const char *reason) {
    std::fprintf(stderr, "unsupported at %08X: %s\n", pc, reason);
    fail("unsupported instruction");
}
void arithmetic_overflow(CorpusRuntime &, std::uint32_t, std::uint32_t) { fail("arithmetic overflow"); }
bool stopped(const CorpusRuntime &) { return false; }
void invoke_import(CorpusRuntime &, std::uint32_t, const char *, std::uint32_t, AllegrexContext &) { fail("import"); }
RuntimeExecutionContextToken capture_context() { return {}; }
bool context_matches(RuntimeExecutionContextToken) { return true; }
void extra(CorpusRuntime &, AllegrexContext &, std::uint32_t, std::uint32_t) { fail("extra instruction"); }
std::uint32_t lwl(CorpusRuntime &, std::uint32_t, std::uint32_t) { fail("lwl"); }
void swl(CorpusRuntime &, std::uint32_t, std::uint32_t) { fail("swl"); }
void register_function(CorpusRuntime &, std::uint32_t address, CorpusFunction function, const char *) {
    g_functions[address] = function;
}
void register_unit(CorpusRuntime &, std::uint32_t, std::uint32_t, std::uint32_t, CorpusFunction, CorpusEntryFunction) {}
void unlabelled(CorpusRuntime &, AllegrexContext &) { fail("unlabelled entry"); }

const CorpusHostApi kApi{0u, chained_call, chained_unit, starvation_boundary, unsupported, arithmetic_overflow,
                         stopped, invoke_import, capture_context, context_matches, extra, lwl, lwl, swl, swl,
                         register_function, register_unit, unlabelled};
const CorpusProcessState kProcess{};

// The exact per-PC chain table, as the port's runtime keeps it: a fixed call between generated functions
// goes straight to its target (invoke_function_direct's fast path), as on the Vita.
constexpr std::uint32_t kChainBase = 0x08800000u, kChainSlots = 0x00080000u;
std::vector<CorpusFunction> g_chain_table(kChainSlots, nullptr);

struct TestRuntime : CorpusRuntime {
    explicit TestRuntime(std::uint8_t *ram) : CorpusRuntime(&kApi, &kProcess) {
        fast_view_ = AotFastView(nullptr, nullptr, ram, 0x03FFFFFFu, 0x03FFFFFEu, 0x03FFFFFCu, false);
        generated_unit_layout_valid_ = false;   // (no unit table: those calls go through the test's map)
        chain_depth_limit_ = 256u;
        chain_table_ = g_chain_table.data();
        chain_table_base_ = kChainBase;
        chain_table_slots_ = kChainSlots;
    }
};

constexpr std::uint32_t kReturn = 0x08800010u;
constexpr std::uint32_t kIn = 0x09000000u, kOut1 = 0x09000100u, kOut2 = 0x09000110u, kStack = 0x09080000u;
constexpr std::uint32_t kTable = 0x09AF84C0u;

struct State {
    std::vector<std::uint8_t> mem = std::vector<std::uint8_t>((64u << 20u) + (1u << 20u));
    std::uint8_t *ram() { return mem.data() + 65536; }
    std::uint8_t *at(std::uint32_t a) { return ram() + (a & 0x03FFFFFFu); }
    void w32(std::uint32_t a, std::uint32_t v) { std::memcpy(at(a), &v, 4); }
    void wf(std::uint32_t a, float v) { std::memcpy(at(a), &v, 4); }
    std::uint32_t r32(std::uint32_t a) { std::uint32_t v; std::memcpy(&v, at(a), 4); return v; }
    AllegrexContext ctx{};
    static constexpr std::uint32_t kPages[][2]{{kIn, 0x1000u}, {kStack - 0x2000u, 0x2000u}, {0x09AF8000u, 0x1000u}};
    void clear() { for (const auto &p : kPages) std::memset(at(p[0]), 0, p[1]); }
};

bool run(State &s, std::uint32_t entry) {
    TestRuntime rt(s.ram());
    s.ctx.pc = entry;
    for (int steps = 0; steps < 100000; ++steps) {
        if (s.ctx.pc == kReturn) return true;
        if (!chained_call(rt, s.ctx, nullptr)) return false;
    }
    return false;
}

struct Random {
    std::mt19937 engine;
    explicit Random(unsigned seed) : engine(seed) {}
    std::uint32_t bits() { return engine(); }
    int below(int n) { return static_cast<int>(engine() % static_cast<unsigned>(n)); }
    bool chance(int percent) { return below(100) < percent; }
    float uniform(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(engine); }
};

using V = std::array<float, 4>;
V point(Random &r, float extent) {
    V p{r.uniform(-extent, extent), r.uniform(-extent, extent), r.uniform(-extent, extent), 1.0f};
    if (r.chance(10)) for (int i = 0; i < 3; ++i) p[i] = std::round(p[i]);
    if (r.chance(5)) p[3] = r.uniform(-2.0f, 2.0f);
    if (r.chance(1)) p[3] = r.chance(50) ? INFINITY : NAN;   // (a fourth lane that reaches a VDOT.Q shows)
    return p;
}
V mix(const V &a, const V &b, float t) {
    return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t, a[3]};
}

// Six corners: A in 0-2, B in 3-5.
void make_triangles(Random &r, V (&v)[6]) {
    const float extent = r.chance(20) ? r.uniform(0.01f, 1.0f) : r.uniform(1.0f, 100.0f);
    for (V &p : v) p = point(r, extent);
    const int shape = r.below(10);
    if (shape < 4) {   // crossing: B's corners on both sides of A's plane, through A's middle
        const V c = mix(mix(v[0], v[1], r.uniform(0.0f, 1.0f)), v[2], r.uniform(0.0f, 0.7f));
        const V n{(v[1][1] - v[0][1]) * (v[2][2] - v[0][2]) - (v[1][2] - v[0][2]) * (v[2][1] - v[0][1]),
                  (v[1][2] - v[0][2]) * (v[2][0] - v[0][0]) - (v[1][0] - v[0][0]) * (v[2][2] - v[0][2]),
                  (v[1][0] - v[0][0]) * (v[2][1] - v[0][1]) - (v[1][1] - v[0][1]) * (v[2][0] - v[0][0]), 0.0f};
        const float s = extent / (std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) + 1e-30f);
        for (int k = 0; k < 3; ++k) {
            const float side = (k == 0 ? 1.0f : -1.0f) * r.uniform(0.05f, 1.0f);
            for (int i = 0; i < 3; ++i) v[3 + k][i] = c[i] + n[i] * s * side + r.uniform(-extent, extent) * 0.5f;
        }
    } else if (shape == 4) {   // a shared corner
        v[3 + r.below(3)] = v[r.below(3)];
    } else if (shape == 5) {   // a shared edge
        const int a = r.below(3);
        v[3] = v[a], v[4] = v[(a + 1) % 3];
    } else if (shape == 6) {   // one plane
        const float z = r.uniform(-extent, extent);
        for (V &p : v) p[2] = z;
    } else if (shape == 7) {   // a degenerate triangle
        const int t = r.below(2) * 3;
        v[t + 1] = v[t + r.below(2) * 2];
        if (r.chance(50)) v[t + 2] = mix(v[t], v[t + 1], r.uniform(0.0f, 1.0f));
    } else if (shape == 8) {   // a corner just off the other's plane
        const int k = 3 + r.below(3);
        V on = mix(mix(v[0], v[1], r.uniform(0.0f, 1.0f)), v[2], r.uniform(0.0f, 1.0f));
        const float tiny = std::ldexp(r.uniform(-1.0f, 1.0f), -18 - r.below(8));
        for (int i = 0; i < 3; ++i) on[i] += tiny;
        v[k] = on;
    }
}

void make_nearest(Random &r, V (&v)[3]) {   // P, Q, X
    const float extent = r.uniform(0.01f, 100.0f);
    for (V &p : v) p = point(r, extent);
    const int shape = r.below(8);
    if (shape == 0) v[2] = v[0];
    else if (shape == 1) v[2] = v[1];
    else if (shape == 2) v[1] = v[0];
    else if (shape == 3) v[2] = mix(v[0], v[1], r.uniform(-0.5f, 1.5f));
    else if (shape == 4) v[2] = mix(v[0], v[1], static_cast<float>(r.below(2)));
    if (r.chance(3)) v[r.below(3)][r.below(3)] = r.chance(50) ? NAN : INFINITY;
}

bool same_bits(std::uint32_t a, std::uint32_t b) {
    if (a == b) return true;
    return (a & 0x7F800000u) == 0x7F800000u && (a & 0x7FFFFFu) && (b & 0x7F800000u) == 0x7F800000u && (b & 0x7FFFFFu);
}
}  // namespace

int main(int argc, char **argv) {
    const int cases = argc > 1 ? std::atoi(argv[1]) : 20000;
    const unsigned seed = argc > 2 ? static_cast<unsigned>(std::atoi(argv[2])) : 1u;
    const int which = argc > 3 ? std::atoi(argv[3]) : 3;
    {
        std::vector<std::uint8_t> scratch(1u << 16u);
        TestRuntime registrar(scratch.data());
#include "tri_units_register.inc"
    }
    for (const auto &[address, function] : g_functions)
        if (address >= kChainBase && address - kChainBase < kChainSlots * 4u) g_chain_table[(address - kChainBase) >> 2u] = function;
    for (std::uint32_t address : {0x08860230u, 0x0885FE94u, 0x0886871Cu})
        if (!g_functions.count(address)) fail("a function the test needs is not linked");
    d012::g_natives_on = false;   // (the generated units' own hooks decline: the generated code runs)
    Random r(seed);
    static State s;
    int compared[2]{}, differ[2]{}, ones = 0;
    for (int n = 0; n < cases; ++n) {
        const int kind = which == 3 ? n % 2 : which - 1;
        s.clear();
        for (std::uint32_t at = kStack - 0x2000u; at < kStack; at += 4u) s.wf(at, r.uniform(-100.0f, 100.0f));
        for (int i = 0; i < 4; ++i) s.wf(kTable + 4u * i, r.chance(80) ? 0.0f : r.uniform(-1e-6f, 1e-6f));
        AllegrexContext &c = s.ctx;
        c = AllegrexContext{};
        for (int i = 1; i < 32; ++i) c.gpr[i] = r.bits();
        for (float &x : c.vfpu) x = r.uniform(-100.0f, 100.0f);   // (what the VFPU held before: the rewrite must leave
        c.vfpu_ctrl[3] = r.bits() & 0x3Fu;                         //  every lane and the condition register as the game's code)
        c.vfpu_ctrl[0] = 0xE4u, c.vfpu_ctrl[1] = 0xE4u, c.vfpu_ctrl[2] = 0u;
        d012::tri::File file;
        file.load(c);
        c.gpr[29] = kStack, c.gpr[31] = kReturn;
        const d012::tri::Mem m{s.ram()};
        std::uint32_t v0 = 0u;
        d012::tri::V4 out1{}, out2{};
        if (kind == 0) {
            V v[6];
            make_triangles(r, v);
            if (r.chance(50)) {   // the other order: B against A
                for (int i = 0; i < 3; ++i) std::swap(v[i], v[3 + i]);
            }
            for (int i = 0; i < 6; ++i) m.put(kIn + 16u * i, v[i]);
            c.gpr[4] = kIn, c.gpr[5] = kIn + 16u, c.gpr[6] = kIn + 32u, c.gpr[7] = kIn + 48u, c.gpr[8] = kIn + 64u,
            c.gpr[9] = kIn + 80u, c.gpr[10] = kOut1, c.gpr[11] = kOut2;
            const d012::tri::V4 a[3]{v[0], v[1], v[2]}, b[3]{v[3], v[4], v[5]};
            v0 = d012::tri::triangles(file, m, a, b, out1, out2);
            m.put(kOut1, {1.5f, 2.5f, 3.5f, 4.5f}), m.put(kOut2, {5.5f, 6.5f, 7.5f, 8.5f});
        } else {
            V v[3];
            make_nearest(r, v);
            for (int i = 0; i < 3; ++i) m.put(kIn + 16u * i, v[i]);
            c.gpr[4] = kOut1, c.gpr[5] = kIn, c.gpr[6] = kIn + 16u, c.gpr[7] = kIn + 32u;
            out1 = d012::tri::nearest(file, v[0], v[1], v[2]);
        }
        const AllegrexContext entry = c;
        if (!run(s, kind == 0 ? 0x08860230u : 0x0886871Cu)) fail("the generated code stopped");
        // The natives' entries (half the cases): from the same entry state they leave v0, the outputs, the VFPU,
        // sp and the return as the generated code did; "Hand-written functions" off makes them decline.
        if (n % 4 < 2) {
            const AllegrexContext after = c;
            const std::uint32_t o1[4]{s.r32(kOut1), s.r32(kOut1 + 4u), s.r32(kOut1 + 8u), s.r32(kOut1 + 12u)};
            const std::uint32_t o2[4]{s.r32(kOut2), s.r32(kOut2 + 4u), s.r32(kOut2 + 8u), s.r32(kOut2 + 12u)};
            if (kind == 0) m.put(kOut1, {1.5f, 2.5f, 3.5f, 4.5f}), m.put(kOut2, {5.5f, 6.5f, 7.5f, 8.5f});
            c = entry;
            c.pc = kind == 0 ? 0x08860230u : 0x0886871Cu;
            d012::g_natives_on = true;
            TestRuntime rt(s.ram());
            AotFastView view = rt.memory().aot_fast_view();
            d012::g_natives_on = false;
            const bool declined = !(kind == 0 ? d012::native_08860230(c, view) : d012::native_0886871C(c, view));
            d012::g_natives_on = true;
            const bool took = kind == 0 ? d012::native_08860230(c, view) : d012::native_0886871C(c, view);
            d012::g_natives_on = false;
            bool ok = declined && took && c.pc == kReturn && (kind != 0 || c.gpr[2] == after.gpr[2]) && c.gpr[29] == after.gpr[29] &&
                      c.vfpu_ctrl[3] == after.vfpu_ctrl[3];
            for (int i = 0; i < 128; ++i)
                ok &= same_bits(std::bit_cast<std::uint32_t>(c.vfpu[i]), std::bit_cast<std::uint32_t>(after.vfpu[i]));
            for (int i = 0; i < 4; ++i) ok &= same_bits(s.r32(kOut1 + 4u * i), o1[i]) && same_bits(s.r32(kOut2 + 4u * i), o2[i]);
            if (!ok) {
                std::fprintf(stderr, "case %d kind %d: the native's entry: declined %d took %d pc %08X v0 %u/%u\n", n, kind,
                             declined, took, c.pc, c.gpr[2], after.gpr[2]);
                fail("the native's entry did not leave what the generated code left");
            }
            c = after;
        }
        ++compared[kind];
        bool bad = false;
        for (int i = 0; i < 128; ++i)
            bad |= !same_bits(std::bit_cast<std::uint32_t>(file.r[i]), std::bit_cast<std::uint32_t>(c.vfpu[i]));
        bad |= file.cc != c.vfpu_ctrl[3];
        if (kind == 0) {
            if (c.gpr[2] != v0) bad = true;
            if (v0 == 1u) {
                ++ones;
                for (int i = 0; i < 4; ++i)
                    bad |= !same_bits(s.r32(kOut1 + 4u * i), std::bit_cast<std::uint32_t>(out1[i])) ||
                           !same_bits(s.r32(kOut2 + 4u * i), std::bit_cast<std::uint32_t>(out2[i]));
            } else {
                bad |= s.r32(kOut1) != std::bit_cast<std::uint32_t>(1.5f) || s.r32(kOut2) != std::bit_cast<std::uint32_t>(5.5f);
            }
        } else {
            for (int i = 0; i < 4; ++i) bad |= !same_bits(s.r32(kOut1 + 4u * i), std::bit_cast<std::uint32_t>(out1[i]));
        }
        if (bad && ++differ[kind] <= 5) {
            std::fprintf(stderr, "case %d (%s): v0 %u / %u\n", n, kind == 0 ? "triangles" : "nearest", c.gpr[2], v0);
            for (int i = 0; i < 4; ++i)
                std::fprintf(stderr, "  %08X %08X | %08X %08X\n", s.r32(kOut1 + 4u * i), std::bit_cast<std::uint32_t>(out1[i]),
                             s.r32(kOut2 + 4u * i), std::bit_cast<std::uint32_t>(out2[i]));
        }
    }
    std::printf("tri_test: triangles 0x08860230 %d compared, %d differ (v0=1 %d); nearest point 0x0886871C %d compared, %d differ\n",
                compared[0], differ[0], ones, compared[1], differ[1]);
    return differ[0] + differ[1] == 0 ? 0 : 1;
}
