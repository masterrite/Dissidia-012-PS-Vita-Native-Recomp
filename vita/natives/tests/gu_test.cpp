// 0x089A12FC written by hand (d012_native_gu_state.hpp) against the generated code, bit for bit: random
// contexts and list places, every state number and some past the table, values 0, 1 and others, and now and
// then a changed jump table (the native must then leave it to the generated code). Compared: v0, v1, pc, the
// callee-saved registers and the memory (the context, the list, the table).
// Usage: gu_test [cases] [seed] [the table's 88 bytes from the game's executable]; built by gu_test.sh.
#include "fast_prelude.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <limits>
#include <map>
#include <random>
#include <vector>
#include "psprecomp/corpus_abi.hpp"
#include "d012_hot_natives.hpp"
using namespace psprecomp;

namespace psprecomp {
#include "gu_units.inc"   // void register_recomp_unit_N(CorpusRuntime &); for the units the test links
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
    std::fprintf(stderr, "ground_test: %s\n", what);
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
std::vector<CorpusFunction> g_chain_table(kChainSlots, nullptr);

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
constexpr std::uint32_t kContext = 0x09000000u, kList = 0x09001000u, kStack = 0x09080000u;
constexpr std::uint32_t kWindow = 0x09000000u, kWindowSize = 0x00090000u;

struct State {
    std::vector<std::uint8_t> mem = std::vector<std::uint8_t>((64u << 20u) + (1u << 20u));
    std::uint8_t *ram() { return mem.data() + 65536; }
    std::uint8_t *at(std::uint32_t a) { return ram() + (a & 0x03FFFFFFu); }
    void w32(std::uint32_t a, std::uint32_t v) { std::memcpy(at(a), &v, 4); }
    std::uint32_t r32(std::uint32_t a) { std::uint32_t v; std::memcpy(&v, at(a), 4); return v; }
    AllegrexContext ctx{};
    static constexpr std::uint32_t kPages[][2]{{kWindow, kWindowSize}, {0x089D1000u, 0x1000u}};
    void copy_from(State &o) {
        for (const auto &p : kPages) std::memcpy(at(p[0]), o.at(p[0]), p[1]);
        ctx = o.ctx;
    }
};

bool run(State &s, std::uint32_t entry) {
    TestRuntime rt(s.ram());
    s.ctx.pc = entry;
    for (int steps = 0; steps < 1000; ++steps) {
        if (s.ctx.pc == kReturn) return true;
        if (!chained_call(rt, s.ctx, nullptr)) return false;
    }
    return false;
}
}  // namespace

int main(int argc, char **argv) {
    const int cases = argc > 1 ? std::atoi(argv[1]) : 100000;
    std::mt19937 r(argc > 2 ? std::atoi(argv[2]) : 1);
    {
        std::vector<std::uint8_t> scratch(1u << 16u);
        TestRuntime registrar(scratch.data());
#include "gu_units_register.inc"
    }
    for (const auto &[address, function] : g_functions)
        if (address >= kChainBase && address - kChainBase < kChainSlots * 4u) g_chain_table[(address - kChainBase) >> 2u] = function;
    static State base, a, b;
    // the game's jump table, read from the game's executable (the test's argv[3]: the table's 88 bytes)
    std::uint32_t table[22];
    {
        FILE *f = std::fopen(argv[3], "rb");
        if (!f || std::fread(table, 4, 22, f) != 22) { std::fprintf(stderr, "table\n"); return 2; }
        std::fclose(f);
    }
    int differ = 0, declined = 0, by_state[24] = {};
    for (int n = 0; n < cases; ++n) {
        for (std::uint32_t i = 0; i < 22u; ++i) base.w32(0x089D18F4u + 4u * i, table[i]);
        if (r() % 20 == 0) base.w32(0x089D18F4u + 4u * (r() % 22u), table[r() % 22u]);   // a changed table (known targets)
        if (r() % 50 == 0) {   // a target the native doesn't know: it must decline, changing nothing
            State &c = a;
            c.copy_from(base);
            const std::uint32_t slot = r() % 22u;
            c.w32(0x089D18F4u + 4u * slot, 0x08900000u | (r() & 0xFFFCu));
            c.ctx.gpr[4] = kContext, c.ctx.gpr[5] = slot, c.ctx.gpr[31] = kReturn;
            const AllegrexContext before = c.ctx;
            d012::g_natives_on.store(true);
            AotFastView view(nullptr, nullptr, c.ram(), 0x03FFFFFFu, 0x03FFFFFEu, 0x03FFFFFCu, false);
            std::vector<std::uint8_t> window(c.at(kWindow), c.at(kWindow) + kWindowSize);
            if (d012::gu_state(c.ctx, view) || std::memcmp(&before, &c.ctx, sizeof before) != 0 ||
                std::memcmp(window.data(), c.at(kWindow), kWindowSize) != 0) {
                std::fprintf(stderr, "case %d: the native took an unknown target\n", n);
                return 2;
            }
            ++declined;
        }
        for (std::uint32_t at = kContext; at < kContext + 0x400u; at += 4u) base.w32(at, r() % 4 == 0 ? r() : r() % 1024u);
        for (std::uint32_t at = kList; at < kList + 0x100u; at += 4u) base.w32(at, r());
        base.w32(kContext + 8u, kList + 4u * (r() % 16u));
        for (int i = 1; i < 32; ++i) base.ctx.gpr[i] = r();
        const std::uint32_t state = r() % 10 == 0 ? r() % 64u : r() % 22u;
        base.ctx.gpr[4] = kContext;
        base.ctx.gpr[5] = r() % 200 == 0 ? r() : state;
        base.ctx.gpr[6] = r() % 3 == 0 ? 0u : (r() % 2 ? 1u : r() & 0xFFFFFFu);
        base.ctx.gpr[29] = kStack;
        base.ctx.gpr[31] = kReturn;
        a.copy_from(base);
        b.copy_from(base);
        d012::g_natives_on.store(false);
        if (!run(a, 0x089A12FCu)) { std::fprintf(stderr, "case %d: generated stopped at %08X\n", n, a.ctx.pc); return 2; }
        d012::g_natives_on.store(true);
        if (!run(b, 0x089A12FCu)) { std::fprintf(stderr, "case %d: native stopped at %08X\n", n, b.ctx.pc); return 2; }
        bool same = a.ctx.gpr[2] == b.ctx.gpr[2] && a.ctx.gpr[3] == b.ctx.gpr[3] && a.ctx.pc == b.ctx.pc;
        for (int i : {16, 17, 18, 19, 20, 21, 22, 23, 28, 29, 30, 31}) same = same && a.ctx.gpr[i] == b.ctx.gpr[i];
        for (const auto &p : State::kPages) same = same && std::memcmp(a.at(p[0]), b.at(p[0]), p[1]) == 0;
        ++by_state[std::min<std::uint32_t>(base.ctx.gpr[5], 23u)];
        if (!same && ++differ <= 10)
            std::fprintf(stderr, "case %d (state %u, value %08X) differs: v0 %08X/%08X v1 %08X/%08X\n", n, base.ctx.gpr[5],
                         base.ctx.gpr[6], a.ctx.gpr[2], b.ctx.gpr[2], a.ctx.gpr[3], b.ctx.gpr[3]);
    }
    std::printf("gu_test: 0x089A12FC, %d cases, %d differ, %d unknown targets declined; per state:", cases, differ, declined);
    for (int i = 0; i < 24; ++i) std::printf(" %d", by_state[i]);
    std::printf("\n");
    return differ == 0 ? 0 : 1;
}
