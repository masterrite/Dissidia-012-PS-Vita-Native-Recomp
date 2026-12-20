// 0x089B1994's evaluation written by hand (test 251) against the generated statements, bit for bit:
// random channels of every key format, type, count, kind, weight and time (key times hit exactly,
// before the first, after the last, NaN), random VFPU registers, control, hi and lo. Each case runs on
// two copies of the same state; compared: the 64 KiB memory window, the 128 VFPU registers, the VFPU
// control, hi, lo and the loop's s registers. A case the native declines is counted, not compared.
// Usage: native_eval_test [cases] [seed] [fault]   (fault 1-3: a planted error that must be caught)
#include "fast_prelude.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
#include "psprecomp/corpus_abi.hpp"
extern "C" int d012_fast_on = 1;
extern "C" int d012_prefetch_on = 1;
extern "C" int d012_fast_mask = 0;   // the statements, unless the test asks for the native directly
#include "d012_hot_natives.hpp"
#include "d012_native_089B1994.hpp"
using namespace psprecomp;

namespace {
constexpr std::uint32_t kWindow = 0x09200000u, kSize = 0x10000u;
struct State {
    std::vector<std::uint8_t> mem = std::vector<std::uint8_t>((64u << 20u) + (1u << 20u));
    std::uint8_t *ram() { return mem.data() + 65536; }
    std::uint8_t *at(std::uint32_t a) { return ram() + (a & 0x03FFFFFFu); }
    AllegrexContext ctx{};
    d012::anim::Loop loop{};
};
std::uint16_t to_half(float x) {
    const std::uint32_t b = std::bit_cast<std::uint32_t>(x);
    const std::int32_t e = static_cast<std::int32_t>((b >> 23) & 0xFF) - 112;
    if (e <= 0) return std::uint16_t((b >> 16) & 0x8000u);
    if (e >= 31) return std::uint16_t(((b >> 16) & 0x8000u) | 0x7C00u);
    return std::uint16_t(((b >> 16) & 0x8000u) | (std::uint32_t(e) << 10) | ((b >> 13) & 0x3FFu));
}
}  // namespace

