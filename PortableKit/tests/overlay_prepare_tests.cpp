// Runtime::capture_registrations + adopt_parked against a real install: an
// overlay's registrations prepared as parked ones before its first install
// must leave, once restored, the same function and the same chain entry at
// every address of the window as installing them does (later registrations of
// an address winning; names that are not recomp_unit_ not chainable;
// unaligned addresses and addresses outside the window not in the tables).
// (The tables are private: this test compares them directly. Everything
// runtime.hpp includes comes first, so only Runtime itself is opened.)
#include "psprecomp/allegrex_context.hpp"
#include "psprecomp/corpus_abi.hpp"
#include "psprecomp/guest_memory.hpp"
#include "psprecomp/nid_registry.hpp"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>
#include <random>
#define private public
#define protected public
#include "psprecomp/runtime.hpp"
#undef private
#undef protected

#include <cstdio>
#include <random>
#include <string>
#include <vector>

using namespace psprecomp;

namespace {
template <int N>
void fn(CorpusRuntime &, AllegrexContext &) {}
using F = Runtime::RecompiledFunction;
const F kFunctions[] = {&fn<0>, &fn<1>, &fn<2>, &fn<3>, &fn<4>, &fn<5>, &fn<6>, &fn<7>};

constexpr std::uint32_t kWindow = 0x089DD4C0u, kSize = 0x00180000u;

struct Probe : Runtime {
    F chain(std::uint32_t address) const {
        const std::uint32_t slot = (address - chain_table_base_) >> 2u;
        return slot < chain_table_slots_ ? reinterpret_cast<F>(chain_table_[slot]) : nullptr;
    }
};

struct Registration {
    std::uint32_t address;
    int function;
    std::string name;
};

void install(Runtime &rt, const std::vector<Registration> &list) {
    for (const Registration &r : list) rt.register_function(r.address, kFunctions[r.function], r.name);
}
} // namespace

int main() {
    std::mt19937 rng(12);
    // The main executable (the direct tables' window starts with it), then an
    // overlay already in the window (the menu), then the one to install.
    std::vector<Registration> main_code, first, second;
    for (std::uint32_t a = 0x08804000u; a < 0x08804000u + 0x4000u; a += 4u)
        main_code.push_back({a, 0, "recomp_unit_main"});
    for (int i = 0; i < 20000; ++i)
        first.push_back({kWindow + (static_cast<std::uint32_t>(rng() % (kSize / 4u)) * 4u), static_cast<int>(rng() % 8u),
                         "recomp_unit_menu"});
    for (int i = 0; i < 60000; ++i) {
        std::uint32_t a = kWindow + (static_cast<std::uint32_t>(rng() % (kSize / 4u)) * 4u);
        if (i % 97 == 0) a += 2u;                      // unaligned: not in the direct tables
        if (i % 211 == 0) a = kWindow + kSize + 64u;   // past the window
        const bool unit = (i % 13) != 0;               // some not chainable (wrappers, HLE)
        second.push_back({a, static_cast<int>(rng() % 8u), unit ? "recomp_unit_battle" : "import_battle"});
    }
    // (a later registration over an earlier one of the same address)
    for (int i = 0; i < 2000; ++i) second.push_back(second[static_cast<std::size_t>(rng() % 50000u)]);
    for (int i = 0; i < 2000; ++i) second.back().function = (second.back().function + 1) % 8;

    Probe a, b;
    install(a, main_code);
    install(b, main_code);
    install(a, first);
    install(b, first);
    // A: as today's first install: the window cleared, the second registered.
    a.unregister_functions(kWindow, kWindow + kSize);
    install(a, second);
    // B: prepared before, then installed as a restore.
    std::vector<Runtime::CapturedRegistration> captured;
    Runtime::capture_registrations(&captured);
    install(b, second);
    Runtime::capture_registrations(nullptr);
    const std::uint64_t key = 0xA3D8F60BD768B4A8ull;
    if (captured.size() != second.size()) {
        std::printf("captured %zu of %zu registrations\n", captured.size(), second.size());
        return 1;
    }
    // (capturing changed nothing live: the window still holds the first overlay)
    for (const Registration &r : first)
        if (b.lookup_function(r.address) == nullptr) { std::printf("capturing changed the live tables\n"); return 1; }
    if (!b.adopt_parked(key, kWindow, kWindow + kSize, captured)) { std::printf("adopt_parked refused\n"); return 1; }
    if (b.adopt_parked(key, kWindow, kWindow + kSize, captured)) { std::printf("adopt_parked took a key twice\n"); return 1; }
    b.unregister_functions(kWindow, kWindow + kSize);
    if (!b.restore_functions(key)) { std::printf("restore_functions refused the prepared ones\n"); return 1; }
    int differ = 0, filled = 0;
    for (std::uint32_t addr = kWindow; addr < kWindow + kSize; addr += 4u) {
        const F fa = a.lookup_function(addr), fb = b.lookup_function(addr);
        const F ca = a.chain(addr), cb = b.chain(addr);
        if (fa != nullptr) ++filled;
        if (fa != fb || ca != cb) {
            if (differ++ < 5) std::printf("0x%08X: function %s, chain %s\n", addr, fa == fb ? "same" : "DIFFERS", ca == cb ? "same" : "DIFFERS");
        }
    }
    // and the main executable untouched in both
    for (const Registration &r : main_code)
        if (a.lookup_function(r.address) != b.lookup_function(r.address)) ++differ;
    std::printf("overlay prepare: %d slots in the window filled, %d differ\n", filled, differ);
    return differ == 0 && filled > 0 ? 0 : 1;
}
