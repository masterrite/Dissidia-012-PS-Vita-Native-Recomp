// The model module's functions written by hand (d012_native_model.hpp) against the generated code: 0x089B263C.
// The generated function runs on one copy of a state, the native on another. What they call (0x089B1994,
// 0x089BD534) is a stub of the test's own, the same for both: it logs each call (its target, a0-a3, f12,
// f13, sp, ra) and, by the case's control word, changes the fields the caller reads again after a call
// (the motion count and choice, the attachment count and list), then returns with a v0 made from the call.
// States: objects with and without attachments (bit 0x400 of +2, 0-3 of them), 0-4 motions, the choice
// negative, in range and past the count, weights below, at and above 1.0 and NaN, fades negative, zero,
// positive and NaN, times negative, zero, -0, positive and NaN, flags with and without 0x1000, a null object.
// Compared: the call logs, v0, pc, sp, s0-s8, f20-f31 and the memory window except the dead frame.
// Usage: model_test [cases] [seed] [which]; which: 1 0x089B263C, 2 0x089BD534, 3 0x089BD344, 4 0x089B9150,
// 5 0x089B86C4, 6 0x089B7F8C alone, 7 0x089B7DF0 alone, 8 0x089B83AC, 9 0x089B81B4, 10 0x089B2974, 11 0x089B2974's timing, 12 0x089B2CCC, 13 0x089B1994 split (D012_FAST_MASK=15: the hand-written evaluation). Built by model_test.sh against the local generated code.
#include "fast_prelude.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>
#include <vector>
#include "psprecomp/corpus_abi.hpp"
namespace d012 {
std::atomic<bool> g_natives_on{true};
}
static double g_time_generated = 0.0, g_time_native = 0.0;
namespace psprecomp { void recomp_unit_8284(CorpusRuntime &, AllegrexContext &); }
namespace d012 {
}
extern "C" int d012_fast_on = 1;
extern "C" int d012_prefetch_on = 1;
extern "C" int d012_fast_mask = 0;   // (mode 13: D012_FAST_MASK)
extern "C" unsigned int d012_anim_counts[8] = {};
extern "C" unsigned int d012_split_counts[6] = {};
#include "d012_native_model.hpp"
#include "d012_native_089B1994.hpp"
using namespace psprecomp;

namespace psprecomp {
#include "model_units.inc"
}

