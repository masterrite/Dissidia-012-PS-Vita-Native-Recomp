// 0x088BF4CC written by hand (d012_native_lookup.hpp) against the generated code, bit for bit: objects with
// both tables sorted (and now and then out of order, empty, of a negative or odd byte size, or absent), keys
// present, absent, between and past the entries, as words and cut to halfwords (with their bits set in the
// bitmap or not), values 0 and not. Compared: v0, v1, pc, the callee-saved registers and the memory window
// (except the dead frames below sp).
// Usage: lookup_test [cases] [seed]; built by lookup_test.sh.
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
#include "lookup_units.inc"   // void register_recomp_unit_N(CorpusRuntime &); for the units the test links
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
constexpr std::uint32_t kObject = 0x09000000u, kWords = 0x09002000u, kHalves = 0x09004000u, kStack = 0x09080000u;
constexpr std::uint32_t kWindow = 0x09000000u, kWindowSize = 0x00080000u;

struct State {
    std::vector<std::uint8_t> mem = std::vector<std::uint8_t>((64u << 20u) + (1u << 20u));
    std::uint8_t *ram() { return mem.data() + 65536; }
    std::uint8_t *at(std::uint32_t a) { return ram() + (a & 0x03FFFFFFu); }
    void w32(std::uint32_t a, std::uint32_t v) { std::memcpy(at(a), &v, 4); }
    void w16(std::uint32_t a, std::uint16_t v) { std::memcpy(at(a), &v, 2); }
    AllegrexContext ctx{};
    void copy_from(State &o) {
        std::memcpy(at(kWindow), o.at(kWindow), kWindowSize);
        ctx = o.ctx;
    }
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
}  // namespace

int main(int argc, char **argv) {
    const int cases = argc > 1 ? std::atoi(argv[1]) : 100000;
    std::mt19937 r(argc > 2 ? std::atoi(argv[2]) : 1);
    {
        std::vector<std::uint8_t> scratch(1u << 16u);
        TestRuntime registrar(scratch.data());
#include "lookup_units_register.inc"
    }
    for (const auto &[address, function] : g_functions)
        if (address >= kChainBase && address - kChainBase < kChainSlots * 4u) g_chain_table[(address - kChainBase) >> 2u] = function;
    static State base, a, b;
    int differ = 0, found = 0;
    for (int n = 0; n < cases; ++n) {
        std::memset(base.at(kWindow), 0, kWindowSize);
        for (std::uint32_t at = kStack - 0x100u; at < kStack; at += 4u) base.w32(at, r());
        // the word-keyed table: sorted keys (spread, negatives too), values 0 now and then
        const int nw = r() % 8 == 0 ? 0 : 1 + r() % 60;
        std::vector<std::int32_t> keys;
        std::int32_t k = static_cast<std::int32_t>(r() % 2000) - 1000;
        for (int i = 0; i < nw; ++i) { keys.push_back(k); k += 1 + static_cast<std::int32_t>(r() % (r() % 4 == 0 ? 100000u : 5u)); }
        if (r() % 20 == 0 && nw > 1) std::swap(keys[r() % nw], keys[r() % nw]);   // out of order
        for (int i = 0; i < nw; ++i) {
            base.w32(kWords + 8u * i, static_cast<std::uint32_t>(keys[i]));
            base.w32(kWords + 8u * i + 4u, r() % 5 == 0 ? 0u : r());
        }
        base.w32(kObject + 1496u, r() % 10 == 0 ? 0u : kWords);
        base.w32(kObject + 1500u, r() % 30 == 0 ? static_cast<std::uint32_t>(-1 - static_cast<int>(r() % 3)) : static_cast<std::uint32_t>(nw));
        // the halfword-keyed table and the bitmap (up to 4096 keys)
        const int nh = r() % 8 == 0 ? 0 : 1 + r() % 60;
        std::vector<std::int32_t> halves;
        std::int32_t h = static_cast<std::int32_t>(r() % 400) - 200;
        for (int i = 0; i < nh; ++i) { halves.push_back(h); h += 1 + static_cast<std::int32_t>(r() % 7); }
        if (r() % 20 == 0 && nh > 1) std::swap(halves[r() % nh], halves[r() % nh]);
        for (int i = 0; i < nh; ++i) {
            base.w16(kHalves + 8u * i, static_cast<std::uint16_t>(halves[i]));
            base.w16(kHalves + 8u * i + 2u, static_cast<std::uint16_t>(r()));
            base.w32(kHalves + 8u * i + 4u, r() % 5 == 0 ? 0u : r());
        }
        base.w32(kObject + 0u, kHalves);
        base.w32(kObject + 4u, static_cast<std::uint32_t>(nh));
        for (std::uint32_t i = 0; i < 128u; ++i) base.w32(kObject + 8u + 4u * i, r() % 3 == 0 ? 0xFFFFFFFFu : r());
        // the key: one of the tables' (word or halfword), near one, or anything
        std::uint32_t key;
        const int pick = static_cast<int>(r() % 6);
        if (pick == 0 && nw) key = static_cast<std::uint32_t>(keys[r() % nw]);
        else if (pick == 1 && nh) key = static_cast<std::uint32_t>(halves[r() % nh]) & (r() % 2 ? 0xFFFFu : 0xFFFFFFFFu);
        else if (pick == 2 && nh) key = (static_cast<std::uint32_t>(halves[r() % nh]) & 0xFFFFu) | (r() % 64u << 16u);
        else if (pick == 3 && nw) key = static_cast<std::uint32_t>(keys[r() % nw] + static_cast<std::int32_t>(r() % 3) - 1);
        else if (pick == 4) key = r() % 4096u;
        else key = r();
        if (key >= 4096u && r() % 2) key &= 0xFFFu;   // (the bitmap covers 4096 bits)
        for (int i = 1; i < 32; ++i) base.ctx.gpr[i] = r();
        base.ctx.gpr[4] = kObject;
        base.ctx.gpr[5] = key;
        base.ctx.gpr[29] = kStack;
        base.ctx.gpr[31] = kReturn;
        a.copy_from(base);
        b.copy_from(base);
        d012::g_natives_on.store(false);
        if (!run(a, 0x088BF4CCu)) { std::fprintf(stderr, "case %d: generated stopped at %08X\n", n, a.ctx.pc); return 2; }
        d012::g_natives_on.store(true);
        if (!run(b, 0x088BF4CCu)) { std::fprintf(stderr, "case %d: native stopped at %08X\n", n, b.ctx.pc); return 2; }
        bool same = a.ctx.gpr[2] == b.ctx.gpr[2] && a.ctx.gpr[3] == b.ctx.gpr[3] && a.ctx.pc == b.ctx.pc;
        for (int i : {16, 17, 18, 19, 20, 21, 22, 23, 28, 29, 30, 31}) same = same && a.ctx.gpr[i] == b.ctx.gpr[i];
        same = same && std::memcmp(a.at(kWindow), b.at(kWindow), kStack - 0x100u - kWindow) == 0;
        if (a.ctx.gpr[2] != 0u) ++found;
        if (!same && ++differ <= 10)
            std::fprintf(stderr, "case %d (key %08X) differs: v0 %08X / %08X\n", n, key, a.ctx.gpr[2], b.ctx.gpr[2]);
    }
    std::printf("lookup_test: 0x088BF4CC, %d cases, %d differ; a value found %d\n", cases, differ, found);
    return differ == 0 ? 0 : 1;
}