int main(int argc, char **argv) {
    const int cases = argc > 1 ? std::atoi(argv[1]) : 20000;
    std::mt19937 r(argc > 2 ? std::atoi(argv[2]) : 251);
    const int fault = argc > 3 ? std::atoi(argv[3]) : 0;
    static State a, b;
    const std::uint32_t kinds[] = {72, 75, 76, 77, 78, 100, 70, 73, 74, 75, 76};
    const float weights[] = {1.0f, 1.5f, 0.5f, 0.25f, __builtin_inff(), __builtin_nanf(""), 0.0f, -1.0f, 0.999f};
    int compared = 0, declined = 0, differ = 0, by_type[16]{}, slerp_full = 0, paths[6]{};
    for (int k = 0; k < cases; ++k) {
        State &s = a;
        std::memset(s.at(kWindow), 0, kSize);
        const std::uint32_t bone = kWindow + (r() % 32u) * 256u;
        const std::uint32_t keys = kWindow + 0x2000u + (r() % 64u) * 64u;
        const std::uint32_t end = kWindow + 0xA000u + (r() % 64u) * 16u + 16u;
        const std::uint32_t cursor_at = kWindow + 0xC000u + (r() % 256u) * 2u;
        for (std::uint32_t i = 0; i < 256; ++i) *s.at(bone + i) = std::uint8_t(r());
        const bool half = r() % 8 != 0;
        const std::uint32_t count = r() % 9u, comps = 3u + r() % 2u;
        // (test 277: types 2 and 3 as often as the others; their keys three and five words a component)
        const std::uint32_t type_pick = r() % 8u;
        const std::uint32_t type = type_pick < 2u ? 4u : type_pick == 2u ? 1u : type_pick == 3u ? 0u : type_pick == 4u ? 2u
                                 : type_pick == 5u ? 3u : r() % 2u ? 0u : r() % 16u;
        const std::uint32_t words = comps * (type == 2u ? 3u : type == 3u ? 5u : 1u);
        const std::uint32_t stride = half ? (words * 4u + 4u) / 2u : words * 4u + 4u;
        for (std::uint32_t i = 0; i < (count + 2u) * stride; i += 2u) {   // the tangents and the rest: small values
            if (half) {
                const std::uint16_t h = to_half(float(int(r() % 2001) - 1000) / 1000.0f);
                std::memcpy(s.at(keys + i), &h, 2);
            } else if (i % 4u == 0u) {
                const float f = float(int(r() % 2001) - 1000) / 1000.0f;
                std::memcpy(s.at(keys + i), &f, 4);
            }
        }
        const bool rotations = r() % 2;   // unit quaternions, near and far apart
        float time = float(r() % 100) / 1000.0f;
        for (std::uint32_t q = 0; q < count + 1; ++q) {
            if (r() % 6) time += float(r() % 300) / 1000.0f;   // (sometimes the same time twice)
            float val[5]{time};
            if (rotations) {
                float x = float(int(r() % 2001) - 1000), y = float(int(r() % 2001) - 1000), z = float(int(r() % 2001) - 1000),
                      w = float(int(r() % 2001) - 1000);
                const float n = std::sqrt(x * x + y * y + z * z + w * w) + 1e-6f;
                val[1] = x / n, val[2] = y / n, val[3] = z / n, val[4] = w / n;
            } else {
                for (int v = 1; v < 5; ++v) val[v] = float(int(r() % 2001) - 1000) / 1000.0f;
            }
            for (std::uint32_t v = 0; v <= comps; ++v) {
                if (half) {
                    std::uint16_t h = to_half(val[v]);
                    if (r() % 50 == 0) h = std::uint16_t(r());   // (anything: NaNs, infinities, denormals)
                    std::memcpy(s.at(keys + q * stride + v * 2), &h, 2);
                } else {
                    std::memcpy(s.at(keys + q * stride + v * 4), &val[v], 4);
                }
            }
        }
        const std::uint16_t format = std::uint16_t((half ? 0x80u : 0u) | (comps - 1u) << 8 | type);
        std::uint8_t rec[16];
        for (auto &x : rec) x = std::uint8_t(r());
        std::memcpy(rec + 4, &keys, 4);
        std::memcpy(rec + 8, &format, 2);
        const std::uint16_t cnt = std::uint16_t(count);
        std::memcpy(rec + 10, &cnt, 2);
        rec[12] = std::uint8_t(comps);
        rec[13] = std::uint8_t(kinds[r() % 11]);
        std::memcpy(s.at(end - 16u), rec, 16);
        const std::uint16_t cur = std::uint16_t((r() % (count + 1)) * stride);
        std::memcpy(s.at(cursor_at), &cur, 2);
        const float c = float(r() % 1000) / 500.0f;
        std::memcpy(s.at(0x089D21B0u), &c, 4);
        s.ctx = AllegrexContext{};
        for (auto &x : s.ctx.vfpu) x = std::bit_cast<float>(std::uint32_t(r()));
        s.ctx.vfpu_ctrl[0] = 0xE4;
        s.ctx.vfpu_ctrl[1] = 0xE4;
        s.ctx.vfpu_ctrl[2] = 0;
        s.ctx.vfpu_ctrl[3] = r() & 0x3Fu;
        s.ctx.hi = r(), s.ctx.lo = r();
        d012::anim::Loop &l = s.loop;
        l = d012::anim::Loop{};
        l.mode = r() % 3 == 0 ? 1u : 0u;
        l.one = 1.0f;
        {   // the time: anywhere, on a key exactly, before the first or after the last, NaN
            const int pick = r() % 10;
            const std::uint32_t q = count ? r() % count : 0u;
            std::uint16_t h;
            std::memcpy(&h, s.at(keys + q * stride), 2);
            float key_time;
            std::memcpy(&key_time, s.at(keys + q * stride), 4);
            l.time = pick < 5 ? float(r() % 3000) / 1000.0f
                   : pick < 8 ? (half ? d012::anim::half_to_float(h) : key_time)
                   : pick < 9 ? -1.0f : __builtin_nanf("");
        }
        l.i = 3, l.cursor = cursor_at;
        l.s0 = r(), l.s2 = r(), l.s4 = r(), l.s6 = r(), l.s7 = r();
        const float weight = weights[r() % 9];

        // the same state in b
        std::memcpy(b.at(kWindow), a.at(kWindow), kSize);
        std::memcpy(b.at(0x089D21B0u), a.at(0x089D21B0u), 4);
        b.ctx = a.ctx;
        b.loop = a.loop;

        d012::anim::Guest ga{a.ram()}, gb{b.ram()};
        AotFastView va(nullptr, nullptr, a.ram(), 0x04000000u, 0x04000000u, 0x04000000u, false);
        d012_fast_mask = 0;
        if (!d012::anim::evaluate_native(gb, b.loop, end, bone, weight, b.ctx)) {
            ++declined;
            continue;
        }
        d012::anim::evaluate_channel(ga, a.loop, end, bone, weight, a.ctx, va);
        if (fault == 1) b.ctx.vfpu[d012::anim::vfpu_scalar(66)] += 1.0f;
        if (fault == 2 && type == 4u) *b.at(bone + 112) ^= 1u;
        if (fault == 3 && count >= 2) b.loop.s4 ^= 4u;
        ++compared;
        ++by_type[type];
        {   // (test 277's paths)
            const bool w = weight < 1.0f;
            const std::uint32_t kd = rec[13];
            if (!half) ++paths[0];
            if (type == 2u) ++paths[half ? 1 : 2];
            if (type == 3u) ++paths[3];
            if (kd == 73u || kd == 74u) ++paths[4];
            if (w && (kd == 73u || kd == 74u || kd == 75u)) ++paths[5];
        }
        if (type == 4u && ((a.ctx.vfpu_ctrl[3] & 3u) == 1u)) ++slerp_full;
        // (Two NaNs count as the same: which operand's NaN comes out depends on the compiler's operand order,
        // in the generated code as in this.)
        const auto words_same = [](const std::uint8_t *x, const std::uint8_t *y, std::size_t bytes) {
            for (std::size_t i = 0; i + 4u <= bytes; i += 4u) {
                std::uint32_t u, w;
                std::memcpy(&u, x + i, 4), std::memcpy(&w, y + i, 4);
                if (u != w && !(std::isnan(std::bit_cast<float>(u)) && std::isnan(std::bit_cast<float>(w)))) return false;
            }
            return true;
        };
        const bool same = words_same(a.at(kWindow), b.at(kWindow), kSize) &&
                          words_same(reinterpret_cast<const std::uint8_t *>(a.ctx.vfpu.data()),
                                     reinterpret_cast<const std::uint8_t *>(b.ctx.vfpu.data()), sizeof(float) * a.ctx.vfpu.size()) &&
                          std::memcmp(a.ctx.vfpu_ctrl.data(), b.ctx.vfpu_ctrl.data(), sizeof(std::uint32_t) * a.ctx.vfpu_ctrl.size()) == 0 &&
                          a.ctx.hi == b.ctx.hi && a.ctx.lo == b.ctx.lo && a.loop.s0 == b.loop.s0 && a.loop.s2 == b.loop.s2 &&
                          a.loop.s4 == b.loop.s4 && a.loop.s6 == b.loop.s6 && a.loop.s7 == b.loop.s7;
        if (!same) {
            if (differ < 8) {
                std::printf("case %d differs: type %u count %u kind %u weight %g time %g half %d\n", k, type, count, rec[13],
                            double(weight), double(a.loop.time), half);
                for (std::uint32_t i = 0; i < kSize; ++i)
                    if (*a.at(kWindow + i) != *b.at(kWindow + i)) { std::printf("  memory +0x%X\n", i); break; }
                for (std::size_t i = 0; i < a.ctx.vfpu.size(); ++i)
                    if (std::bit_cast<std::uint32_t>(a.ctx.vfpu[i]) != std::bit_cast<std::uint32_t>(b.ctx.vfpu[i]))
                        std::printf("  vfpu[%zu] %08X %08X\n", i, std::bit_cast<std::uint32_t>(a.ctx.vfpu[i]), std::bit_cast<std::uint32_t>(b.ctx.vfpu[i]));
                for (int i = 0; i < 4; ++i)
                    if (a.ctx.vfpu_ctrl[i] != b.ctx.vfpu_ctrl[i]) std::printf("  ctrl[%d] %X %X\n", i, a.ctx.vfpu_ctrl[i], b.ctx.vfpu_ctrl[i]);
                if (a.ctx.hi != b.ctx.hi || a.ctx.lo != b.ctx.lo) std::printf("  hi/lo\n");
                std::printf("  s0 %X/%X s2 %X/%X s4 %X/%X s6 %X/%X s7 %X/%X\n", a.loop.s0, b.loop.s0, a.loop.s2, b.loop.s2,
                            a.loop.s4, b.loop.s4, a.loop.s6, b.loop.s6, a.loop.s7, b.loop.s7);
            }
            ++differ;
        }
    }
    std::printf("cases %d: compared %d, declined %d, differ %d; types 0:%d 1:%d 4:%d other:%d; full slerps %d\n", cases,
                compared, declined, differ, by_type[0], by_type[1], by_type[4],
                compared - by_type[0] - by_type[1] - by_type[4], slerp_full);
    std::printf("paths: float keys %d, cubic half %d, cubic float %d, type 3 %d, Euler %d, weighted quaternion %d\n",
                paths[0], paths[1], paths[2], paths[3], paths[4], paths[5]);
    return differ != 0;
}
