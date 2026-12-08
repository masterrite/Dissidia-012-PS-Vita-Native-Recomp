// The hand-written natives (vita/natives/d012_hot_natives.hpp) against the
// generated code they replace, on chosen and random inputs: every register,
// the VFPU and its control registers, the FPU condition, pc and the stack
// bytes around the frame must be the same, to the bit.
//
// reference_08867FEC.inc is 0x08867FEC's generated body, its block stores and
// reloads taken out (here one function keeps everything in locals): the guest
// semantics, unchanged; raw_08867FEC.inc is the body as generated (for the
// timing). Both are made from the game: extract_references.py writes them from
// vita/work/generated before this is built.
#define PSPRECOMP_AOT_RAM_MASK 0x03FFFFFFu
#include "psprecomp/corpus_abi.hpp"
#include "psprecomp/runtime.hpp"
#include "../d012_hot_natives.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <array>
#include <chrono>
#include <vector>

using namespace psprecomp;

namespace {
void reference_08867FEC(AllegrexContext &ctx, AotFastView &aot_mem) {
#define D012_LOCALS(i) std::uint32_t g##i = ctx.gpr[i]; float fr##i = ctx.fpr[i];
    D012_LOCALS(0) D012_LOCALS(1) D012_LOCALS(2) D012_LOCALS(3) D012_LOCALS(4) D012_LOCALS(5) D012_LOCALS(6) D012_LOCALS(7)
    D012_LOCALS(8) D012_LOCALS(9) D012_LOCALS(10) D012_LOCALS(11) D012_LOCALS(12) D012_LOCALS(13) D012_LOCALS(14) D012_LOCALS(15)
    D012_LOCALS(16) D012_LOCALS(17) D012_LOCALS(18) D012_LOCALS(19) D012_LOCALS(20) D012_LOCALS(21) D012_LOCALS(22) D012_LOCALS(23)
    D012_LOCALS(24) D012_LOCALS(25) D012_LOCALS(26) D012_LOCALS(27) D012_LOCALS(28) D012_LOCALS(29) D012_LOCALS(30) D012_LOCALS(31)
    // (Host addressing, test 106: the generated body reaches guest memory
    // through aot_ram, declared at the top of every generated function.)
    [[maybe_unused]] std::uint8_t *const aot_ram = aot_mem.ram_base();
#include "reference_08867FEC.inc"
    g29 = (g29 + static_cast<std::uint32_t>(48));
#define D012_STORE(i) ctx.gpr[i] = g##i; ctx.fpr[i] = fr##i;
    D012_STORE(1) D012_STORE(2) D012_STORE(3) D012_STORE(4) D012_STORE(5) D012_STORE(6) D012_STORE(7) D012_STORE(8)
    D012_STORE(9) D012_STORE(10) D012_STORE(11) D012_STORE(12) D012_STORE(13) D012_STORE(14) D012_STORE(15) D012_STORE(16)
    D012_STORE(17) D012_STORE(18) D012_STORE(19) D012_STORE(20) D012_STORE(21) D012_STORE(22) D012_STORE(23) D012_STORE(24)
    D012_STORE(25) D012_STORE(26) D012_STORE(27) D012_STORE(28) D012_STORE(29) D012_STORE(30) D012_STORE(31)
    ctx.fpr[0] = fr0;
    ctx.pc = g31;
}

// The same body as generated (block mode: each label reloads, each jump
// stores back), for the timing only.
#define PSPRECOMP_RELOAD_GPRS() do { D012_RELOAD(0) D012_RELOAD(1) D012_RELOAD(2) D012_RELOAD(3) D012_RELOAD(4) D012_RELOAD(5) D012_RELOAD(6) D012_RELOAD(7) D012_RELOAD(8) D012_RELOAD(9) D012_RELOAD(10) D012_RELOAD(11) D012_RELOAD(12) D012_RELOAD(13) D012_RELOAD(14) D012_RELOAD(15) D012_RELOAD(16) D012_RELOAD(17) D012_RELOAD(18) D012_RELOAD(19) D012_RELOAD(20) D012_RELOAD(21) D012_RELOAD(22) D012_RELOAD(23) D012_RELOAD(24) D012_RELOAD(25) D012_RELOAD(26) D012_RELOAD(27) D012_RELOAD(28) D012_RELOAD(29) D012_RELOAD(30) D012_RELOAD(31) } while (0)
#define D012_RELOAD(i) g##i = ctx.gpr[i]; fr##i = ctx.fpr[i];
[[gnu::noinline]] void generated_08867FEC(AllegrexContext &ctx, AotFastView &aot_mem) {
    D012_LOCALS(0) D012_LOCALS(1) D012_LOCALS(2) D012_LOCALS(3) D012_LOCALS(4) D012_LOCALS(5) D012_LOCALS(6) D012_LOCALS(7)
    D012_LOCALS(8) D012_LOCALS(9) D012_LOCALS(10) D012_LOCALS(11) D012_LOCALS(12) D012_LOCALS(13) D012_LOCALS(14) D012_LOCALS(15)
    D012_LOCALS(16) D012_LOCALS(17) D012_LOCALS(18) D012_LOCALS(19) D012_LOCALS(20) D012_LOCALS(21) D012_LOCALS(22) D012_LOCALS(23)
    D012_LOCALS(24) D012_LOCALS(25) D012_LOCALS(26) D012_LOCALS(27) D012_LOCALS(28) D012_LOCALS(29) D012_LOCALS(30) D012_LOCALS(31)
    [[maybe_unused]] std::uint8_t *const aot_ram = aot_mem.ram_base();
#include "raw_08867FEC.inc"
    g29 = (g29 + static_cast<std::uint32_t>(48));
    D012_STORE(1) D012_STORE(2) D012_STORE(3) D012_STORE(4) D012_STORE(5) D012_STORE(6) D012_STORE(7) D012_STORE(8)
    D012_STORE(9) D012_STORE(10) D012_STORE(11) D012_STORE(12) D012_STORE(13) D012_STORE(14) D012_STORE(15) D012_STORE(16)
    D012_STORE(17) D012_STORE(18) D012_STORE(19) D012_STORE(20) D012_STORE(21) D012_STORE(22) D012_STORE(23) D012_STORE(24)
    D012_STORE(25) D012_STORE(26) D012_STORE(27) D012_STORE(28) D012_STORE(29) D012_STORE(30) D012_STORE(31)
    ctx.fpr[0] = fr0;
    ctx.pc = g31;
}

constexpr std::uint32_t kSp = 0x08A00000u, kA = 0x08900000u, kB = 0x08900010u, kPi = 0x089C9468u;

struct Machine {
    Runtime rt;
    AllegrexContext ctx{};
};

void seed(Machine &m, std::mt19937 &rng, const float a[4], const float b[4]) {
    for (int i = 1; i < 32; ++i) m.ctx.gpr[i] = static_cast<std::uint32_t>(rng());
    for (int i = 0; i < 32; ++i) m.ctx.fpr[i] = static_cast<float>(static_cast<int>(rng() % 2001u) - 1000) / 7.0f;
    for (float &v : m.ctx.vfpu) v = static_cast<float>(static_cast<int>(rng() % 2001u) - 1000) / 9.0f;
    m.ctx.vfpu_ctrl[0] = 0xE4u; m.ctx.vfpu_ctrl[1] = 0xE4u; m.ctx.vfpu_ctrl[2] = 0u;
    m.ctx.vfpu_ctrl[3] = static_cast<std::uint32_t>(rng()) & 0x3Fu;
    m.ctx.set_fpu_condition((rng() & 1u) != 0u);
    m.ctx.gpr[4] = kA; m.ctx.gpr[5] = kB; m.ctx.gpr[29] = kSp; m.ctx.gpr[31] = 0x08812340u;
    for (std::uint32_t at = kSp - 128u; at < kSp + 64u; at += 4u) m.rt.memory().store32(at, static_cast<std::uint32_t>(rng()));
    for (int i = 0; i < 4; ++i) {
        m.rt.memory().store32(kA + 4u * i, std::bit_cast<std::uint32_t>(a[i]));
        m.rt.memory().store32(kB + 4u * i, std::bit_cast<std::uint32_t>(b[i]));
    }
    m.rt.memory().store32(kPi, 0x40490FDBu);
}

bool same(Machine &x, Machine &y, char *why) {
    for (int i = 0; i < 32; ++i) {
        if (x.ctx.gpr[i] != y.ctx.gpr[i]) { std::sprintf(why, "gpr[%d] %08X vs %08X", i, x.ctx.gpr[i], y.ctx.gpr[i]); return false; }
        if (x.ctx.fpr_bits(i) != y.ctx.fpr_bits(i)) { std::sprintf(why, "fpr[%d] %08X vs %08X", i, x.ctx.fpr_bits(i), y.ctx.fpr_bits(i)); return false; }
    }
    for (int i = 0; i < 128; ++i)
        if (std::bit_cast<std::uint32_t>(x.ctx.vfpu[i]) != std::bit_cast<std::uint32_t>(y.ctx.vfpu[i])) {
            std::sprintf(why, "vfpu[%d] %08X vs %08X", i, std::bit_cast<std::uint32_t>(x.ctx.vfpu[i]), std::bit_cast<std::uint32_t>(y.ctx.vfpu[i])); return false; }
    for (int i = 0; i < 16; ++i)
        if (x.ctx.vfpu_ctrl[i] != y.ctx.vfpu_ctrl[i]) { std::sprintf(why, "vfpu_ctrl[%d] %08X vs %08X", i, x.ctx.vfpu_ctrl[i], y.ctx.vfpu_ctrl[i]); return false; }
    if (x.ctx.fpu_condition() != y.ctx.fpu_condition()) { std::sprintf(why, "fpu condition"); return false; }
    if (x.ctx.pc != y.ctx.pc) { std::sprintf(why, "pc %08X vs %08X", x.ctx.pc, y.ctx.pc); return false; }
    for (std::uint32_t at = kSp - 128u; at < kSp + 64u; at += 4u)
        if (x.rt.memory().load32(at) != y.rt.memory().load32(at)) { std::sprintf(why, "stack at sp%+d", static_cast<int>(at - kSp)); return false; }
    return true;
}
} // namespace

