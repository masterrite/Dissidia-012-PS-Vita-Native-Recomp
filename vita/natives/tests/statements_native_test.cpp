// Old against new extracted statements, every kind of channel (test 224): a hash per channel.
#include "fast_prelude.h"
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#include "psprecomp/corpus_abi.hpp"
extern "C" int d012_fast_on = 1;
extern "C" int d012_prefetch_on = 1;
#include "d012_hot_natives.hpp"
#include "d012_native_089B1994.hpp"
using namespace psprecomp;
static std::uint64_t mix(std::uint64_t h, const void *p, std::size_t n) {
    const auto *b = static_cast<const std::uint8_t *>(p);
    for (std::size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    return h;
}
int main() {
    std::vector<std::uint8_t> mem((64u << 20u) + (1u << 20u));
    std::uint8_t *ram = mem.data() + 65536;
    std::mt19937 r(224);
    const std::uint32_t kinds[] = {72, 75, 76, 77, 78, 100, 70, 73, 74};
    const float weights[] = {1.0f, 1.5f, 0.5f, 0.25f, __builtin_inff(), __builtin_nanf(""), 0.0f, -1.0f};
    for (int k = 0; k < 6000; ++k) {
        const std::uint32_t bone = 0x09200000u + (r() % 2048u) * 256u, keys = 0x09400000u + (r() % 2048u) * 64u;
        const std::uint32_t end = 0x09600000u + (r() % 2048u) * 16u + 16u, cursor_at = 0x09700000u + (r() % 1024u) * 4u;
        std::memset(ram + (0x09200000u & 0x03FFFFFFu), 0, 6u << 20u);
        for (std::uint32_t i = 0; i < 256; ++i) ram[(bone & 0x03FFFFFFu) + i] = std::uint8_t(r());
        const bool half = r() % 2;
        const std::uint32_t count = r() % 9u, comps = 3u + r() % 2u;   // (keys: a time and 3 or 4 values)
        const std::uint32_t stride = half ? (comps * 4u + 4u) / 2u : comps * 4u + 4u;
        for (std::uint32_t q = 0; q < count + 1; ++q) {
            const float time = float(q) * 0.25f + float(r() % 100) / 1000.0f;
            for (std::uint32_t v = 0; v <= comps; ++v) {
                const float x = v == 0 ? time : (float(int(r() % 2001) - 1000) / 1000.0f);
                if (half) { std::uint16_t h = std::uint16_t(r()); if (v == 0 || r() % 4) { const std::uint32_t b = std::bit_cast<std::uint32_t>(x); h = std::uint16_t(((b >> 16) & 0x8000u) | ((((b >> 23) & 0xFF) - 112) << 10 & 0x7C00u) | ((b >> 13) & 0x3FFu)); } std::memcpy(ram + ((keys + q * stride + v * 2) & 0x03FFFFFFu), &h, 2); }
                else std::memcpy(ram + ((keys + q * stride + v * 4) & 0x03FFFFFFu), &x, 4);
            }
        }
        const std::uint16_t format = std::uint16_t((half ? 0x80u : 0u) | (comps - 1u) << 8 | (r() % 3 == 0 ? 4u : r() % 16u));
        std::uint8_t rec[16]; for (auto &x : rec) x = std::uint8_t(r());
        std::memcpy(rec + 4, &keys, 4); std::memcpy(rec + 8, &format, 2);
        const std::uint16_t cnt = std::uint16_t(count); std::memcpy(rec + 10, &cnt, 2);
        rec[13] = std::uint8_t(kinds[r() % 9]);
        std::memcpy(ram + ((end - 16u) & 0x03FFFFFFu), rec, 16);
        const std::uint16_t cur = std::uint16_t((r() % (count + 1)) * stride); std::memcpy(ram + (cursor_at & 0x03FFFFFFu), &cur, 2);
        const float c = float(r() % 1000) / 500.0f; std::memcpy(ram + (0x089D21B0u & 0x03FFFFFFu), &c, 4);
        AllegrexContext ctx{}; for (auto &x : ctx.vfpu) x = std::bit_cast<float>(std::uint32_t(r()));
        ctx.vfpu_ctrl[0] = 0xE4; ctx.vfpu_ctrl[1] = 0xE4; ctx.vfpu_ctrl[2] = 0;
        for (auto &f : ctx.fpr) f = std::bit_cast<float>(std::uint32_t(r()));
        d012::anim::Loop l{}; l.mode = r() % 3 == 0 ? 1u : 0u; l.one = 1.0f; l.time = float(r() % 2500) / 1000.0f;
        l.i = 3; l.cursor = cursor_at; l.s0 = r(); l.s2 = r(); l.s4 = r(); l.s6 = r(); l.s7 = r();
        AotFastView view(nullptr, nullptr, ram, 0x04000000u, 0x04000000u, 0x04000000u, false);
        d012::anim::Guest g{ram};
        d012::anim::evaluate_channel(g, l, end, bone, weights[r() % 8], ctx, view);
        std::uint64_t h = 1469598103934665603ull;
        h = mix(h, ram + (0x09200000u & 0x03FFFFFFu), 6u << 20u);
        h = mix(h, ctx.vfpu.data(), sizeof(float) * ctx.vfpu.size());
        h = mix(h, ctx.vfpu_ctrl.data(), sizeof(std::uint32_t) * ctx.vfpu_ctrl.size());
        h = mix(h, &l.s0, 4); h = mix(h, &l.s2, 4); h = mix(h, &l.s4, 4); h = mix(h, &l.s6, 4); h = mix(h, &l.s7, 4);
        std::printf("%d %016llx %u %u %u\n", k, (unsigned long long)h, format & 0xFu, count, rec[13]);
    }
}
