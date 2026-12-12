// Runs each function of programs.py from random states and prints a digest of
// the final guest state per case. Built once with the interpreter only (the
// reference) and once per generator configuration; run.py compares them.
#include "psprecomp/elf32.hpp"
#include "psprecomp/interpreter.hpp"
#include "psprecomp/runtime.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

#if defined(LOOP_TEST_HOOKS)
#include "test_hooks.hpp"
#endif

namespace psprecomp {
#if !defined(LOOP_TEST_INTERPRETER)
void register_generated_functions(CorpusRuntime &runtime);
#endif
}

using namespace psprecomp;

namespace {
constexpr std::uint32_t kData = 0x08900000u, kFloats = 0x08980000u, kStackTop = 0x08A00000u,
                        kSentinel = 0x08A10000u;

std::uint64_t fnv(std::uint64_t h, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) h = (h ^ ((v >> (8 * i)) & 0xFFu)) * 0x100000001B3ull;
    return h;
}

std::uint64_t digest(const AllegrexContext &c, GuestMemory &m) {
    std::uint64_t h = 0xCBF29CE484222325ull;
    for (int i = 1; i < 32; ++i) h = fnv(h, c.gpr[i]);
    h = fnv(h, c.hi);
    h = fnv(h, c.lo);
    for (int i = 0; i < 32; ++i) h = fnv(h, c.fpr_bits(static_cast<std::uint32_t>(i)));
    for (std::uint32_t a = kData; a < kData + 0x200u; a += 4) h = fnv(h, m.load32(a));
    for (std::uint32_t a = kFloats; a < kFloats + 0x100u; a += 4) h = fnv(h, m.load32(a));
    for (std::uint32_t a = kStackTop - 0x200u; a < kStackTop; a += 4) h = fnv(h, m.load32(a));
    return h;
}
} // namespace

int main(int argc, char **argv) {
    if (argc < 4) {
        std::fprintf(stderr, "usage: driver <elf> <cases> <name>=<address> ...\n");
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary);
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const int cases = std::atoi(argv[2]);

    Runtime rt;
    auto elf = Elf32Image::from_bytes(bytes, "loop_locals.elf");
    (void)elf.load_and_relocate(rt.memory(), kDefaultPspUserLoadBase);
    // Returning to the sentinel stops the interpreter (a registered function
    // is a dispatch point) and ends the generated code's local dispatch.
    rt.register_function(kSentinel, [](CorpusRuntime &, AllegrexContext &) {}, "sentinel");
#if !defined(LOOP_TEST_INTERPRETER)
    register_generated_functions(rt);
#endif
    const char *fast_env = std::getenv("LOOP_TEST_FAST_LOOPS");
    rt.fast_loops_ = fast_env == nullptr || fast_env[0] != '0';
#if defined(LOOP_TEST_HOOKS)
    if (!loop_locals_test::installed) {
        std::fprintf(stderr, "the hook's installed statement did not run\n");
        return 3;
    }
#endif

#if defined(LOOP_TEST_HOOKS)
    std::uint64_t observed_total = 0;  // over every f_hooked case
#endif
    for (int arg = 3; arg < argc; ++arg) {
        const std::string spec = argv[arg];
        const std::string name = spec.substr(0, spec.find('='));
        const auto address = static_cast<std::uint32_t>(std::stoul(spec.substr(spec.find('=') + 1), nullptr, 0));
        std::mt19937 rng(0x5EEDu ^ address);
        for (int n = 0; n < cases; ++n) {
            AllegrexContext c{};
            for (int i = 1; i < 32; ++i) c.gpr[i] = rng();
            for (int i = 0; i < 32; ++i) c.fpr[i] = static_cast<float>(static_cast<int>(rng() % 2001u) - 1000) / 8.0f;
            c.hi = rng();
            c.lo = rng();
            for (std::uint32_t a = kData; a < kData + 0x200u; a += 4) {
                // Small values often, so that equality exits and "skip" paths happen.
                const std::uint32_t v = rng();
                rt.memory().store32(a, (v & 3u) == 0u ? (v >> 28) : v);
            }
            for (std::uint32_t a = kFloats; a < kFloats + 0x100u; a += 4)
                rt.memory().store32(a, std::bit_cast<std::uint32_t>(static_cast<float>(rng() % 257u) / 4.0f));
            for (std::uint32_t a = kStackTop - 0x200u; a < kStackTop; a += 4) rt.memory().store32(a, rng());
            c.gpr[4] = rng() & 0x3Fu;                                 // a0: counts
            c.gpr[5] = kData + (rng() & 0xFCu);                       // a1: word pointer
            c.gpr[6] = (rng() & 1u) ? rt.memory().load32(c.gpr[5] + 4u * (rng() & 7u)) : (rng() & 15u);
            c.gpr[7] = kFloats + 4u * (rng() & 15u);                  // a3: float pointer
            c.gpr[29] = kStackTop - 0x100u;
            c.gpr[31] = kSentinel;
            if (name == "f_nested") c.gpr[6] = kData + (rng() & 0xFFu); // a2: unaligned pointer
#if defined(LOOP_TEST_HOOKS)
            loop_locals_test::observed = 0;
            const std::uint64_t head_passes = c.gpr[4] & 15u;
#endif
#if defined(LOOP_TEST_INTERPRETER)
            c.pc = address;
            for (int step = 0; step < 1000 && c.pc != kSentinel; ++step)
                if (interpret_allegrex(rt, c, 1'000'000u) == InterpreterExit::Unreachable) break;
#else
            if (!rt.invoke_isolated_aot(address, c)) {
                std::fprintf(stderr, "%s: no generated function\n", name.c_str());
                return 4;
            }
#endif
            if (c.pc != kSentinel) {
                std::fprintf(stderr, "%s case %d: stopped at 0x%08X\n", name.c_str(), n, c.pc);
                return 5;
            }
            std::printf("%s %d %016llx\n", name.c_str(), n, static_cast<unsigned long long>(digest(c, rt.memory())));
#if defined(LOOP_TEST_HOOKS)
            // The observe hook sees t0 at the loop head: n, n-1, ..., 1 (n = a0 & 15),
            // or a single pass with 0. A stale register would give another sum.
            if (name == "f_hooked" && loop_locals_test::observed != head_passes * (head_passes + 1u) / 2u) {
                std::fprintf(stderr, "f_hooked case %d: observe hook saw a sum of %llu, expected %llu\n", n,
                             static_cast<unsigned long long>(loop_locals_test::observed),
                             static_cast<unsigned long long>(head_passes * (head_passes + 1u) / 2u));
                return 6;
            }
            if (name == "f_hooked") observed_total += loop_locals_test::observed;
#endif
        }
    }
#if defined(LOOP_TEST_HOOKS)
    std::fprintf(stderr, "hooks: observed sum %llu, replaced blocks %llu",
                 static_cast<unsigned long long>(observed_total),
                 static_cast<unsigned long long>(loop_locals_test::replaced));
#if defined(LOOP_TEST_TOGGLE)
    // The setting must really have changed inside the loops, many times.
    if (loop_locals_test::toggles < 100u) {
        std::fprintf(stderr, "\nthe loop setting changed only %llu times\n",
                     static_cast<unsigned long long>(loop_locals_test::toggles));
        return 7;
    }
    std::fprintf(stderr, ", loop setting changed %llu times inside calls",
                 static_cast<unsigned long long>(loop_locals_test::toggles));
#endif
    std::fprintf(stderr, "\n");
#endif
    return 0;
}