namespace {
std::map<std::uint32_t, CorpusFunction> g_functions;

bool chained_call(CorpusRuntime &rt, AllegrexContext &ctx, AotFastView *) {
    const auto found = g_functions.find(ctx.pc);
    if (found == g_functions.end()) return false;
    found->second(rt, ctx);
    return true;
}
bool chained_unit(CorpusRuntime &rt, AllegrexContext &ctx, std::uint32_t, AotFastView *view) { return chained_call(rt, ctx, view); }
bool starvation_boundary(CorpusRuntime &, AllegrexContext &) { return true; }
[[noreturn]] void fail(const char *what) {
    std::fprintf(stderr, "model_test: %s\n", what);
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
constexpr std::uint32_t kChainBase = 0x08800000u, kChainSlots = 0x00080000u;
std::vector<CorpusFunction> g_chain_table(kChainSlots, nullptr);   // (empty: every call through the map)

struct TestRuntime : CorpusRuntime {
    explicit TestRuntime(std::uint8_t *ram) : CorpusRuntime(&kApi, &kProcess) {
        fast_view_ = AotFastView(nullptr, nullptr, ram, 0x03FFFFFFu, 0x03FFFFFEu, 0x03FFFFFCu, false);
        generated_unit_layout_valid_ = false;
        chain_depth_limit_ = 256u;
        chain_table_ = g_chain_table.data();
        chain_table_base_ = kChainBase;
        chain_table_slots_ = kChainSlots;
    }
};

constexpr std::uint32_t kReturn = 0x08800010u;
constexpr std::uint32_t kWindow = 0x09000000u, kWindowSize = 0x00100000u;
constexpr std::uint32_t kObject = 0x09000100u, kAttachments = 0x09001000u, kRecords = 0x09002000u,
                        kRecords2 = 0x09003000u, kControl = 0x09000000u, kStack = 0x09080000u;

struct Call {
    std::uint32_t target, a0, a1, a2, a3, f12, f13, sp, ra;
    bool operator==(const Call &) const = default;
};

struct State {
    std::vector<std::uint8_t> mem = std::vector<std::uint8_t>((64u << 20u) + (1u << 20u));
    std::uint8_t *ram() { return mem.data() + 65536; }
    std::uint8_t *at(std::uint32_t a) { return ram() + (a & 0x03FFFFFFu); }
    void w32(std::uint32_t a, std::uint32_t v) { std::memcpy(at(a), &v, 4); }
    void w16(std::uint32_t a, std::uint16_t v) { std::memcpy(at(a), &v, 2); }
    void wf(std::uint32_t a, float v) { std::memcpy(at(a), &v, 4); }
    std::uint32_t r32(std::uint32_t a) { std::uint32_t v; std::memcpy(&v, at(a), 4); return v; }
    AllegrexContext ctx{};
    std::vector<Call> calls;
    static constexpr std::uint32_t kPages[][2]{{kWindow, kWindowSize}, {0x089D2000u, 0x1000u}};
    void clear() { for (const auto &p : kPages) std::memset(at(p[0]), 0, p[1]); calls.clear(); }
    void copy_from(State &o) { for (const auto &p : kPages) std::memcpy(at(p[0]), o.at(p[0]), p[1]); ctx = o.ctx; calls.clear(); }
};
State *g_state = nullptr;

// The callees' stand-in.
void stub(CorpusRuntime &, AllegrexContext &ctx) {
    State &s = *g_state;
    const std::uint32_t target = ctx.pc;
    // (0x089BD344 takes a0, a1 and f12 only: it writes a2, a3 and f13 before reading them)
    const bool value_call = target == 0x089BD344u || target == 0x089BCF88u;
    // (0x089B9150 takes a0-a2, f12, f13: it writes a3 before reading it)
    s.calls.push_back({target, ctx.gpr[4], ctx.gpr[5], value_call ? 0u : ctx.gpr[6], value_call || target == 0x089B9150u ? 0u : ctx.gpr[7],
                       std::bit_cast<std::uint32_t>(ctx.fpr[12]), value_call ? 0u : std::bit_cast<std::uint32_t>(ctx.fpr[13]),
                       ctx.gpr[29], ctx.gpr[31]});
    const std::uint32_t control = s.r32(kControl), n = static_cast<std::uint32_t>(s.calls.size());
    if ((control & 1u) && n == 1u) s.w16(kObject + 40, std::uint16_t(s.r32(kControl + 4) & 7u));
    if ((control & 2u) && n == 2u) s.w16(kObject + 42, std::uint16_t(s.r32(kControl + 8)));
    if ((control & 4u) && target == 0x089BD534u) s.w16(kObject + 38, std::uint16_t(s.r32(kControl + 12) & 3u));
    if ((control & 8u) && n == 1u) s.w32(kObject + 28, kRecords2);
    if ((control & 16u) && n == 1u) s.w32(kObject + 24, kAttachments + 0x40u);
    if ((control & 32u) && target == 0x089BD344u)   // (an attachment's channel count, read again after each call)
        for (int c = 0; c < 4; ++c) *s.at(kRecords + 48 * c + 13) = std::uint8_t(s.r32(kControl + 16) % 5u);
    s.w32(kControl + 0x100 + 4 * (n & 63u), target ^ ctx.gpr[5] ^ n);   // (something the callee leaves)
    ctx.gpr[2] = 0x1234u * n ^ ctx.gpr[6];
    if ((control & 64u) && target == 0x089B86C4u) ctx.gpr[2] = 0u;
    if ((control & 128u) && target == 0x089B0FE0u) s.w16(kObject + 26, std::uint16_t(s.r32(kControl + 20)));
    if ((control & 256u) && (target == 0x089B0C0Cu || target == 0x089B16D0u))
        ctx.gpr[2] = ((control >> (8u + std::min(n, 3u))) & 1u) ? 0u : kRecords + 0x100u;
    if ((control & 128u) && target == 0x089B10D4u) s.w32(kObject + 48, s.r32(kControl + 24));
    for (int r : {1, 3, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25}) ctx.gpr[r] = 0xDEAD0000u + r * n;   // (temporaries trashed)
    ctx.pc = ctx.gpr[31];
}

bool run(State &s, bool native, int which) {
    TestRuntime rt(s.ram());
    g_state = &s;
    s.ctx.pc = which == 13 ? 0x089B1994u : which == 12 ? 0x089B2CCCu : which == 10 ? 0x089B2974u : which == 9 ? 0x089B81B4u : which == 8 ? 0x089B83ACu : which == 7 ? 0x089B7DF0u : which == 6 ? 0x089B7F8Cu : which == 5 ? 0x089B86C4u : which == 4 ? 0x089B9150u : which == 3 ? 0x089BD344u : which == 2 ? 0x089BD534u : 0x089B263Cu;
    if (native) {
        AotFastView view = rt.memory().aot_fast_view();
        if (which == 6 || which == 7) {   // the helpers alone: f0 as they return it
            const d012::model::Mem m{view.ram_base()};
            s.ctx.fpr[0] = which == 6 ? d012::model::cubic_time(m, s.ctx.fpr[12], s.ctx.fpr[13], s.ctx.fpr[14], s.ctx.fpr[15], s.ctx.fpr[16])
                                      : d012::model::wrap_time(s.ctx, s.ctx.gpr[4], s.ctx.fpr[12], s.ctx.fpr[13], s.ctx.fpr[14]);
            s.ctx.pc = s.ctx.gpr[31];
            return true;
        }
        const bool ok = which == 13  ? d012::native_089B1994(rt, s.ctx, view)
                        : which == 12 ? d012::native_089B2CCC(rt, s.ctx, view)
                        : which == 10 ? d012::native_089B2974(rt, s.ctx, view)
                        : which == 9 ? d012::native_089B81B4(rt, s.ctx, view)
                        : which == 8 ? d012::native_089B83AC(rt, s.ctx, view)
                        : which == 5 ? d012::native_089B86C4(rt, s.ctx, view)
                        : which == 4 ? d012::native_089B9150(rt, s.ctx, view)
                        : which == 3 ? d012::native_089BD344(rt, s.ctx, view)
                        : which == 2 ? d012::native_089BD534(rt, s.ctx, view)
                                     : d012::native_089B263C(rt, s.ctx, view);
        if (!ok) return false;
    }
    for (int steps = 0; steps < 100000; ++steps) {
        if (s.ctx.pc == kReturn) return true;
        if (!chained_call(rt, s.ctx, nullptr)) return false;
    }
    return false;
}

float pick(std::mt19937 &r, std::initializer_list<float> v) { return v.begin()[r() % v.size()]; }

}  // namespace

int main(int argc, char **argv) {
    d012::g_model_anim_on = true;   // (the headers' weak switches are off by default)
    d012::g_model_draw_on = true;
    d012::g_anim_split_on = true;
    const int cases = argc > 1 ? std::atoi(argv[1]) : 20000;
    const int which = argc > 3 ? std::atoi(argv[3]) : 1;
    if (const char *m = std::getenv("D012_FAST_MASK")) d012_fast_mask = std::atoi(m);
    if (std::getenv("D012_SPLIT_SOLO")) d012::split::g_solo = true;
    if (const char *sp = std::getenv("D012_SPIN")) d012::split::g_spin_micros = std::atoi(sp);
    std::mt19937 r(argc > 2 ? std::atoi(argv[2]) : 1);
    static State a, b;
    {
        TestRuntime rt(a.ram());
#include "model_units_register.inc"
    }
    if (which != 13) g_functions[0x089B1994u] = stub;
    if (which != 2) g_functions[0x089BD534u] = stub;
    if (which != 3) g_functions[0x089BD344u] = stub;
    g_functions[0x089BCF88u] = stub;
    for (std::uint32_t f : {0x08935828u, 0x089B0FE0u, 0x089B10D4u, 0x089BA46Cu, 0x089B0C0Cu, 0x089B16D0u, 0x089B15F4u}) g_functions[f] = stub;
    if (which != 9) g_functions[0x089B81B4u] = stub;
    if (which == 13) g_functions[0x089B9150u] = stub;
    if (which != 8) g_functions[0x089B83ACu] = stub;
    if (which != 5) g_functions[0x089B86C4u] = stub;
    // 0x089BD344's jump table (0x089D26A8, 40 entries), as the game has it
    static const std::uint16_t kTargets[40] = {0xD3D4, 0xD3DC, 0xD3D4, 0xD3E4, 0xD3D4, 0xD3D4, 0xD3D4, 0xD3D4, 0xD3D4, 0xD3D4,
                                               0xD3D4, 0xD3F8, 0xD3D4, 0xD3D4, 0xD3D4, 0xD3D4, 0xD40C, 0xD448, 0xD484, 0xD4C0,
                                               0xD3D4, 0xD3D4, 0xD3D4, 0xD3D4, 0xD3D4, 0xD3D4, 0xD3D4, 0xD3D4, 0xD3D4, 0xD3D4,
                                               0xD3D4, 0xD3D4, 0xD4FC, 0xD3D4, 0xD504, 0xD50C, 0xD514, 0xD51C, 0xD524, 0xD52C};
    const float nan = std::nanf("");
    int differ = 0, blends = 0, singles = 0, attachments = 0;
    for (int k = 0; k < cases; ++k) {
        a.clear();
        for (int i = 0; i < 40; ++i) a.w32(0x089D26A8u + 4 * i, 0x089B0000u | kTargets[i]);
        if (which == 14) {   // timing: 0x089B1994 by hand, split on and off, one call repeated (T_NO3, a fixed shape)
            static std::vector<std::uint8_t> page;
            if (page.empty()) {
                FILE *f = std::fopen(OUT_DIR "/const_page.bin", "rb");
                page.resize(0x1000);
                if (f == nullptr || std::fread(page.data(), 1, 0x1000, f) != 0x1000) { std::printf("no const_page.bin\n"); return 1; }
                std::fclose(f);
            }
            std::memcpy(a.at(0x089D2000u), page.data(), 0x1000);
            const auto to_half = [](float x) {
                const std::uint32_t b = std::bit_cast<std::uint32_t>(x);
                const std::uint32_t sign = (b >> 16u) & 0x8000u;
                const int e = int((b >> 23u) & 0xFFu) - 112;
                if ((b & 0x7FFFFFFFu) == 0u || e <= 0) return std::uint16_t(sign);
                if (e >= 31) return std::uint16_t(sign | 0x7C00u);
                return std::uint16_t(sign | (std::uint32_t(e) << 10u) | ((b >> 13u) & 0x3FFu));
            };
            const std::uint32_t object = kObject, bones_at = 0x09010000u, state = 0x09030000u, records = 0x09031000u,
                                cursors = 0x09032000u, keys0 = 0x09040000u;
            const std::uint32_t bones = 60u;
            const std::uint32_t count = 56u;
            a.w32(object + 12, bones_at), a.w16(object + 32, std::uint16_t(bones)), a.w32(object + 48, r() % 4 ? 4u : 0u);
            for (std::uint32_t x = bones_at; x < bones_at + 64 * 256; x += 4) a.w32(x, r() % 3 ? 0u : r());
            for (std::uint32_t b = 0; b < 64; ++b) {
                a.w32(bones_at + 256 * b + 196, r() % 4 ? 0u : 1u);
                a.w32(bones_at + 256 * b + 200, r() & 0x001F001Fu);
                for (int k = 1; k < 4; ++k) a.wf(bones_at + 256 * b + 204 + 4 * k, float(r() % 1000) / 1000.0f);
            }
            const bool calls = r() % 10 == 0;
            const std::uint32_t kinds[] = {72, 75, 76, 77, 78, 100, 70, 73, 74, 75, 76};
            for (std::uint32_t ch = 0; ch < count; ++ch) {
                const std::uint32_t keys = keys0 + ch * 0x200u;
                const bool half = r() % 6 != 0;
                const std::uint32_t kc = r() % 6u, comps = 3u + r() % 2u;
                const std::uint32_t tp = r() % 8u;
                std::uint32_t type = tp < 2u ? 4u : tp == 2u ? 1u : tp < 5u ? 0u : tp == 5u ? 2u : tp == 6u ? 3u : r() % 16u;
                if (std::getenv("T_TYPES") && type > 4u) type = r() % 5u;
                if (std::getenv("T_NO3") && (type == 3u || type > 4u)) type = r() % 2u ? 0u : 4u;
                if (const char *only = std::getenv("T_ONLY")) type = std::uint32_t(std::atoi(only));
                const std::uint32_t words = comps * (type == 2u ? 3u : type == 3u ? 5u : 1u);
                const std::uint32_t stride = half ? (words * 4u + 4u) / 2u : words * 4u + 4u;
                float time = float(r() % 100) / 1000.0f;
                for (std::uint32_t q = 0; q < kc + 2u && q * stride < 0x200u - stride; ++q) {
                    if (r() % 6) time += float(r() % 300) / 1000.0f;
                    for (std::uint32_t w = 0; w <= words; ++w) {
                        const float v = w == 0 ? time : float(int(r() % 2001) - 1000) / 1000.0f;
                        if (half) a.w16(keys + q * stride + 2 * w, r() % 60 == 0 ? std::uint16_t(r()) : to_half(v));
                        else a.wf(keys + q * stride + 4 * w, v);
                    }
                }
                const std::uint32_t rec = records + 16u * ch;
                for (int i = 0; i < 16; i += 4) a.w32(rec + i, r());
                a.w32(rec + 4, keys);
                a.w16(rec + 8, std::uint16_t((half ? 0x80u : 0u) | (comps - 1u) << 8 | type));
                a.w16(rec + 10, std::uint16_t(kc));
                *a.at(rec + 12) = std::uint8_t(comps);
                *a.at(rec + 13) = std::uint8_t(kinds[r() % 11]);
                if (const char *kd = std::getenv("T_KIND")) *a.at(rec + 13) = std::uint8_t(std::atoi(kd));
                const std::uint32_t index = r() % 12 == 0 ? bones + r() % 4 : r() % (r() % 2 ? bones : std::min(bones, 6u));
                a.w16(rec + 14, std::uint16_t(index));
                a.w16(rec + 2, std::uint16_t((a.r32(rec) >> 16) & ~1u) | (calls && r() % 8 == 0 ? 0u : 1u));
                a.w16(cursors + 2 * ch, std::uint16_t((r() % (kc + 1)) * stride));
            }
            a.w32(state + 4, records), a.w32(state + 8, cursors), a.w16(state + 12, std::uint16_t(count));
            a.w16(state + 14, std::uint16_t(r() % 2)), a.wf(state + 16, 0.0f), a.wf(state + 20, 2.0f);
            a.wf(state + 24, 1.0f), a.wf(state + 28, float(r() % 2000) / 1000.0f);
            a.w32(kControl, 0u);
            AllegrexContext &c = a.ctx;
            c = AllegrexContext{};
            for (int i = 1; i < 32; ++i) c.gpr[i] = r();
            for (int i = 0; i < 32; ++i) c.fpr[i] = float(int(r() % 2000) - 1000) / 100.0f;
            for (std::size_t i = 0; i < c.vfpu.size(); ++i) c.vfpu[i] = float(int(r() % 2000) - 1000) / 256.0f;
            c.vfpu_ctrl[0] = 0xE4u, c.vfpu_ctrl[1] = 0xE4u, c.vfpu_ctrl[2] = 0u, c.vfpu_ctrl[3] = r() & 0x3Fu;
            c.gpr[4] = object, c.gpr[5] = state;
            c.gpr[6] = 2u | (r() % 3 == 0 ? 1u : 0u) | (r() % 4 == 0 ? 0x1000u : 0u);
            c.gpr[7] = r() % 3 == 0 ? 1u : 0u;
            c.fpr[12] = float(r() % 100) / 1000.0f;
            c.fpr[13] = pick(r, {1.0f, 1.0f, 1.0f, 0.5f, 0.25f, 0.0f, 1.5f});
            c.gpr[29] = kStack, c.gpr[31] = kReturn;
            c.gpr[6] = 2u;   // (no time step: every call the same)
            c.gpr[7] = 0u;
            for (std::uint32_t ch = 0; ch < count; ++ch) {   // (one bone a channel, a few with two; no calls out)
                const std::uint32_t rec = records + 16u * ch;
                a.w16(rec + 14, std::uint16_t(ch < 50u ? ch : ch - 50u));
                a.w16(rec + 2, std::uint16_t(a.r32(rec) >> 16) | 1u);
            }
            TestRuntime rt(a.ram());
            g_state = &a;
            auto view = rt.memory().aot_fast_view();
            const AllegrexContext start = c;
            d012::g_natives_on = true;
            const int rounds = 20000;
            double t[2]{};
            for (int pass = 0; pass < 4; ++pass) {
                const bool on = pass % 2 == 1;
                d012::g_anim_split_on = on;
                const auto t0 = std::chrono::steady_clock::now();
                for (int n = 0; n < rounds; ++n) { c = start; d012::native_089B1994(rt, c, view); }
                t[on] += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / rounds;
            }
            std::printf("0x089B1994 by hand, %u channels, a call: split off %.2f us, on %.2f us (worker groups %u, jobs %u)\n", count,
                        t[0] / 2, t[1] / 2, d012::split::pool().worker_groups.load(), d012::split::pool().jobs.load());
            return 0;
        }
        if (which == 13) {   // 0x089B1994 with its channels shared with the worker (split) against the generated
            static std::vector<std::uint8_t> page;
            if (page.empty()) {
                FILE *f = std::fopen(OUT_DIR "/const_page.bin", "rb");
                page.resize(0x1000);
                if (f == nullptr || std::fread(page.data(), 1, 0x1000, f) != 0x1000) { std::printf("no const_page.bin\n"); return 1; }
                std::fclose(f);
            }
            std::memcpy(a.at(0x089D2000u), page.data(), 0x1000);
            const auto to_half = [](float x) {
                const std::uint32_t b = std::bit_cast<std::uint32_t>(x);
                const std::uint32_t sign = (b >> 16u) & 0x8000u;
                const int e = int((b >> 23u) & 0xFFu) - 112;
                if ((b & 0x7FFFFFFFu) == 0u || e <= 0) return std::uint16_t(sign);
                if (e >= 31) return std::uint16_t(sign | 0x7C00u);
                return std::uint16_t(sign | (std::uint32_t(e) << 10u) | ((b >> 13u) & 0x3FFu));
            };
            const std::uint32_t object = kObject, bones_at = 0x09010000u, state = 0x09030000u, records = 0x09031000u,
                                cursors = 0x09032000u, keys0 = 0x09040000u;
            const std::uint32_t bones = 4u + r() % 60u;
            const std::uint32_t count = std::uint32_t(pick(r, {8, 12, 16, 24, 40, 64, 100, 3}));
            a.w32(object + 12, bones_at), a.w16(object + 32, std::uint16_t(bones)), a.w32(object + 48, r() % 4 ? 4u : 0u);
            for (std::uint32_t x = bones_at; x < bones_at + 64 * 256; x += 4) a.w32(x, r() % 3 ? 0u : r());
            for (std::uint32_t b = 0; b < 64; ++b) {
                a.w32(bones_at + 256 * b + 196, r() % 4 ? 0u : 1u);
                a.w32(bones_at + 256 * b + 200, r() & 0x001F001Fu);
                for (int k = 1; k < 4; ++k) a.wf(bones_at + 256 * b + 204 + 4 * k, float(r() % 1000) / 1000.0f);
            }
            const bool calls = r() % 10 == 0;
            const std::uint32_t kinds[] = {72, 75, 76, 77, 78, 100, 70, 73, 74, 75, 76};
            for (std::uint32_t ch = 0; ch < count; ++ch) {
                const std::uint32_t keys = keys0 + ch * 0x200u;
                const bool half = r() % 6 != 0;
                const std::uint32_t kc = r() % 6u, comps = 3u + r() % 2u;
                const std::uint32_t tp = r() % 8u;
                std::uint32_t type = tp < 2u ? 4u : tp == 2u ? 1u : tp < 5u ? 0u : tp == 5u ? 2u : tp == 6u ? 3u : r() % 16u;
                if (std::getenv("T_TYPES") && type > 4u) type = r() % 5u;
                if (std::getenv("T_NO3") && (type == 3u || type > 4u)) type = r() % 2u ? 0u : 4u;
                if (const char *only = std::getenv("T_ONLY")) type = std::uint32_t(std::atoi(only));
                const std::uint32_t words = comps * (type == 2u ? 3u : type == 3u ? 5u : 1u);
                const std::uint32_t stride = half ? (words * 4u + 4u) / 2u : words * 4u + 4u;
                float time = float(r() % 100) / 1000.0f;
                for (std::uint32_t q = 0; q < kc + 2u && q * stride < 0x200u - stride; ++q) {
                    if (r() % 6) time += float(r() % 300) / 1000.0f;
                    for (std::uint32_t w = 0; w <= words; ++w) {
                        const float v = w == 0 ? time : float(int(r() % 2001) - 1000) / 1000.0f;
                        if (half) a.w16(keys + q * stride + 2 * w, r() % 60 == 0 ? std::uint16_t(r()) : to_half(v));
                        else a.wf(keys + q * stride + 4 * w, v);
                    }
                }
                const std::uint32_t rec = records + 16u * ch;
                for (int i = 0; i < 16; i += 4) a.w32(rec + i, r());
                a.w32(rec + 4, keys);
                a.w16(rec + 8, std::uint16_t((half ? 0x80u : 0u) | (comps - 1u) << 8 | type));
                a.w16(rec + 10, std::uint16_t(kc));
                *a.at(rec + 12) = std::uint8_t(comps);
                *a.at(rec + 13) = std::uint8_t(kinds[r() % 11]);
                if (const char *kd = std::getenv("T_KIND")) *a.at(rec + 13) = std::uint8_t(std::atoi(kd));
                const std::uint32_t index = r() % 12 == 0 ? bones + r() % 4 : r() % (r() % 2 ? bones : std::min(bones, 6u));
                a.w16(rec + 14, std::uint16_t(index));
                a.w16(rec + 2, std::uint16_t((a.r32(rec) >> 16) & ~1u) | (calls && r() % 8 == 0 ? 0u : 1u));
                a.w16(cursors + 2 * ch, std::uint16_t((r() % (kc + 1)) * stride));
            }
            a.w32(state + 4, records), a.w32(state + 8, cursors), a.w16(state + 12, std::uint16_t(count));
            a.w16(state + 14, std::uint16_t(r() % 2)), a.wf(state + 16, 0.0f), a.wf(state + 20, 2.0f);
            a.wf(state + 24, 1.0f), a.wf(state + 28, float(r() % 2000) / 1000.0f);
            a.w32(kControl, 0u);
            AllegrexContext &c = a.ctx;
            c = AllegrexContext{};
            for (int i = 1; i < 32; ++i) c.gpr[i] = r();
            for (int i = 0; i < 32; ++i) c.fpr[i] = float(int(r() % 2000) - 1000) / 100.0f;
            for (std::size_t i = 0; i < c.vfpu.size(); ++i) c.vfpu[i] = float(int(r() % 2000) - 1000) / 256.0f;
            c.vfpu_ctrl[0] = 0xE4u, c.vfpu_ctrl[1] = 0xE4u, c.vfpu_ctrl[2] = 0u, c.vfpu_ctrl[3] = r() & 0x3Fu;
            c.gpr[4] = object, c.gpr[5] = state;
            c.gpr[6] = 2u | (r() % 3 == 0 ? 1u : 0u) | (r() % 4 == 0 ? 0x1000u : 0u);
            c.gpr[7] = r() % 3 == 0 ? 1u : 0u;
            c.fpr[12] = float(r() % 100) / 1000.0f;
            c.fpr[13] = pick(r, {1.0f, 1.0f, 1.0f, 0.5f, 0.25f, 0.0f, 1.5f});
            c.gpr[29] = kStack, c.gpr[31] = kReturn;
            b.copy_from(a);
            d012::g_natives_on = false;
            const bool ok_a = run(a, false, 13);
            d012::g_natives_on = true;
            const std::uint32_t jobs_before = d012::split::pool().jobs.load();
            const bool ok_b = run(b, true, 13);
            const bool was_split = d012::split::pool().jobs.load() != jobs_before;
            const auto feq = [](float x, float y) {
                return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y) || (std::isnan(x) && std::isnan(y));
            };
            bool same = ok_a && ok_b && a.calls == b.calls && a.ctx.gpr[2] == b.ctx.gpr[2] && a.ctx.gpr[3] == b.ctx.gpr[3] &&
                        a.ctx.pc == b.ctx.pc && a.ctx.gpr[29] == b.ctx.gpr[29];
            for (int i : {16, 17, 18, 19, 20, 21, 22, 23, 30}) same = same && a.ctx.gpr[i] == b.ctx.gpr[i];
            for (int i = 20; i < 32; ++i) same = same && feq(a.ctx.fpr[i], b.ctx.fpr[i]);
            bool vf = true;   // (compared only when not split: scratch the split leaves as the game thread's last channel)
            if (!was_split) {
                for (std::size_t i = 0; i < a.ctx.vfpu.size(); ++i) vf = vf && feq(a.ctx.vfpu[i], b.ctx.vfpu[i]);
            }
            bool mem = true;
            std::uint32_t first = 0;
            for (const auto &p : State::kPages)
                for (std::uint32_t x = p[0]; x < p[0] + p[1]; x += 4) {
                    if (x >= kStack - 0x1000u && x < kStack) continue;
                    if (!feq(std::bit_cast<float>(a.r32(x)), std::bit_cast<float>(b.r32(x)))) { mem = false; first = x; break; }
                }
            if (was_split) ++blends; else ++singles;
            if (!(same && vf && mem)) {
                if (differ < 8)
                    std::printf("case %d differs: ok %d/%d same %d vfpu %d mem %d (first %08X: %08X %08X) split %d count %u\n", k, ok_a,
                                ok_b, same, vf, mem, first, mem ? 0u : a.r32(first), mem ? 0u : b.r32(first), was_split, count);
                if (differ < 2) {
                    int shown = 0;
                    for (std::uint32_t x = kWindow; x < kWindow + kWindowSize && shown < 12; x += 4)
                        if (!feq(std::bit_cast<float>(a.r32(x)), std::bit_cast<float>(b.r32(x)))) {
                            std::printf("  %08X: %08X %08X\n", x, a.r32(x), b.r32(x));
                            ++shown;
                        }
                    for (std::uint32_t ch = 0; ch < count; ++ch)
                        std::printf("  ch %u bone %u kind %u flag %u fmt %04X\n", ch, a.r32(records + 16 * ch + 12) >> 16,
                                    *a.at(records + 16 * ch + 13), a.r32(records + 16 * ch) >> 16 & 1u, a.r32(records + 16 * ch + 8) & 0xFFFFu);
                    std::printf("  mode %u flags %X bones %u\n", c.gpr[7], c.gpr[6], bones);
                }
                if (differ < 3) {
                    for (const auto &cl : a.calls) std::printf("  generated calls %08X a0-a3 %08X %08X %08X %08X f12 %a f13 %a sp %08X ra %08X\n", cl.target, cl.a0, cl.a1, cl.a2, cl.a3, cl.f12, cl.f13, cl.sp, cl.ra);
                    for (const auto &cl : b.calls) std::printf("  native calls    %08X a0-a3 %08X %08X %08X %08X f12 %a f13 %a sp %08X ra %08X\n", cl.target, cl.a0, cl.a1, cl.a2, cl.a3, cl.f12, cl.f13, cl.sp, cl.ra);
                }
                ++differ;
            }
            continue;
        }
        if (which == 12) {   // 0x089B2CCC: whether a bone is another's ancestor
            const std::uint32_t object = kObject, bones = 0x09010000u;
            a.w32(object + 12, bones);
            for (std::uint32_t i = 0; i < 16; ++i) {   // parents before children (the chains end), the root marker, high bits
                const std::uint32_t parent = i == 0 || r() % 6 == 0 ? 0xFFFu : r() % i;
                a.w16(bones + 256 * i + 64, std::uint16_t(parent | (r() % 4 == 0 ? (r() & 0xF000u) : 0u)));
            }
            AllegrexContext &c = a.ctx;
            c = AllegrexContext{};
            for (int i = 1; i < 32; ++i) c.gpr[i] = r();
            c.gpr[4] = object;
            c.gpr[5] = r() % 16;
            c.gpr[6] = r() % 10 == 0 ? 0xFFFu + (r() % 2) : r() % 16;
            c.gpr[29] = kStack, c.gpr[31] = kReturn;
            b.copy_from(a);
            d012::g_natives_on = false;
            const bool ok_a = run(a, false, 12);
            d012::g_natives_on = true;
            const bool ok_b = run(b, true, 12);
            bool same = ok_a && ok_b && a.ctx.gpr[2] == b.ctx.gpr[2] && a.ctx.pc == b.ctx.pc && a.ctx.gpr[29] == b.ctx.gpr[29];
            for (int i : {16, 17, 18, 19, 20, 21, 22, 23, 30}) same = same && a.ctx.gpr[i] == b.ctx.gpr[i];
            bool mem = true;
            for (const auto &p : State::kPages)
                for (std::uint32_t x = p[0]; x < p[0] + p[1]; x += 4) {
                    if (x >= kStack - 0x1000u && x < kStack) continue;
                    if (a.r32(x) != b.r32(x)) { mem = false; break; }
                }
            if (a.ctx.gpr[2]) ++blends; else ++singles;
            if (!(same && mem)) {
                if (differ < 8)
                    std::printf("case %d differs: ok %d/%d same %d mem %d v0 %u/%u from %u to %u\n", k, ok_a, ok_b, same, mem,
                                a.ctx.gpr[2], b.ctx.gpr[2], c.gpr[5], c.gpr[6]);
                ++differ;
            }
            continue;
        }
        if (which == 11) {   // timing: 0x089B2974 generated (its unit called directly) and native, one 12-bone skeleton
            const std::uint32_t object = kObject, bones = 0x09010000u;
            a.w32(object + 12, bones), a.w32(object + 48, 0u), a.w16(object + 32, 12);
            for (std::uint32_t x = bones; x < bones + 14 * 256; x += 4) a.wf(x, float(int(r() % 2000) - 1000) / 512.0f);
            for (std::uint32_t i = 0; i < 13; ++i) {
                a.w16(bones + 256 * i + 64, std::uint16_t(i == 0 ? -1 : int(r() % i)));
                a.w16(bones + 256 * i + 66, std::uint16_t(r() & 0x21u));
            }
            for (int i = 0; i < 64; i += 4) a.wf(0x089D2650u + i, (i % 20) == 0 ? 1.0f : 0.0f);
            AllegrexContext &c = a.ctx;
            c = AllegrexContext{};
            c.vfpu_ctrl[0] = 0xE4u, c.vfpu_ctrl[1] = 0xE4u, c.vfpu_ctrl[2] = 0u;
            c.gpr[4] = object, c.gpr[29] = kStack, c.gpr[31] = kReturn, c.pc = 0x089B2974u;
            TestRuntime rt(a.ram());
            g_state = &a;
            auto view = rt.memory().aot_fast_view();
            const AllegrexContext start = c;
            constexpr int kRounds = 200000;
            const auto t0 = std::chrono::steady_clock::now();
            for (int n = 0; n < kRounds; ++n) { c = start; psprecomp::recomp_unit_8284(rt, c); }
            const auto t1 = std::chrono::steady_clock::now();
            for (int n = 0; n < kRounds; ++n) { c = start; d012::native_089B2974(rt, c, view); }
            const auto t2 = std::chrono::steady_clock::now();
            std::printf("0x089B2974, 12 bones, a call: generated %.3f us, native %.3f us\n",
                        std::chrono::duration<double, std::micro>(t1 - t0).count() / kRounds,
                        std::chrono::duration<double, std::micro>(t2 - t1).count() / kRounds);
            return 0;
        }
        if (which == 10) {   // 0x089B2974: the skeleton's bone matrices
            const std::uint32_t object = kObject, bones = 0x09010000u, given = 0x09030000u;
            const auto rnd = [&] {
                return r() % 200 == 0 ? pick(r, {std::nanf(""), INFINITY, -0.0f, 1e-30f}) : float(int(r() % 2000) - 1000) / 512.0f;
            };
            const std::uint32_t count = std::uint32_t(pick(r, {0, 1, 2, 3, 5, 8, 12, -1}));
            a.w32(object + 12, bones);
            a.w32(object + 48, r());
            a.w16(object + 32, std::uint16_t(count));
            for (int i = 0; i < 64; i += 4) a.wf(object + 144 + i, rnd()), a.wf(0x089D2650u + i, (i % 20) == 0 ? 1.0f : 0.0f);
            for (std::uint32_t x = bones; x < bones + 14 * 256; x += 4) a.wf(x, rnd());
            for (int i = 0; i < 256; i += 4) a.wf(given + i, rnd());
            for (std::uint32_t i = 0; i < 13; ++i) {
                const std::uint32_t bone = bones + 256 * i;
                const int parent = r() % 5 == 0 ? -1 - int(r() % 3) : (i == 0 ? -1 : int(r() % i));
                a.w16(bone + 64, std::uint16_t(parent));
                a.w16(bone + 66, std::uint16_t(r() & (r() % 2 ? 0x33u : 0xFFFFu)));
                a.w32(bone + 48, given + 64 * (r() % 3));
                if (r() % 3 == 0) {   // a unit quaternion
                    const float q[4] = {0.5f, -0.5f, 0.5f, 0.5f};
                    for (int c = 0; c < 4; ++c) a.wf(bone + 96 + 4 * c, q[c]);
                }
            }
            a.w32(kControl, 0u);
            AllegrexContext &c = a.ctx;
            c = AllegrexContext{};
            for (int i = 1; i < 32; ++i) c.gpr[i] = r();
            for (int i = 0; i < 32; ++i) c.fpr[i] = float(int(r() % 2000) - 1000) / 100.0f;
            for (std::size_t i = 0; i < c.vfpu.size(); ++i) c.vfpu[i] = rnd();
            c.vfpu_ctrl[0] = 0xE4u, c.vfpu_ctrl[1] = 0xE4u, c.vfpu_ctrl[2] = 0u, c.vfpu_ctrl[3] = r() & 0x3Fu;
            c.gpr[4] = r() % 40 == 0 ? 0u : object;
            c.gpr[29] = kStack, c.gpr[31] = kReturn;
            b.copy_from(a);
            d012::g_natives_on = false;
            const auto t0 = std::chrono::steady_clock::now();
            const bool ok_a = run(a, false, 10);
            const auto t1 = std::chrono::steady_clock::now();
            d012::g_natives_on = true;
            const bool ok_b = run(b, true, 10);
            const auto t2 = std::chrono::steady_clock::now();
            g_time_generated += std::chrono::duration<double>(t1 - t0).count();
            g_time_native += std::chrono::duration<double>(t2 - t1).count();
            const auto feq = [](float x, float y) {
                return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y) || (std::isnan(x) && std::isnan(y));
            };
            bool same = ok_a && ok_b && a.ctx.gpr[2] == b.ctx.gpr[2] && a.ctx.pc == b.ctx.pc && a.ctx.gpr[29] == b.ctx.gpr[29];
            for (int i : {16, 17, 18, 19, 20, 21, 22, 23, 30}) same = same && a.ctx.gpr[i] == b.ctx.gpr[i];
            for (int i = 20; i < 32; ++i) same = same && feq(a.ctx.fpr[i], b.ctx.fpr[i]);
            bool vf = true;
            for (std::size_t i = 0; i < a.ctx.vfpu.size(); ++i) vf = vf && feq(a.ctx.vfpu[i], b.ctx.vfpu[i]);
            for (int i = 0; i < 4; ++i) vf = vf && a.ctx.vfpu_ctrl[i] == b.ctx.vfpu_ctrl[i];
            bool mem = true;
            std::uint32_t first = 0;
            for (const auto &p : State::kPages)
                for (std::uint32_t x = p[0]; x < p[0] + p[1]; x += 4) {
                    if (x >= kStack - 0x1000u && x < kStack) continue;
                    if (!feq(std::bit_cast<float>(a.r32(x)), std::bit_cast<float>(b.r32(x)))) { mem = false; first = x; break; }
                }
            if (int(count) > 0 && c.gpr[4]) ++blends; else ++singles;
            if (!(same && vf && mem)) {
                if (differ < 8) {
                    std::printf("case %d differs: ok %d/%d s/f %d vfpu %d mem %d (first %08X: %08X %08X) v0 %08X/%08X count %d\n", k,
                                ok_a, ok_b, same, vf, mem, first, mem ? 0u : a.r32(first), mem ? 0u : b.r32(first), a.ctx.gpr[2],
                                b.ctx.gpr[2], int(count));
                    for (std::size_t i = 0; i < 128; ++i)
                        if (!feq(a.ctx.vfpu[i], b.ctx.vfpu[i])) { std::printf("  vfpu %zu: %a %a\n", i, a.ctx.vfpu[i], b.ctx.vfpu[i]); break; }
                }
                ++differ;
            }
            continue;
        }
        if (which == 9) {   // 0x089B81B4: a value into a material color by kind
            static const std::uint8_t kTable[] = {44,1,48,1,56,0,56,1,56,0,56,0,56,0};
            for (int i = 0; i < 14; ++i) *a.at(0x089D21E0u + 2 * 130 + i) = kTable[i];
            for (int i = 0; i < 128; ++i) *a.at(kRecords + 0x100 + i) = std::uint8_t(r());
            const std::uint32_t bone = kObject, values = 0x09030000u;
            for (int i = 0; i < 160; i += 4) a.wf(bone + i, float(int(r() % 2000) - 1000) / 256.0f);
            a.w16(bone + 2, std::uint16_t(r())), a.w16(bone + 66, std::uint16_t(r())), a.w16(bone + 26, std::uint16_t(r() % 4));
            a.w32(bone + 12, r()), a.w32(bone + 48, r() % 2 ? 0u : r());
            for (int i = 0; i < 4; ++i) a.wf(values + 4 * i, r() % 20 == 0 ? std::nanf("") : float(int(r() % 2000) - 1000) / 256.0f);
            if (r() % 2) for (int i = 0; i < 4; ++i) a.wf(values + 4 * i, float(r() % 300) / 256.0f - 0.1f);
            a.w32(kControl, 256u | ((r() % 3 == 0 ? r() : 0u) & 0xE00u));
            a.w32(kControl + 20, r() % 4), a.w32(kControl + 24, r() % 2 ? 0u : r());
            AllegrexContext &c = a.ctx;
            c = AllegrexContext{};
            for (int i = 1; i < 32; ++i) c.gpr[i] = r();
            for (int i = 0; i < 32; ++i) c.fpr[i] = float(int(r() % 2000) - 1000) / 100.0f;
            for (std::size_t i = 0; i < c.vfpu.size(); ++i) c.vfpu[i] = float(int(r() % 2000) - 1000) / 256.0f;
            c.vfpu_ctrl[0] = 0xE4u, c.vfpu_ctrl[1] = 0xE4u, c.vfpu_ctrl[2] = 0u, c.vfpu_ctrl[3] = r() & 0x3Fu;
            c.gpr[4] = r() % 40 == 0 ? 0u : bone;
            c.gpr[5] = r() % 6 ? 130u + r() % 7u : std::uint32_t(pick(r, {152, 152, 129, 137, 0, -5}));
            c.gpr[7] = r() % 40 == 0 ? 0u : values;
            c.gpr[8] = r() % 3;
            c.fpr[12] = pick(r, {0.0f, 1.0f, 0.5f, 0.25f, 0.999f, std::nanf(""), -0.5f});
            c.gpr[29] = kStack, c.gpr[31] = kReturn;
            b.copy_from(a);
            d012::g_natives_on = false;
            const bool ok_a = run(a, false, 9);
            d012::g_natives_on = true;
            const bool ok_b = run(b, true, 9);
            const auto feq = [](float x, float y) {
                return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y) || (std::isnan(x) && std::isnan(y));
            };
            bool same = ok_a && ok_b && a.calls == b.calls && a.ctx.gpr[2] == b.ctx.gpr[2] && a.ctx.pc == b.ctx.pc &&
                        a.ctx.gpr[29] == b.ctx.gpr[29];
            const bool regs = same;
            for (int i : {16, 17, 18, 19, 20, 21, 22, 23, 30}) same = same && a.ctx.gpr[i] == b.ctx.gpr[i];
            for (int i = 20; i < 32; ++i) same = same && feq(a.ctx.fpr[i], b.ctx.fpr[i]);
            bool vf = true;
            for (std::size_t i = 0; i < a.ctx.vfpu.size(); ++i) vf = vf && feq(a.ctx.vfpu[i], b.ctx.vfpu[i]);
            for (int i = 0; i < 4; ++i) vf = vf && a.ctx.vfpu_ctrl[i] == b.ctx.vfpu_ctrl[i];
            bool mem = true;
            for (const auto &p : State::kPages)
                for (std::uint32_t x = p[0]; x < p[0] + p[1]; x += 4) {
                    if (x >= kStack - 0x1000u && x < kStack) continue;
                    if (!feq(std::bit_cast<float>(a.r32(x)), std::bit_cast<float>(b.r32(x)))) { mem = false; break; }
                }
            if (a.calls.empty()) ++singles; else ++blends;
            if (!(same && vf && mem)) {
                if (differ < 8) {
                    std::printf("case %d differs: ok %d/%d regs %d s/f %d vfpu %d mem %d v0 %08X/%08X kind %d calls %zu/%zu\n", k,
                                ok_a, ok_b, regs, same, vf, mem, a.ctx.gpr[2], b.ctx.gpr[2], int(c.gpr[5]), a.calls.size(), b.calls.size());
                    for (std::size_t i = 0; i < std::min(a.calls.size(), b.calls.size()); ++i)
                        if (!(a.calls[i] == b.calls[i]))
                            std::printf("  call %zu: %08X %08X %08X %08X %08X sp %08X ra %08X | %08X %08X %08X %08X %08X sp %08X ra %08X\n", i,
                                        a.calls[i].target, a.calls[i].a0, a.calls[i].a1, a.calls[i].a2, a.calls[i].a3, a.calls[i].sp, a.calls[i].ra,
                                        b.calls[i].target, b.calls[i].a0, b.calls[i].a1, b.calls[i].a2, b.calls[i].a3, b.calls[i].sp, b.calls[i].ra);
                    for (std::size_t i = 0; i < 32; ++i)
                        if (!feq(a.ctx.vfpu[i], b.ctx.vfpu[i])) std::printf("  vfpu %zu: %g %g\n", i, a.ctx.vfpu[i], b.ctx.vfpu[i]);
                    for (std::uint32_t x = kRecords + 0x100; x < kRecords + 0x180; x += 4)
                        if (a.r32(x) != b.r32(x)) std::printf("  record+%u: %08X %08X\n", x - kRecords - 0x100, a.r32(x), b.r32(x));
                }
                ++differ;
            }
            continue;
        }
        if (which == 8) {   // 0x089B83AC: a value into a bone by kind
            static const std::uint8_t kTable[] = {80,0,0,0,1,96,0,0,0,2,96,0,0,0,2,96,0,0,0,2,112,96,0,28,4,112,96,32,28,8,112,96,64,28,16};
            for (int i = 0; i < 35; ++i) *a.at(0x089D21ACu + 5 * 72 + i) = kTable[i];
            a.wf(0x089D22D8u, 0.5f);
            const std::uint32_t bone = kObject, values = 0x09030000u;
            for (int i = 0; i < 160; i += 4) a.wf(bone + i, float(int(r() % 2000) - 1000) / 256.0f);
            a.w16(bone + 2, std::uint16_t(r())), a.w16(bone + 66, std::uint16_t(r())), a.w16(bone + 26, std::uint16_t(r() % 4));
            a.w32(bone + 12, r()), a.w32(bone + 48, r() % 2 ? 0u : r());
            for (int i = 0; i < 4; ++i) a.wf(values + 4 * i, r() % 20 == 0 ? std::nanf("") : float(int(r() % 2000) - 1000) / 256.0f);
            if (r() % 3 == 0) {   // unit quaternions (bone + 112, the value), near and opposite
                const float sg = r() % 2 ? -1.0f : 1.0f;
                for (int i = 0; i < 4; ++i) a.wf(bone + 112 + 4 * i, 0.5f), a.wf(values + 4 * i, 0.5f * sg);
            }
            a.w32(kControl, r() % 2 ? 128u : 0u);
            a.w32(kControl + 20, r() % 4), a.w32(kControl + 24, r() % 2 ? 0u : r());
            AllegrexContext &c = a.ctx;
            c = AllegrexContext{};
            for (int i = 1; i < 32; ++i) c.gpr[i] = r();
            for (int i = 0; i < 32; ++i) c.fpr[i] = float(int(r() % 2000) - 1000) / 100.0f;
            for (std::size_t i = 0; i < c.vfpu.size(); ++i) c.vfpu[i] = float(int(r() % 2000) - 1000) / 256.0f;
            c.vfpu_ctrl[0] = 0xE4u, c.vfpu_ctrl[1] = 0xE4u, c.vfpu_ctrl[2] = 0u, c.vfpu_ctrl[3] = r() & 0x3Fu;
            c.gpr[4] = r() % 40 == 0 ? 0u : bone;
            c.gpr[5] = r() % 3 ? 72u + r() % 7u : std::uint32_t(pick(r, {66, 67, 67, 71, 71, 68, 70, 65, 0, -5, 79}));
            c.gpr[7] = r() % 40 == 0 ? 0u : values;
            c.gpr[8] = r() % 4;
            c.fpr[12] = pick(r, {0.0f, 1.0f, 0.5f, 0.25f, 0.999f, std::nanf(""), -0.5f});
            c.gpr[29] = kStack, c.gpr[31] = kReturn;
            b.copy_from(a);
            d012::g_natives_on = false;
            const bool ok_a = run(a, false, 8);
            d012::g_natives_on = true;
            const bool ok_b = run(b, true, 8);
            const auto feq = [](float x, float y) {
                return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y) || (std::isnan(x) && std::isnan(y));
            };
            bool same = ok_a && ok_b && a.calls == b.calls && a.ctx.gpr[2] == b.ctx.gpr[2] && a.ctx.pc == b.ctx.pc &&
                        a.ctx.gpr[29] == b.ctx.gpr[29];
            const bool regs = same;
            for (int i : {16, 17, 18, 19, 20, 21, 22, 23, 30}) same = same && a.ctx.gpr[i] == b.ctx.gpr[i];
            for (int i = 20; i < 32; ++i) same = same && feq(a.ctx.fpr[i], b.ctx.fpr[i]);
            bool vf = true;
            for (std::size_t i = 0; i < a.ctx.vfpu.size(); ++i) vf = vf && feq(a.ctx.vfpu[i], b.ctx.vfpu[i]);
            for (int i = 0; i < 4; ++i) vf = vf && a.ctx.vfpu_ctrl[i] == b.ctx.vfpu_ctrl[i];
            bool mem = true;
            for (const auto &p : State::kPages)
                for (std::uint32_t x = p[0]; x < p[0] + p[1]; x += 4) {
                    if (x >= kStack - 0x1000u && x < kStack) continue;
                    if (!feq(std::bit_cast<float>(a.r32(x)), std::bit_cast<float>(b.r32(x)))) { mem = false; break; }
                }
            if (a.calls.empty()) ++singles; else ++blends;
            if (!(same && vf && mem)) {
                if (differ < 8) {
                    std::printf("case %d differs: ok %d/%d regs %d s/f %d vfpu %d mem %d v0 %08X/%08X kind %d calls %zu/%zu\n", k,
                                ok_a, ok_b, regs, same, vf, mem, a.ctx.gpr[2], b.ctx.gpr[2], int(c.gpr[5]), a.calls.size(), b.calls.size());
                    for (std::size_t i = 0; i < std::min(a.calls.size(), b.calls.size()); ++i)
                        if (!(a.calls[i] == b.calls[i]))
                            std::printf("  call %zu: %08X %08X %08X %08X %08X sp %08X ra %08X | %08X %08X %08X %08X %08X sp %08X ra %08X\n", i,
                                        a.calls[i].target, a.calls[i].a0, a.calls[i].a1, a.calls[i].a2, a.calls[i].a3, a.calls[i].sp, a.calls[i].ra,
                                        b.calls[i].target, b.calls[i].a0, b.calls[i].a1, b.calls[i].a2, b.calls[i].a3, b.calls[i].sp, b.calls[i].ra);
                    for (std::size_t i = 0; i < 32; ++i)
                        if (!feq(a.ctx.vfpu[i], b.ctx.vfpu[i])) std::printf("  vfpu %zu: %g %g\n", i, a.ctx.vfpu[i], b.ctx.vfpu[i]);
                    for (std::uint32_t x = bone; x < bone + 160; x += 4)
                        if (a.r32(x) != b.r32(x)) std::printf("  bone+%u: %08X %08X\n", x - bone, a.r32(x), b.r32(x));
                }
                ++differ;
            }
            continue;
        }
        if (which == 6 || which == 7) {   // 0x089B7F8C (the cubic in time) or 0x089B7DF0 (the time's wrap) alone
            static const float kConst[] = {0.01f, 0.0001f, -0.0001f, 1.0f, 0.33333334f, -0.01f, 3.0f, 0.125f, 0.5f, -4.0f,
                                           0.5f, 1.0f, 3.0f};
            for (int i = 0; i < 13; ++i) a.wf(0x089D22B0u + 4 * i, kConst[i]);
            AllegrexContext &c = a.ctx;
            c = AllegrexContext{};
            const auto val = [&] {
                switch (r() % 8) {
                case 0: return pick(r, {0.0f, -0.0f, 1.0f, 0.01f, 0.0001f, std::nanf(""), INFINITY, 1e-30f});
                case 1: return float(int(r() % 2000001) - 1000000) / 1000.0f;
                case 2: return float(int(r() % 201) - 100) / 64.0f;
                default: return float(int(r() % 20001) - 10000) / 100.0f;
                }
            };
            if (which == 6) {
                const float p0 = val();
                float p3 = p0 + std::fabs(val());
                if (r() % 6 == 0) p3 = val();
                const float k = std::fabs(val()) + 1.0f;
                // control points spread, skewed toward either end or past it
                float p1 = p0 + (p3 - p0) * pick(r, {0.0f, 0.001f, 0.33333334f, 0.9f, 0.999f, 1.0f, 2.0f, -0.5f}) * (r() % 2 ? 1.0f : k / k);
                float p2 = p3 - (p3 - p0) * pick(r, {0.0f, 0.001f, 0.33333334f, 0.9f, 0.999f, 1.0f, 2.0f, -0.5f});
                if (r() % 5 == 0) p1 = val();
                if (r() % 5 == 0) p2 = val();
                c.fpr[12] = p0, c.fpr[13] = p1, c.fpr[14] = p2, c.fpr[15] = p3;
                c.fpr[16] = r() % 4 == 0 ? val() : p0 + (p3 - p0) * float(r() % 1001) / 1000.0f;
            } else {
                c.gpr[4] = (r() % 7u) << 12u | (r() % 7u) << 8u | (r() & 0xFFu);
                const float first = val();
                const float last = r() % 5 == 0 ? val() : first + std::fabs(val());
                c.fpr[12] = r() % 3 == 0 ? val() : first + (last - first) * (float(int(r() % 8001) - 4000) / 1000.0f);
                c.fpr[13] = first, c.fpr[14] = last;
            }
            c.gpr[29] = kStack, c.gpr[31] = kReturn;
            b.copy_from(a);
            run(a, false, which);
            run(b, true, which);
            const float x = a.ctx.fpr[0], y = b.ctx.fpr[0];
            const bool same = std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y) || (std::isnan(x) && std::isnan(y));
            if (!same) {
                if (differ < 8)
                    std::printf("case %d differs: %a %a %a %a %a a0 %X: %a / %a\n", k, c.fpr[12], c.fpr[13], c.fpr[14], c.fpr[15],
                                c.fpr[16], c.gpr[4], x, y);
                ++differ;
            }
            ++singles;
            continue;
        }
        if (which == 5) {   // 0x089B86C4: a channel's keys into a block of groups
            const std::uint32_t ch = kObject, keys = 0x09010000u, cur = 0x09000300u, out = 0x09040000u;
            static const float kConst[] = {0.01f, 0.0001f, -0.0001f, 1.0f, 0.33333334f, -0.01f, 3.0f, 0.125f, 0.5f, -4.0f,
                                           0.5f, 1.0f, 3.0f};
            for (int i = 0; i < 13; ++i) a.wf(0x089D22B0u + 4 * i, kConst[i]);
            const std::uint32_t type = std::uint32_t(pick(r, {0, 1, 2, 3, 4, 5, 3, 3, 1, 2}));
            const bool half = r() % 2;
            const std::uint32_t hi = r() % 3 ? 0u : (r() % 6u) << 12u, mid = r() % 3 ? 0u : (r() % 6u) << 8u;
            const std::uint32_t format = type | (half ? 0x80u : 0u) | hi | mid | (r() % 4 == 0 ? 0x40u : 0u);
            const std::uint32_t words = type == 2u ? 3u : type == 3u ? 5u : 1u;
            const std::uint32_t count = std::uint32_t(pick(r, {0, 1, 2, 2, 3, 5, 8}));
            const std::uint32_t n = std::uint32_t(pick(r, {0, 1, 3, 4, 4, 5, 8, 12}));
            a.w32(ch + 4, keys);
            a.w16(ch + 8, std::uint16_t(format));
            a.w16(ch + 10, std::uint16_t(count));
            *a.at(ch + 12) = std::uint8_t(n);
            const auto to_half = [](float x) {   // (by truncation; enough for test values)
                const std::uint32_t b = std::bit_cast<std::uint32_t>(x);
                const std::uint32_t sign = (b >> 16u) & 0x8000u;
                const int e = int((b >> 23u) & 0xFFu) - 112;
                if ((b & 0x7FFFFFFFu) == 0u || e <= 0) return std::uint16_t(sign);
                if (e >= 31) return std::uint16_t(sign | 0x7C00u);
                return std::uint16_t(sign | (std::uint32_t(e) << 10u) | ((b >> 13u) & 0x3FFu));
            };
            const std::uint32_t stride = half ? (4u * n * words + 4u) / 2u : 4u * n * words + 4u;
            const std::uint32_t keyc = std::max(count, 1u) + 1u;   // (one past the last, for the count < 2 cases)
            float t0 = pick(r, {0.0f, 1.0f, -2.0f, 10.0f});
            for (std::uint32_t k = 0; k < keyc; ++k) {
                const std::uint32_t at = keys + k * stride;
                float t = t0;
                t0 += pick(r, {0.0f, 0.5f, 1.0f, 2.0f, 3.0f, 7.0f});
                if (r() % 60 == 0) t = std::nanf("");
                if (half) a.w16(at, to_half(t)); else a.wf(at, t);
                for (std::uint32_t w = 0; w < n * words + 4u; ++w) {
                    const float v = r() % 40 == 0 ? pick(r, {std::nanf(""), INFINITY, -0.0f})
                                                  : float(int(r() % 4000) - 2000) / 512.0f;
                    if (half) a.w16(at + 2u + 2u * w, to_half(v));
                    else a.wf(at + 4u + 4u * w, v);
                }
                if (type == 4u && r() % 3 == 0) {   // (unit quaternions, near and opposite ones)
                    const float q[4] = {0.5f, 0.5f, 0.5f, 0.5f};
                    const float sgn = r() % 2 ? -1.0f : 1.0f;
                    for (std::uint32_t c = 0; c < 4u; ++c) {
                        if (half) a.w16(at + 2u + 2u * c, to_half(q[c] * (k % 2 ? sgn : 1.0f)));
                        else a.wf(at + 4u + 4u * c, q[c] * (k % 2 ? sgn : 1.0f));
                    }
                }
            }
            a.w16(cur, std::uint16_t(r() % 5 == 0 ? r() % 2000u : (r() % keyc) * stride));
            a.w32(kControl, 0u);
            AllegrexContext &c = a.ctx;
            c = AllegrexContext{};
            for (int i = 1; i < 32; ++i) c.gpr[i] = r();
            for (int i = 0; i < 32; ++i) c.fpr[i] = float(int(r() % 2000) - 1000) / 100.0f;
            for (std::size_t i = 0; i < c.vfpu.size(); ++i) c.vfpu[i] = float(int(r() % 2000) - 1000) / 256.0f;
            c.vfpu_ctrl[0] = 0xE4u, c.vfpu_ctrl[1] = 0xE4u, c.vfpu_ctrl[2] = 0u, c.vfpu_ctrl[3] = r() & 0x3Fu;
            c.hi = r(), c.lo = r();
            c.gpr[4] = r() % 40 == 0 ? 0u : ch;
            c.gpr[5] = r() % 40 == 0 ? 0u : cur;
            c.gpr[6] = r() % 40 == 0 ? 0u : out;
            const float span = t0;
            c.fpr[12] = r() % 30 == 0 ? pick(r, {std::nanf(""), -0.0f, 0.0f})
                                      : float(int(r() % 4000) - 1000) / 1000.0f * (span + 1.0f);
            c.gpr[29] = kStack, c.gpr[31] = kReturn;
            b.copy_from(a);
            d012::g_natives_on = false;
            const bool ok_a = run(a, false, 5);
            d012::g_natives_on = true;
            const bool ok_b = run(b, true, 5);
            const auto feq = [](float x, float y) {
                return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y) || (std::isnan(x) && std::isnan(y));
            };
            bool same = ok_a && ok_b && a.ctx.gpr[2] == b.ctx.gpr[2] && a.ctx.pc == b.ctx.pc &&
                        a.ctx.gpr[29] == b.ctx.gpr[29] && a.ctx.hi == b.ctx.hi && a.ctx.lo == b.ctx.lo;
            const bool regs = same;
            for (int i : {16, 17, 18, 19, 20, 21, 22, 23, 30}) same = same && a.ctx.gpr[i] == b.ctx.gpr[i];
            for (int i = 20; i < 32; ++i) same = same && feq(a.ctx.fpr[i], b.ctx.fpr[i]);
            bool vf = true;
            for (std::size_t i = 0; i < a.ctx.vfpu.size(); ++i) vf = vf && feq(a.ctx.vfpu[i], b.ctx.vfpu[i]);
            for (int i = 0; i < 4; ++i) vf = vf && a.ctx.vfpu_ctrl[i] == b.ctx.vfpu_ctrl[i];
            bool mem = true;
            for (const auto &p : State::kPages)
                for (std::uint32_t x = p[0]; x < p[0] + p[1]; x += 4) {
                    if (x >= kStack - 0x1000u && x < kStack) continue;
                    if (!feq(std::bit_cast<float>(a.r32(x)), std::bit_cast<float>(b.r32(x)))) { mem = false; break; }
                }
            if (count >= 2u) ++blends; else ++singles;
            if (!(same && vf && mem)) {
                if (differ < 8) {
                    std::printf("case %d differs: ok %d/%d regs %d s/f %d vfpu %d mem %d v0 %08X/%08X type %u half %d fmt %04X count %u n %u\n",
                                k, ok_a, ok_b, regs, same, vf, mem, a.ctx.gpr[2], b.ctx.gpr[2], type, half, format, count, n);
                    for (std::uint32_t x = out; x < out + 64; x += 4)
                        if (a.r32(x) != b.r32(x)) std::printf("  out+%u: %08X %08X\n", x - out, a.r32(x), b.r32(x));
                    if (a.r32(cur) != b.r32(cur)) std::printf("  cursor %08X %08X\n", a.r32(cur), b.r32(cur));
                    for (std::size_t i = 0; i < 32; ++i)
                        if (!feq(a.ctx.vfpu[i], b.ctx.vfpu[i])) std::printf("  vfpu %zu: %g %g\n", i, a.ctx.vfpu[i], b.ctx.vfpu[i]);
                    for (int i = 0; i < 4; ++i)
                        if (a.ctx.vfpu_ctrl[i] != b.ctx.vfpu_ctrl[i]) std::printf("  ctrl %d: %08X %08X\n", i, a.ctx.vfpu_ctrl[i], b.ctx.vfpu_ctrl[i]);
                }
                ++differ;
            }
            continue;
        }
        if (which == 4) {   // 0x089B9150's object and state
            const std::uint32_t obj = kObject, st = kRecords;
            for (int i = 0; i < 64; ++i) *a.at(obj + i) = std::uint8_t(r());
            a.w16(obj + 2, std::uint16_t((r() % 3 ? 0x100u : 0u) | (r() % 2 ? 0x200u : 0u) | (r() & 0xFCFFu)));
            a.w16(obj + 14, std::uint16_t(r() % 8 == 0 ? 0xFFFFu : r() % 12u));
            a.w32(st + 12, r() % 10 == 0 ? 0u : 0x09010000u), a.w32(st + 20, r() % 10 == 0 ? 0u : 0x09020000u);
            a.w16(st + 32, std::uint16_t(r() % 10)), a.w16(st + 36, std::uint16_t(r() % 10));
            a.w32(kControl, r() % 4 == 0 ? 64u : 0u);
            AllegrexContext &c = a.ctx;
            c = AllegrexContext{};
            for (int i = 1; i < 32; ++i) c.gpr[i] = r();
            for (int i = 0; i < 32; ++i) c.fpr[i] = float(int(r() % 2000) - 1000) / 100.0f;
            c.gpr[4] = r() % 30 == 0 ? 0u : obj;
            c.gpr[5] = r() % 30 == 0 ? 0u : 0x09030000u;
            c.gpr[6] = r() % 30 == 0 ? 0u : st;
            c.gpr[29] = kStack, c.gpr[31] = kReturn;
            b.copy_from(a);
            d012::g_natives_on = false;
            const bool ok_a = run(a, false, 4);
            d012::g_natives_on = true;
            const bool ok_b = run(b, true, 4);
            bool same = ok_a && ok_b && a.calls == b.calls && a.ctx.gpr[2] == b.ctx.gpr[2] && a.ctx.pc == b.ctx.pc &&
                        a.ctx.gpr[29] == b.ctx.gpr[29];
            for (int i : {16, 17, 18, 19, 20, 21, 22, 23, 30}) same = same && a.ctx.gpr[i] == b.ctx.gpr[i];
            for (int i = 20; i < 32; ++i)
                same = same && std::bit_cast<std::uint32_t>(a.ctx.fpr[i]) == std::bit_cast<std::uint32_t>(b.ctx.fpr[i]);
            for (std::uint32_t x = kWindow; x < kWindow + 0x8000u; x += 4)
                if (a.r32(x) != b.r32(x)) { same = false; break; }
            if (a.calls.size() > 1) ++blends; else ++singles;
            if (!same) {
                if (differ < 6) {
                    std::printf("case %d differs: ok %d/%d calls %zu/%zu v0 %08X/%08X\n", k, ok_a, ok_b, a.calls.size(),
                                b.calls.size(), a.ctx.gpr[2], b.ctx.gpr[2]);
                    for (std::size_t i = 0; i < std::min(a.calls.size(), b.calls.size()); ++i)
                        if (!(a.calls[i] == b.calls[i]))
                            std::printf("  call %zu: %08X %08X %08X %08X %08X %08X | %08X %08X %08X %08X %08X %08X\n", i,
                                        a.calls[i].target, a.calls[i].a0, a.calls[i].a1, a.calls[i].a2, a.calls[i].a3, a.calls[i].f12,
                                        b.calls[i].target, b.calls[i].a0, b.calls[i].a1, b.calls[i].a2, b.calls[i].a3, b.calls[i].f12);
                }
                ++differ;
            }
            continue;
        }
        if (which == 3) {   // a channel's value into an attachment
            const std::uint32_t att = kObject, recs = kRecords, tex = 0x09004000u;
            for (int i = 0; i < 64; ++i) *a.at(att + i) = std::uint8_t(r());
            *a.at(att + 24) = std::uint8_t(r() % 3);
            *a.at(att + 25) = std::uint8_t(r() % 5 == 0 ? 0xFEu : r() % 4);
            a.w32(att + 20, r() % 30 == 0 ? 0u : recs);
            a.w32(att + 12, r() % 6 == 0 ? 0u : tex);
            a.w16(tex + 18, std::uint16_t(pick(r, {0.0f, 1.0f, 2.0f, 64.0f, 100.0f, 256.0f, 65535.0f})));
            a.w16(tex + 20, std::uint16_t(pick(r, {0.0f, 1.0f, 3.0f, 128.0f, 300.0f, 512.0f})));
            AllegrexContext &c = a.ctx;
            c = AllegrexContext{};
            for (int i = 1; i < 32; ++i) c.gpr[i] = r();
            for (int i = 0; i < 32; ++i) c.fpr[i] = float(int(r() % 2000) - 1000) / 100.0f;
            c.gpr[4] = att;
            c.gpr[5] = r() % 4 == 0 ? r() % 48u : pick(r, {1.0f, 3.0f, 11.0f, 16.0f, 17.0f, 18.0f, 19.0f, 32.0f, 34.0f, 39.0f, 0.0f});
            c.fpr[12] = pick(r, {0.0f, 2.5f, -1.25f, 31.75f, 300.0f, 70000.5f, -0.0f, nan, 1e9f, 0.5f});
            c.gpr[29] = kStack, c.gpr[31] = kReturn;
            b.copy_from(a);
            d012::g_natives_on = false;
            const bool ok_a = run(a, false, 3);
            d012::g_natives_on = true;
            const bool ok_b = run(b, true, 3);
            bool same = ok_a && ok_b && a.calls == b.calls && a.ctx.gpr[2] == b.ctx.gpr[2] && a.ctx.pc == b.ctx.pc &&
                        a.ctx.gpr[29] == b.ctx.gpr[29];
            for (int i : {16, 17, 18, 19, 20, 21, 22, 23, 30}) same = same && a.ctx.gpr[i] == b.ctx.gpr[i];
            for (int i = 20; i < 32; ++i)
                same = same && std::bit_cast<std::uint32_t>(a.ctx.fpr[i]) == std::bit_cast<std::uint32_t>(b.ctx.fpr[i]);
            for (std::uint32_t x = kWindow; x < kWindow + 0x8000u; x += 4) {
                const std::uint32_t u = a.r32(x), w = b.r32(x);
                if (u != w && !(std::isnan(std::bit_cast<float>(u)) && std::isnan(std::bit_cast<float>(w)))) { same = false; break; }
            }
            if (a.calls.size()) ++blends; else ++singles;
            if (!same) {
                if (differ < 6)
                    std::printf("case %d differs: kind %u ok %d/%d calls %zu/%zu v0 %08X/%08X\n", k, a.ctx.gpr[5], ok_a, ok_b,
                                a.calls.size(), b.calls.size(), a.ctx.gpr[2], b.ctx.gpr[2]);
                ++differ;
            }
            continue;
        }
        if (which == 2) {   // an attachment: clips, channels and their tables
            const std::uint32_t att = kObject, recs = kRecords, list = kRecords2, tables = 0x09004000u;
            a.w16(att + 2, std::uint16_t((r() % 8 ? 0x10u : 0u) | (r() & 0xFFEFu)));
            *a.at(att + 24) = std::uint8_t(r() % 3);
            *a.at(att + 25) = std::uint8_t(r() % 5 == 0 ? 0xFFu : r() % 4);
            a.w32(att + 20, r() % 40 == 0 ? 0u : recs);
            for (int c = 0; c < 4; ++c) {
                const std::uint32_t rec = recs + 48 * c;
                a.w32(rec + 8, list);
                a.w16(rec + 12, std::uint16_t(r() % 5 == 0 ? 0 : 1));
                *a.at(rec + 13) = std::uint8_t(r() % 5);
                *a.at(rec + 14) = std::uint8_t(r() % 2);
                const float start = pick(r, {0.0f, 1.0f, 5.0f}), end = start + pick(r, {0.0f, 10.0f, 30.0f, 3.5f});
                a.wf(rec + 20, start), a.wf(rec + 24, end);
                a.wf(rec + 28, pick(r, {1.0f, -1.0f, 0.5f, 0.0f, 2.0f}));
                a.wf(rec + 32, pick(r, {0.0f, 2.5f, 9.99f, 10.0f, 29.5f, -0.5f, 4.0f, 33.0f, nan, 1.0f, 32767.5f, -32769.25f}));
            }
            for (int ch = 0; ch < 6; ch++) {
                const std::uint32_t e = list + 8 * ch, t = tables + 0x100 * ch;
                a.w16(e, std::uint16_t(pick(r, {3.0f, 11.0f, 5.0f, 0.0f, 3.0f})));
                a.w16(e + 2, std::uint16_t((r() % 2 ? 0x80u : 0u) | (r() % 3 == 0 ? 0u : r() % 3 ? 1u : r() % 16u)));
                a.w32(e + 4, t);
                std::uint32_t at = t;
                const int runs = r() % 4;
                for (int q = 0; q < runs; ++q) {
                    if (r() % 2) {   // a positive run and its value
                        a.w16(at, std::uint16_t(1 + r() % 6)), a.w16(at + 2, std::uint16_t(int(r() % 200) - 100)), at += 4;
                    } else {   // n values
                        const int n = 1 + r() % 5;
                        a.w16(at, std::uint16_t(-n)), at += 2;
                        for (int v = 0; v < n; ++v) a.w16(at, std::uint16_t(int(r() % 200) - 100)), at += 2;
                    }
                }
                a.w16(at, 0), a.w16(at + 2, std::uint16_t(int(r() % 200) - 100)), a.w16(at + 4, std::uint16_t(r()));
            }
            a.w32(kControl, r() % 3 ? 0u : 32u);
            a.w32(kControl + 16, r());
            AllegrexContext &c = a.ctx;
            c = AllegrexContext{};
            for (int i = 1; i < 32; ++i) c.gpr[i] = r();
            for (int i = 0; i < 32; ++i) c.fpr[i] = float(int(r() % 2000) - 1000) / 100.0f;
            c.gpr[4] = r() % 50 == 0 ? 0u : att;
            c.gpr[5] = r() % 4 | (r() % 4 == 0 ? r() & ~3u : 0u);
            c.fpr[12] = pick(r, {0.5f, 1.0f, 2.0f, -1.0f, 0.0f, 7.25f, nan, 20.0f});
            c.gpr[29] = kStack, c.gpr[31] = kReturn;
            b.copy_from(a);
            d012::g_natives_on = false;
            const bool ok_a = run(a, false, 2);
            d012::g_natives_on = true;
            const bool ok_b = run(b, true, 2);
            bool same = ok_a && ok_b && a.calls == b.calls && a.ctx.gpr[2] == b.ctx.gpr[2] && a.ctx.pc == b.ctx.pc &&
                        a.ctx.gpr[29] == b.ctx.gpr[29];
            for (int i : {16, 17, 18, 19, 20, 21, 22, 23, 30}) same = same && a.ctx.gpr[i] == b.ctx.gpr[i];
            for (int i = 20; i < 32; ++i)
                same = same && std::bit_cast<std::uint32_t>(a.ctx.fpr[i]) == std::bit_cast<std::uint32_t>(b.ctx.fpr[i]);
            for (std::uint32_t x = kWindow; x < kWindow + kWindowSize; x += 4) {
                if (x >= kStack - 0x1000u && x < kStack) continue;
                const std::uint32_t u = a.r32(x), w = b.r32(x);
                if (u != w && !(std::isnan(std::bit_cast<float>(u)) && std::isnan(std::bit_cast<float>(w)))) { same = false; break; }
            }
            if (a.calls.size()) ++blends; else ++singles;
            if (!same) {
                if (differ < 6) {
                    std::printf("case %d differs: ok %d/%d, calls %zu/%zu, v0 %08X/%08X\n", k, ok_a, ok_b, a.calls.size(),
                                b.calls.size(), a.ctx.gpr[2], b.ctx.gpr[2]);
                    for (std::size_t i = 0; i < std::min(a.calls.size(), b.calls.size()); ++i)
                        if (!(a.calls[i] == b.calls[i]))
                            std::printf("  call %zu: kind %u value %08X | kind %u value %08X\n", i, a.calls[i].a1, a.calls[i].f12,
                                        b.calls[i].a1, b.calls[i].f12);
                    for (std::uint32_t x = kWindow; x < kWindow + 0x3000u; x += 2)
                        if (a.at(x)[0] != b.at(x)[0] || a.at(x)[1] != b.at(x)[1]) { std::printf("  memory %08X\n", x); break; }
                }
                ++differ;
            }
            continue;
        }
        a.w32(0x089D21B4u, std::bit_cast<std::uint32_t>(r() % 8 ? 1.0f : 0.75f));
        a.w32(kControl, r() % 3 ? 0u : r() & 31u);
        a.w32(kControl + 4, r()), a.w32(kControl + 8, r() % 7 - 2), a.w32(kControl + 12, r());
        const std::uint32_t count = r() % 6 == 0 ? 0u : r() % 5u;
        a.w16(kObject + 2, std::uint16_t((r() % 3 == 0 ? 0x400u : 0u) | (r() & 0xF3FFu)));
        a.w16(kObject + 38, std::uint16_t(r() % 4));
        a.w32(kObject + 24, kAttachments);
        for (int i = 0; i < 8; ++i) a.w32(kAttachments + 16 * i + 4, 0x09400000u + r() % 4096u);
        a.w16(kObject + 40, std::uint16_t(count));
        a.w16(kObject + 42, std::uint16_t(int(r() % 8) - 2));
        a.w32(kObject + 28, kRecords);
        a.wf(kObject + 44, pick(r, {-1.0f, 0.0f, 0.5f, 2.0f, 0.016f, nan, 0.25f}));
        for (std::uint32_t base : {kRecords, kRecords2})
            for (int i = 0; i < 8; ++i) a.wf(base + 48 * i + 32, pick(r, {0.0f, 0.25f, 0.5f, 1.0f, 1.5f, 0.999f, nan, -0.5f}));
        AllegrexContext &c = a.ctx;
        c = AllegrexContext{};
        for (int i = 1; i < 32; ++i) c.gpr[i] = r();
        for (int i = 0; i < 32; ++i) c.fpr[i] = float(int(r() % 2000) - 1000) / 100.0f;
        c.gpr[4] = r() % 50 == 0 ? 0u : kObject;
        c.gpr[5] = r();
        c.fpr[12] = pick(r, {0.016f, 0.033f, -0.016f, 0.0f, -0.0f, 1.0f, nan, 3.0f});
        c.gpr[29] = kStack, c.gpr[31] = kReturn;
        b.copy_from(a);
        if ((a.r32(kObject + 2) & 0x400u) && a.r32(kObject + 38) % 65536u) ++attachments;
        d012::g_natives_on = false;
        const bool ok_a = run(a, false, 1);
        d012::g_natives_on = true;
        const bool ok_b = run(b, true, 1);
        if (count) {
            if (a.calls.size() > 2u || (a.calls.size() == 2u && a.calls[0].a3 == 0u && count > 1u)) ++blends;
            else ++singles;
        }
        bool same = ok_a && ok_b && a.calls == b.calls && a.ctx.gpr[2] == b.ctx.gpr[2] && a.ctx.pc == b.ctx.pc &&
                    a.ctx.gpr[29] == b.ctx.gpr[29];
        for (int i : {16, 17, 18, 19, 20, 21, 22, 23, 30}) same = same && a.ctx.gpr[i] == b.ctx.gpr[i];
        for (int i = 20; i < 32; ++i)
            same = same && std::bit_cast<std::uint32_t>(a.ctx.fpr[i]) == std::bit_cast<std::uint32_t>(b.ctx.fpr[i]);
        // the memory window, the dead frame below the caller's sp left out
        for (const auto &p : State::kPages)
            for (std::uint32_t x = p[0]; x < p[0] + p[1]; x += 4) {
                if (x >= kStack - 0x1000u && x < kStack) continue;
                const std::uint32_t u = a.r32(x), w = b.r32(x);
                if (u != w && !(std::isnan(std::bit_cast<float>(u)) && std::isnan(std::bit_cast<float>(w)))) { same = false; break; }
            }
        if (!same) {
            if (differ < 6) {
                std::printf("case %d differs: ok %d/%d, calls %zu/%zu, v0 %08X/%08X, pc %08X/%08X\n", k, ok_a, ok_b,
                            a.calls.size(), b.calls.size(), a.ctx.gpr[2], b.ctx.gpr[2], a.ctx.pc, b.ctx.pc);
                for (std::size_t i = 0; i < std::max(a.calls.size(), b.calls.size()); ++i) {
                    const Call x = i < a.calls.size() ? a.calls[i] : Call{}, y = i < b.calls.size() ? b.calls[i] : Call{};
                    if (!(x == y))
                        std::printf("  call %zu: %08X a1 %08X a2 %08X a3 %u f13 %08X | %08X a1 %08X a2 %08X a3 %u f13 %08X\n", i,
                                    x.target, x.a1, x.a2, x.a3, x.f13, y.target, y.a1, y.a2, y.a3, y.f13);
                }
            }
            ++differ;
        }
    }
    if (which == 13)
        std::printf("0x089B1994 split, cases %d: differ %d; split %d, not %d; groups taken by the worker %u of the jobs %u (fast mask %d)\n",
                    cases, differ, blends, singles, d012::split::pool().worker_groups.load(), d012::split::pool().jobs.load(), d012_fast_mask);
    else if (which == 12)
        std::printf("0x089B2CCC, cases %d: differ %d; ancestor %d, not %d\n", cases, differ, blends, singles);
    else if (which == 10)
        std::printf("0x089B2974, cases %d: differ %d; with bones %d, without %d; time generated %.1f ms, native %.1f ms\n", cases,
                    differ, blends, singles, g_time_generated * 1e3, g_time_native * 1e3);
    else if (which == 9)
        std::printf("0x089B81B4, cases %d: differ %d; with calls %d, without %d\n", cases, differ, blends, singles);
    else if (which == 8)
        std::printf("0x089B83AC, cases %d: differ %d; with calls %d, without %d\n", cases, differ, blends, singles);
    else if (which == 6 || which == 7)
        std::printf("%s, cases %d: differ %d\n", which == 6 ? "0x089B7F8C" : "0x089B7DF0", cases, differ);
    else if (which == 5)
        std::printf("0x089B86C4, cases %d: differ %d; searched %d, fewer than two keys %d\n", cases, differ, blends, singles);
    else if (which == 4)
        std::printf("0x089B9150, cases %d: differ %d; two calls %d, fewer %d\n", cases, differ, blends, singles);
    else if (which == 3)
        std::printf("0x089BD344, cases %d: differ %d; tail calls %d, others %d\n", cases, differ, blends, singles);
    else if (which == 2)
        std::printf("0x089BD534, cases %d: differ %d; with calls %d, without %d\n", cases, differ, blends, singles);
    else
        std::printf("0x089B263C, cases %d: differ %d; blends %d, single motions %d, with attachments %d\n", cases, differ,
                    blends, singles, attachments);
    return differ != 0;
}
