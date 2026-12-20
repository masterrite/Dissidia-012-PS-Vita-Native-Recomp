// The hand-written channel evaluation's cost by path (d012_native_089B1994.hpp, evaluate_native): channels
// shaped as the map's (test 211/222 counts: a single half key of type 0, a slerp of half keys, a lerp),
// evaluated many times; for callgrind's instruction counts and a host's timing of each path.
// Usage: anim_bench [path: 0 single key, 1 slerp, 2 lerp] [calls] [d012_fast_mask: 8, the evaluation by hand]
#include "fast_prelude.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
#include "psprecomp/corpus_abi.hpp"
extern "C" int d012_fast_on = 1;
extern "C" int d012_prefetch_on = 1;
extern "C" int d012_fast_mask = 8;   // (argv 3: the mask, 24 with test 275's paths)
#include "d012_hot_natives.hpp"
#include "d012_native_089B1994.hpp"
using namespace psprecomp;

namespace {
constexpr std::uint32_t kWindow = 0x09200000u;
std::vector<std::uint8_t> g_mem((64u << 20u) + (1u << 20u));
std::uint8_t *ram() { return g_mem.data() + 65536; }
std::uint8_t *at(std::uint32_t a) { return ram() + (a & 0x03FFFFFFu); }

std::uint16_t to_half(float x) {
    std::uint32_t b;
    std::memcpy(&b, &x, 4);
    const std::uint32_t sign = (b >> 16u) & 0x8000u;
    const int e = static_cast<int>((b >> 23u) & 0xFFu) - 112;
    if (e <= 0) return static_cast<std::uint16_t>(sign);
    if (e >= 31) return static_cast<std::uint16_t>(sign | 0x7BFFu);
    return static_cast<std::uint16_t>(sign | static_cast<std::uint32_t>(e) << 10u | ((b >> 13u) & 0x3FFu));
}
} // namespace

int main(int argc, char **argv) {
    const int path = argc > 1 ? std::atoi(argv[1]) : 0;
    const int calls = argc > 2 ? std::atoi(argv[2]) : 200000;
    if (argc > 3) d012_fast_mask = std::atoi(argv[3]);
    std::mt19937 r(7);
    // 64 channels, each with its record, keys, cursor and bone.
    constexpr int kChannels = 64;
    const std::uint32_t keys_at = kWindow + 0x10000u, records = kWindow + 0x40000u, cursors = kWindow + 0x41000u,
                        bones = kWindow;
    const std::uint32_t kinds[] = {72, 75, 76, 75, 72, 77};
    for (int c = 0; c < kChannels; ++c) {
        const std::uint32_t count = path == 0 ? 1u : 12u, comps = 4u, stride = (comps * 4u + 4u) / 2u;
        const std::uint32_t keys = keys_at + static_cast<std::uint32_t>(c) * 0x200u;
        float time = 0.0f;
        for (std::uint32_t q = 0; q < count; ++q) {
            float x = float(int(r() % 2001) - 1000), y = float(int(r() % 2001) - 1000), z = float(int(r() % 2001) - 1000),
                  w = float(int(r() % 2001) - 1000);
            const float n = std::sqrt(x * x + y * y + z * z + w * w) + 1e-6f;
            const float val[5]{time, x / n, y / n, z / n, w / n};
            for (std::uint32_t v = 0; v <= comps; ++v) {
                const std::uint16_t h = to_half(val[v]);
                std::memcpy(at(keys + q * stride + v * 2), &h, 2);
            }
            time += 1.0f / 30.0f;
        }
        const std::uint32_t type = path == 1 ? 4u : path == 2 ? 1u : 0u;
        const std::uint16_t format = static_cast<std::uint16_t>(0x80u | (comps - 1u) << 8 | type);
        const std::uint32_t end = records + static_cast<std::uint32_t>(c) * 16u + 16u;
        std::memcpy(at(end - 12u), &keys, 4);
        std::memcpy(at(end - 8u), &format, 2);
        const std::uint16_t cnt = static_cast<std::uint16_t>(count);
        std::memcpy(at(end - 6u), &cnt, 2);
        *at(end - 4u) = static_cast<std::uint8_t>(comps);
        *at(end - 3u) = static_cast<std::uint8_t>(kinds[c % 6]);
        const std::uint16_t cur = 0;
        std::memcpy(at(cursors + static_cast<std::uint32_t>(c) * 2u), &cur, 2);
    }
    const float threshold = 0.5f;
    std::memcpy(at(0x089D21B0u), &threshold, 4);
    AllegrexContext ctx{};
    ctx.vfpu_ctrl[0] = 0xE4;
    ctx.vfpu_ctrl[1] = 0xE4;
    ctx.vfpu_ctrl[2] = 0;
    const d012::anim::Guest g{ram()};
    d012::anim::Loop l{};
    l.one = 1.0f;
    l.mode = 0u;
    int taken = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (int k = 0; k < calls; ++k) {
        const int c = k % kChannels;
        l.cursor = cursors + static_cast<std::uint32_t>(c) * 2u;
        l.time = static_cast<float>((k / kChannels) % 300) / 900.0f;   // (moving through the keys)
        const std::uint32_t end = records + static_cast<std::uint32_t>(c) * 16u + 16u;
        taken += d012::anim::evaluate_native(g, l, end, bones + static_cast<std::uint32_t>(c) * 256u, 1.0f, ctx) ? 1 : 0;
    }
    const auto t1 = std::chrono::steady_clock::now();
    std::printf("anim_bench: path %d, %d calls (%d taken), %.1f ns a call\n", path, calls, taken,
                std::chrono::duration<double, std::nano>(t1 - t0).count() / calls);
    return 0;
}
