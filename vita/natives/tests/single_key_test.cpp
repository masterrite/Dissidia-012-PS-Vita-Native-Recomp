// (build: the four #define lines that open a generated unit, then this file; see vita/CHANGELOG.md, test 222)
#include "fast_prelude.h"
// The single-key fast path against the extracted statements, channel by channel (test 222).
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
#include "psprecomp/corpus_abi.hpp"
extern "C" int d012_fast_on = 1;
extern "C" int d012_prefetch_on = 1;
#include "d012_hot_natives.hpp"
#include "d012_native_089B1994.hpp"
using namespace psprecomp;
int main() {
    const std::size_t size = (64u << 20u) + (1u << 20u);
    std::vector<std::uint8_t> a(size), b(size);
    std::uint8_t *ra = a.data() + 65536, *rb = b.data() + 65536;   // (aot_host masks into 64 MiB)
    std::mt19937 r(222);
    const std::uint32_t kinds[] = {72, 75, 76, 77, 78, 100, 70, 71, 73, 74, 255};
    const float weights[] = {1.0f, 1.5f, 2.0f, 0.5f, 1e30f, __builtin_inff(), __builtin_nanf(""), 1.0000001f, 0.9999999f};
    int hit = 0, differ = 0, n = 0;
    for (int k = 0; k < 20000; ++k) {
        const std::uint32_t bone = 0x09200000u + (r() % 4096u) * 256u, keys = 0x09400000u + (r() % 4096u) * 16u + (r() % 8u) * 2u;
        const std::uint32_t end = 0x09600000u + (r() % 4096u) * 16u + 16u;
        std::memset(ra + (0x09200000u & 0x03FFFFFFu), 0, 8u << 20u);
        for (std::uint32_t i = 0; i < 256; ++i) ra[(bone & 0x03FFFFFFu) + i] = std::uint8_t(r());
        for (std::uint32_t i = 0; i < 16; ++i) ra[(keys & 0x03FFFFFFu) + i] = std::uint8_t(r());
        if (r() % 4 == 0) { std::uint16_t special[] = {0, 0x8000, 0x7C00, 0xFC00, 0x7E00, 0x03FF, 0x0001, 0x3C00}; for (int h = 1; h < 5; ++h) { const std::uint16_t v = special[r() % 8]; std::memcpy(ra + (keys & 0x03FFFFFFu) + 2 * h, &v, 2); } }
        const std::uint16_t format = std::uint16_t(0x80u | (r() % 8 == 0 ? (r() % 16u) : 0u) | (r() % 2 ? 0x100u : 0u));
        const std::uint16_t count = std::uint16_t(r() % 8 == 0 ? 2u + r() % 4u : r() % 2u);
        std::uint8_t rec[16]; for (auto &x : rec) x = std::uint8_t(r());
        std::memcpy(rec + 4, &keys, 4); std::memcpy(rec + 8, &format, 2); std::memcpy(rec + 10, &count, 2);
        rec[13] = std::uint8_t(kinds[r() % 11]);
        std::memcpy(ra + ((end - 16u) & 0x03FFFFFFu), rec, 16);
        const float c = (r() % 3 == 0) ? 1.0f : float(r() % 1000) / 500.0f;
        std::memcpy(ra + (0x089D21B0u & 0x03FFFFFFu), &c, 4);
        std::memcpy(rb + (0x089D21B0u & 0x03FFFFFFu), &c, 4);
        std::memcpy(rb + (0x09200000u & 0x03FFFFFFu), ra + (0x09200000u & 0x03FFFFFFu), 8u << 20u);
        AllegrexContext ca{}; for (auto &x : ca.vfpu) x = std::bit_cast<float>(std::uint32_t(r()));
        ca.vfpu_ctrl[0] = 0xE4; ca.vfpu_ctrl[1] = 0xE4; ca.vfpu_ctrl[2] = 0;
        AllegrexContext cb = ca;
        d012::anim::Loop la{}; la.mode = r() % 3 == 0 ? 1u : 0u; la.one = 1.0f; la.time = 1.0f; la.i = 3; la.cursor = 0x09700000u;
        la.s0 = r(); la.s2 = r(); la.s4 = r(); la.s6 = r(); la.s7 = r();
        d012::anim::Loop lb = la;
        const float weight = weights[r() % 9];
        AotFastView va(nullptr, nullptr, ra, 0x04000000u, 0x04000000u, 0x04000000u, false);
        AotFastView vb(nullptr, nullptr, rb, 0x04000000u, 0x04000000u, 0x04000000u, false);
        d012::anim::Guest ga{ra}, gb{rb};
        d012_fast_on = 1; const bool took = d012::anim::evaluate_single_key(ga, la, end, bone, weight, ca);
        if (!took) { d012::anim::evaluate_channel(ga, la, end, bone, weight, ca, va); }
        d012_fast_on = 0; d012::anim::evaluate_channel(gb, lb, end, bone, weight, cb, vb);
        ++n; hit += took;
        const bool same = std::memcmp(ra + (0x09200000u & 0x03FFFFFFu), rb + (0x09200000u & 0x03FFFFFFu), 8u << 20u) == 0 &&
                          std::memcmp(ca.vfpu.data(), cb.vfpu.data(), sizeof(float) * ca.vfpu.size()) == 0 &&
                          std::memcmp(ca.vfpu_ctrl.data(), cb.vfpu_ctrl.data(), sizeof(std::uint32_t) * ca.vfpu_ctrl.size()) == 0 &&
                          la.s0 == lb.s0 && la.s2 == lb.s2 && la.s4 == lb.s4 && la.s6 == lb.s6 && la.s7 == lb.s7;
        if (!same && differ++ < 5) std::printf("case %d differs (kind %u, count %u, format 0x%X, weight %g, mode %u, took %d)\n", k, rec[13], count, format, double(weight), la.mode, took);
    }
    std::printf("%d channels, %d by the fast path, %d differ\n", n, hit, differ);
    return differ != 0;
}
