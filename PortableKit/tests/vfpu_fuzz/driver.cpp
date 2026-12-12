// The VFPU fuzz test's driver (run.py builds it once with the interpreter,
// -DVFPU_FUZZ_INTERPRETER, and once with each configuration's generated
// code). For every test function and case it seeds a context from a fixed
// seed, runs the function and prints a digest of everything it can change:
// the integer, FPU and VFPU registers, the VFPU control registers and the
// data area (VFPU loads and stores go through a0, which points into it).
#include "psprecomp/elf32.hpp"
#include "psprecomp/interpreter.hpp"
#include "psprecomp/runtime.hpp"

#include <bit>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

namespace psprecomp {
#if !defined(VFPU_FUZZ_INTERPRETER)
void register_generated_functions(CorpusRuntime &runtime);
#endif
}

using namespace psprecomp;

namespace {
constexpr std::uint32_t kData = 0x08900000u, kDataSize = 0x400u, kStackTop = 0x08A00000u, kSentinel = 0x08A10000u;

// VFPU_FUZZ_CANON_NAN: every NaN (and every word with a NaN's pattern) counts
// as one NaN, its sign and payload aside: on the host, which operand's payload
// an operation keeps depends on the order the compiler gives its operands.
const bool g_canon_nan = std::getenv("VFPU_FUZZ_CANON_NAN") != nullptr;
std::uint32_t canon(std::uint32_t v) {
    return g_canon_nan && (v & 0x7F800000u) == 0x7F800000u && (v & 0x007FFFFFu) != 0u ? 0x7FC00000u : v;
}

std::uint64_t fnv(std::uint64_t h, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) h = (h ^ ((v >> (8 * i)) & 0xFFu)) * 0x100000001B3ull;
    return h;
}

std::uint64_t digest(const AllegrexContext &c, GuestMemory &m) {
    std::uint64_t h = 0xCBF29CE484222325ull;
    for (int i = 1; i < 32; ++i) h = fnv(h, c.gpr[i]);
    h = fnv(h, c.hi);
    h = fnv(h, c.lo);
    for (int i = 0; i < 32; ++i) h = fnv(h, canon(c.fpr_bits(static_cast<std::uint32_t>(i))));
    for (const float v : c.vfpu) h = fnv(h, canon(std::bit_cast<std::uint32_t>(v)));
    for (const std::uint32_t v : c.vfpu_ctrl) h = fnv(h, v);
    for (std::uint32_t a = kData; a < kData + kDataSize; a += 4) h = fnv(h, canon(m.load32(a)));
    return h;
}

// A VFPU value: mostly ordinary numbers, sometimes the special ones.
float vfpu_value(std::mt19937 &rng) {
    switch (rng() % 16u) {
    case 0: return 0.0f;
    case 1: return -0.0f;
    case 2: return std::bit_cast<float>(0x7F800000u);  // +inf
    case 3: return std::bit_cast<float>(0xFF800000u);  // -inf
    case 4: return std::bit_cast<float>(static_cast<std::uint32_t>(0x7FC00000u | (rng() & 0x3FFFFFu)));  // a NaN with a payload
    case 5: return std::bit_cast<float>(static_cast<std::uint32_t>(rng() & 0x007FFFFFu));  // a denormal
    case 6: return 1.0f;
    case 7: return static_cast<float>(static_cast<int>(rng() % 5u) - 2);
    default: return static_cast<float>(static_cast<int>(rng() % 40001u) - 20000) / 256.0f;
    }
}
// VFPU_FUZZ_DUMP: every value instead of the digest, one "field=hex" a word
// (run.py --explain compares them).
void dump(const std::string &name, int n, const AllegrexContext &c, GuestMemory &m) {
    std::printf("%s %d", name.c_str(), n);
    for (int i = 1; i < 32; ++i) std::printf(" r%d=%08X", i, c.gpr[i]);
    std::printf(" hi=%08X lo=%08X", c.hi, c.lo);
    for (int i = 0; i < 32; ++i) std::printf(" f%d=%08X", i, c.fpr_bits(static_cast<std::uint32_t>(i)));
    for (std::size_t i = 0; i < c.vfpu.size(); ++i) std::printf(" v%zu=%08X", i, std::bit_cast<std::uint32_t>(c.vfpu[i]));
    for (std::size_t i = 0; i < c.vfpu_ctrl.size(); ++i) std::printf(" ctrl%zu=%08X", i, c.vfpu_ctrl[i]);
    for (std::uint32_t a = kData; a < kData + kDataSize; a += 4) std::printf(" m%03X=%08X", a - kData, m.load32(a));
    std::printf("\n");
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
    auto elf = Elf32Image::from_bytes(bytes, "vfpu_fuzz.elf");
    (void)elf.load_and_relocate(rt.memory(), kDefaultPspUserLoadBase);
    rt.register_function(kSentinel, [](CorpusRuntime &, AllegrexContext &) {}, "sentinel");
#if !defined(VFPU_FUZZ_INTERPRETER)
    register_generated_functions(rt);
#endif
    for (int arg = 3; arg < argc; ++arg) {
        const std::string spec = argv[arg];
        const std::string name = spec.substr(0, spec.find('='));
        const auto address = static_cast<std::uint32_t>(std::stoul(spec.substr(spec.find('=') + 1), nullptr, 0));
        std::mt19937 rng(0xF00Du ^ address);
        for (int n = 0; n < cases; ++n) {
            AllegrexContext c{};
            for (int i = 1; i < 32; ++i) c.gpr[i] = static_cast<std::uint32_t>(rng());
            for (int i = 0; i < 32; ++i) c.fpr[i] = static_cast<float>(static_cast<int>(rng() % 2001u) - 1000) / 8.0f;
            c.hi = rng();
            c.lo = rng();
            for (float &v : c.vfpu) v = vfpu_value(rng);
            // No prefix pending, identity swizzles (as at any function's
            // start); the condition bits and the random generator's state random.
            c.vfpu_ctrl[0] = 0xE4u;  // SPFX
            c.vfpu_ctrl[1] = 0xE4u;  // TPFX
            c.vfpu_ctrl[2] = 0u;     // DPFX
            c.vfpu_ctrl[3] = rng() & 0x3Fu;  // CC
            for (int i = 8; i < 16; ++i) c.vfpu_ctrl[static_cast<std::size_t>(i)] = rng();
            for (std::uint32_t a = kData; a < kData + kDataSize; a += 4)
                rt.memory().store32(a, (rng() & 1u) ? std::bit_cast<std::uint32_t>(vfpu_value(rng)) : rng());
            c.gpr[4] = kData;  // a0: the data area (VFPU loads and stores)
            c.gpr[29] = kStackTop - 0x100u;
            c.gpr[31] = kSentinel;
#if defined(VFPU_FUZZ_INTERPRETER)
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
            if (std::getenv("VFPU_FUZZ_DUMP") != nullptr)
                dump(name, n, c, rt.memory());
            else
                std::printf("%s %d %016llx\n", name.c_str(), n, static_cast<unsigned long long>(digest(c, rt.memory())));
        }
    }
    return 0;
}
