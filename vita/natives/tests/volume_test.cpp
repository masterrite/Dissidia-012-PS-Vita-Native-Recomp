// The hand-written volume loop (d012_volume.hpp) against the generated statements of 0x08992E30 (test 228):
// random frames, counts, offsets, volumes (zero, signed zero, subnormal, beyond +-1, huge, infinite, NaN),
// misaligned buffers and the volume/pointer inside the frames. Exit 0 when identical; any argument plants
// a fault (to show it is caught). Built with the ARM cross compiler and run under qemu-arm -cpu cortex-a9,
// it checks the NEON path:
//   g++ -std=c++20 -O3 -I. -I.. -I../../../PortableKit/include volume_test.cpp
//   arm-linux-gnueabihf-g++ -std=c++20 -O3 -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -static ... ; qemu-arm ./a.out
#include "volume_prelude.h"   // (guest RAM masked to 64 KiB: every access stays in the test memory)
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#include "psprecomp/corpus_abi.hpp"
extern "C" int d012_fast_on = 1;
namespace d012 { std::atomic<bool> g_natives_on{true}; }
#include "d012_volume.hpp"
using namespace psprecomp;
static bool g_fault = false;
// The generated code with the hook in place: the hook at the loop head, the generated iteration otherwise.
static int run(AllegrexContext &ctx, AotFastView &aot_mem, bool hook) {
    std::uint8_t *const aot_ram = aot_mem.ram_base();
    int accepted = 0;
    for (;;) {
        if (hook && d012::volume_on()) {
            const int r = d012::volume_loop_hook(ctx, aot_mem);
            if (r == 1) { ++accepted; break; }
        }
        bool taken;
#include "volume_iteration.inc"   // (the generated statements of 0x08992E30-0x08992E9C, registers in ctx)
        if (!taken) break;
    }
    if (hook && g_fault && accepted) ctx.gpr[7] ^= 1u;
    return accepted;
}
static int kCases = 20000;
int main(int argc, char **argv) {
    g_fault = argc > 1;
    std::vector<std::uint8_t> mem(65536u + 4096u);   // (guest RAM masked to 64 KiB in this test: every access lands in it)
    std::uint8_t *ram = mem.data();
    std::vector<std::uint8_t> a(mem.size()), b(mem.size());
    std::mt19937 r(228);
    const float vols[] = {0.5f, 0.0f, -0.0f, 0.99999994f, 0.3f, 1e-40f, -1e-40f, -3.7f, 70000.0f, 1e30f, -1e30f,
                          __builtin_inff(), -__builtin_inff(), __builtin_nanf(""), 0.70710677f, 1.0f, 2.5f};
    const std::uint32_t region = 0x09300000u;   // the test region: 1 MiB
    int differ = 0, accepted = 0, declined = 0;
    for (int t = 0; t < kCases; ++t) {
        std::uint8_t *base = ram;
        for (std::size_t i = 0; i < a.size(); i += 4) { const std::uint32_t x = r(); std::memcpy(base + i, &x, 4); }
        const int sel = r() % 5;
        for (std::size_t i = 0; i < a.size(); i += 2) {   // samples: random, extremes
            std::int16_t s = std::int16_t(r());
            if (sel == 1 && r() % 4 == 0) s = r() % 2 ? 32767 : -32768;
            std::memcpy(base + i, &s, 2);
        }
        AllegrexContext ctx{};
        for (auto &x : ctx.gpr) x = r();
        for (auto &f : ctx.fpr) f = std::bit_cast<float>(std::uint32_t(r()));
        const std::uint32_t count = r() % 4 == 0 ? 1u + r() % 8u : 1u + r() % 300u;
        const std::uint32_t i0 = r() % 3 == 0 ? 0u : std::uint32_t(int(r() % 64) - 32);
        ctx.gpr[4] = i0;
        ctx.gpr[16] = i0 + count;
        ctx.gpr[17] = r() % 64u;
        const std::uint32_t s2 = r() % 8 == 0 ? region + 8192u + (r() % 1024u) * 4u   // (maybe inside the frames)
                                              : region + 0xF000u + (r() % 256u) * 4u;
        ctx.gpr[18] = s2;
        const std::uint32_t first = region + 8192u + (r() % 1024u) * 4u + (r() % 16 == 0 ? 2u : 0u);
        const std::uint32_t buf = first - 4u * (ctx.gpr[17] + i0);
        float vol = vols[r() % 17];
        if (r() % 3 == 0) vol = float(int(r() % 20001) - 10000) / 10000.0f;
        std::memcpy(ram + ((s2 + 40u) & 0xFFFFu), &vol, 4);
        std::memcpy(ram + ((s2 + 52u) & 0xFFFFu), &buf, 4);
        const std::uint32_t flags = r();
        std::memcpy(ram + ((s2 + 44u) & 0xFFFFu), &flags, 4);
        AllegrexContext c1 = ctx, c2 = ctx;
        std::memcpy(a.data(), base, a.size());
        AotFastView view(nullptr, nullptr, ram, 0x04000000u, 0x04000000u, 0x04000000u, false);
        run(c1, view, false);
        std::memcpy(b.data(), base, b.size());
        std::memcpy(base, a.data(), a.size());
        const int acc = run(c2, view, true);
        (acc ? accepted : declined)++;
        const bool same = std::memcmp(b.data(), base, b.size()) == 0 &&
                          std::memcmp(c1.gpr.data(), c2.gpr.data(), sizeof(std::uint32_t) * 32) == 0 &&
                          std::memcmp(c1.fpr.data(), c2.fpr.data(), sizeof(float) * 32) == 0;
        if (!same) {
            if (++differ <= 5) std::printf("differ: case %d count %u i0 %d vol %a buf %08X s2 %08X\n", t, count, int(i0), vol, buf, s2);
        }
    }
    std::printf("cases %d: hand-written %d, declined %d, differences %d\n", kCases, accepted, declined, differ);
    return differ != 0;
}