int bench() {
    // How long each takes (host, a lower bound for the gain: the reference
    // already keeps everything in locals, unlike the generated code).
    static Machine x;
    std::mt19937 r(7);
    const float a[4]{1, 2, 3, 0}, b[4]{2, -1, 0.5f, 0};
    seed(x, r, a, b);
    auto mem = x.rt.memory().aot_fast_view();
    const AllegrexContext start = x.ctx;
    constexpr int n = 2000000;
    double t[3];
    for (int which = 0; which < 3; ++which) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < n; ++i) {
            x.ctx = start;
            x.ctx.vfpu[0] = static_cast<float>(i);  // (not hoisted)
            if (which == 0) reference_08867FEC(x.ctx, mem);
            else if (which == 1) d012::native_08867FEC(x.ctx, mem);
            else generated_08867FEC(x.ctx, mem);
        }
        t[which] = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / n;
    }
    std::printf("0x08867FEC on the host: as generated (block mode) %.1f ns a call, its semantics in locals %.1f ns, native %.1f ns "
                "(%.2fx against as generated)\n", t[2], t[0], t[1], t[2] / t[1]);
    return 0;
}

// (The natives' switch: d012_hot_natives.hpp's weak default, on; the port's host code defines it in
// the game.)

int main(int argc, char **argv) {
    d012::g_natives_on = true;   // (off by default in the game since test 209; the test runs them)
    if (argc > 1 && std::strcmp(argv[1], "--bench") == 0) return bench();
    std::mt19937 rng(0xD012u);
    const float inf = INFINITY, nan = NAN, den = std::bit_cast<float>(0x00000123u);
    std::vector<std::array<float, 8>> cases = {
        {0, 0, 0, 1, 0, 0, 0, 1}, {0, 0, 0, 0, 1, 2, 3, 0}, {1, 2, 3, 0, 0, 0, 0, 0},       // zero vectors
        {1, 2, 3, 0, 2, 4, 6, 0}, {1, 2, 3, 0, -2, -4, -6, 0}, {1, 0, 0, 0, 0, 1, 0, 0},      // parallel, opposite, 90 degrees
        {-0.0f, 0, 0, 0, 1, 0, 0, 0}, {den, den, den, 0, 1, 1, 1, 0}, {1e30f, 1e30f, 0, 0, 1, 1, 0, 0},
        {inf, 0, 0, 0, 1, 0, 0, 0}, {nan, 1, 1, 0, 1, 1, 1, 0}, {1, 2, 3, nan, 3, 2, 1, inf},
    };
    // angles near 0, 45, 135 and 180 degrees (the dot product near 1, 1/sqrt(2), -1/sqrt(2), -1)
    for (double degrees : {0.0, 1e-4, 0.01, 44.99, 44.999, 45.0, 45.001, 45.01, 134.99, 135.0, 135.01, 179.99, 179.9999, 180.0})
        for (double turn = 0.0; turn < 6.3; turn += 0.7) {
            const double r = degrees * M_PI / 180.0;
            cases.push_back({static_cast<float>(std::cos(turn)), static_cast<float>(std::sin(turn)), 0.5f, 0,
                             static_cast<float>(std::cos(turn + r)), static_cast<float>(std::sin(turn + r)), 0.5f, 0});
        }
    std::uniform_real_distribution<float> any(-100.0f, 100.0f);
    for (int i = 0; i < 200000; ++i)
        cases.push_back({any(rng), any(rng), any(rng), any(rng), any(rng), any(rng), any(rng), any(rng)});
    int failures = 0, paths[4]{};
    for (std::size_t c = 0; c < cases.size(); ++c) {
        const auto &v = cases[c];
        static Machine x, y;
        const std::uint32_t s = static_cast<std::uint32_t>(rng());
        std::mt19937 r1(s), r2(s);
        seed(x, r1, &v[0], &v[4]);
        seed(y, r2, &v[0], &v[4]);
        auto mx = x.rt.memory().aot_fast_view(), my = y.rt.memory().aot_fast_view();
        reference_08867FEC(x.ctx, mx);
        if (!d012::native_08867FEC(y.ctx, my)) { std::printf("case %zu: the native declined\n", c); ++failures; continue; }
        const float f0 = x.ctx.fpr[0];
        paths[f0 == 0.0f ? 0 : (std::bit_cast<std::uint32_t>(f0) == 0x40490FDBu ? 1 : (x.ctx.vfpu_ctrl[3] & 1u ? 2 : 3))]++;
        char why[96];
        if (!same(x, y, why)) {
            if (failures++ < 8)
                std::printf("case %zu (%g %g %g / %g %g %g): %s\n", c, v[0], v[1], v[2], v[4], v[5], v[6], why);
        }
    }
    std::printf("0x08867FEC: %zu cases, %d differ; paths: >= 1 %d, <= -1 %d, asin %d, sqrt-asin %d\n", cases.size(), failures,
                paths[0], paths[1], paths[2], paths[3]);
    return failures ? 1 : 0;
}
