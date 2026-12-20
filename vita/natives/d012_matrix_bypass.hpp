// Bypass: model matrices (plan.md's main project, test 283).
//
// The game's model drawer, 0x089B2DE8, puts each bone's matrix and each model's world matrix into the display
// list as GE commands: a number command (BOFS 0x2A with the bone's first slot, WORLDN 0x3A with 0) and twelve
// data commands (BONE 0x2B, WORLD 0x3B), each data word the command in its top byte and the float's top three
// bytes below it (made by lwr from the float's address + 1: the float truncated to the GE's 24 bits). The
// list reader then takes those 13 words one at a time through its whole loop.
//
// With the bypass on, the same 13 words hold a port marker (a NOP the reader knows) and the twelve floats
// themselves, already truncated as the GE's 24 bits keep them (bits & 0xFFFFFF00): the reader copies them into
// its matrix in one step (PortableKit/host/gpu/ge_state.cpp, GeState::kMatrixTag). The block keeps its size
// and its place, so the list pointer, the room checks and every address the game keeps into the list stay as
// the game has them, and the registers the game's code leaves are the same (the last three data words, which
// stay in t2-t4, are made as before).
//
// The marker word: command 0 (NOP), data (kMatrixTag << 16) | (kind << 15) | number, where kind is 0 for
// bone matrices (number: what the BOFS word held) and 1 for the world matrix (number: what WORLDN held).
//
// vita/apply_hot_natives.py splices the two calls below into the generated 0x089B2DE8 around its two blocks
// (the bone loop at 0x089B3E80, the world matrix at 0x089B3D04); when a call returns false, which it does with
// the switch off, an address not 4-aligned, or a number that does not fit, it has written nothing and the
// generated code that follows makes the commands as before. The bone matrices of a model drawn through
// sub-lists (bit 17 of the submesh's +40: BONE words and a RET, called with CALL) are left as commands: their
// blocks have no number word to carry a marker.
#pragma once

#include "psprecomp/corpus_abi.hpp"

#include <atomic>
#include <cstdint>

namespace d012 {

// "Bypass: model matrices": defined in port-src/port/host/d012_camera.cpp; this weak one (off) is for the
// difftest and the tests, which link no port.
[[gnu::weak]] std::atomic<bool> g_model_bypass_on{false};

namespace bypass {

// (test 284) What the two calls did, for the [bypass] line (PortableKit/host/bench/pmu.cpp defines these; weak
// declarations, so the tests and the difftest, which link no pmu.cpp, see null): [0] bone blocks as floats,
// [1] as commands with the switch off, [2] as commands for an address or number, [3] bone blocks in sub-lists
// (left as commands), [4]-[6] world blocks as [0]-[2]. And the switch's address as the generated code sees it,
// against the menu's (test 283 saw blocks with the switch off).
} // namespace bypass
} // namespace d012
extern "C" [[gnu::weak]] unsigned int d012_bypass_counts[8];
extern "C" [[gnu::weak]] const void *d012_bypass_switch;
namespace d012 {
namespace bypass {

PSPRECOMP_CORPUS_FORCEINLINE void tally(unsigned which) noexcept {
    if (d012_bypass_counts != nullptr) __atomic_fetch_add(&d012_bypass_counts[which], 1u, __ATOMIC_RELAXED);
}

inline constexpr std::uint32_t kMatrixTag = 0xA6u;   // = portablekit::gpu::GeState::kMatrixTag
inline constexpr std::uint32_t kKindBones = 0u, kKindWorld = 1u;

[[nodiscard]] constexpr std::uint32_t marker(std::uint32_t kind, std::uint32_t number) noexcept {
    return (kMatrixTag << 16u) | (kind << 15u) | number;
}

// The twelve words of a 3x4 matrix read from a 4x4 (rows of four floats, the fourth of each row skipped), in
// the order the game writes them.
inline constexpr std::uint8_t kFrom[12] = {0, 4, 8, 16, 20, 24, 32, 36, 40, 48, 52, 56};

// Writes the floats at `list` (12 words) and leaves t2-t4 as the game's lwr sequence does (command in the top
// byte, then the float's top three bytes: the last three words).
template <typename View>
PSPRECOMP_CORPUS_FORCEINLINE void floats(const View &memory, std::uint32_t list, std::uint32_t matrix,
                                         std::uint32_t command, std::uint32_t &t2, std::uint32_t &t3,
                                         std::uint32_t &t4) {
    std::uint32_t f[12];
    for (unsigned k = 0; k < 12u; ++k) f[k] = memory.aot_load32(matrix + kFrom[k]);
    for (unsigned k = 0; k < 12u; ++k) memory.aot_store32(list + 4u * k, f[k] & 0xFFFFFF00u);
    t2 = (command << 24u) | (f[9] >> 8u);
    t3 = (command << 24u) | (f[10] >> 8u);
    t4 = (command << 24u) | (f[11] >> 8u);
}

// The bone loop's block (0x089B3E80): `sublist` the loop's mode (s2: nonzero, the bones go to a sub-list as
// 12 BONE words and a RET, left as they are), `list` where the twelve BONE words go (in the normal mode the
// BOFS word the loop wrote is the word before it), `matrix` the bone's 4x4 (204(sp)), `number` the BOFS word's
// data (s3).
template <typename View>
[[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE bool bones(const View &memory, std::uint32_t sublist, std::uint32_t list,
                                                      std::uint32_t matrix, std::uint32_t number, std::uint32_t &t2,
                                                      std::uint32_t &t3, std::uint32_t &t4) {
    if (&d012_bypass_switch != nullptr) d012_bypass_switch = &g_model_bypass_on;
    if (sublist != 0u) {
        tally(3u);
        return false;
    }
    if (!g_model_bypass_on.load(std::memory_order_relaxed)) {
        tally(1u);
        return false;
    }
    if (((list | matrix) & 3u) != 0u || number > 0x7FFFu) {
        tally(2u);
        return false;
    }
    tally(0u);
    memory.aot_store32(list - 4u, marker(kKindBones, number));
    floats(memory, list, matrix, 0x2Bu, t2, t3, t4);
    return true;
}

// The world matrix's block (0x089B3D04): `list` the WORLDN word's place, `matrix` the 4x4, `number_word` the
// WORLDN word the game was about to store (0x3A000000).
template <typename View>
[[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE bool world(const View &memory, std::uint32_t list, std::uint32_t matrix,
                                                      std::uint32_t number_word, std::uint32_t &t2,
                                                      std::uint32_t &t3, std::uint32_t &t4) {
    const std::uint32_t number = number_word & 0x00FFFFFFu;
    if (!g_model_bypass_on.load(std::memory_order_relaxed)) {
        tally(5u);
        return false;
    }
    if (((list | matrix) & 3u) != 0u || (number_word >> 24u) != 0x3Au || number > 0x7FFFu) {
        tally(6u);
        return false;
    }
    tally(4u);
    memory.aot_store32(list, marker(kKindWorld, number));
    floats(memory, list + 4u, matrix, 0x3Bu, t2, t3, t4);
    return true;
}

} // namespace bypass
} // namespace d012
