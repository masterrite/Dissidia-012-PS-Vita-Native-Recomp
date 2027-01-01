// Model matrices passed straight to the renderer.
//
// The game's model drawer, 0x089B2DE8, writes each bone matrix and each model's world matrix into the display
// list as GE commands: one index command (BOFS 0x2A with the bone's first slot, or WORLDN 0x3A with 0) and
// twelve data commands (BONE 0x2B, WORLD 0x3B). Each data word is the command in the top byte and the float's
// top three bytes below it, so the float is cut to the GE's 24 bits. The list reader then has to run those
// 13 words through its whole loop one at a time.
//
// With the bypass, the same 13 words hold a port marker (a NOP the reader recognizes) and the twelve floats,
// already cut to 24 bits (bits & 0xFFFFFF00). The reader copies them into its matrix in one go
// (PortableKit/host/gpu/ge_state.cpp, GeState::kMatrixTag). The block keeps its size and position, so the
// list pointer, the space checks and every address the game keeps into the list are unchanged, and so are
// the registers the game's code leaves (the last three data words in t2-t4 are still made the old way).
//
// The marker word is command 0 (NOP) with data (kMatrixTag << 16) | (kind << 15) | number. kind is 0 for bone
// matrices (number = what the BOFS word held) and 1 for the world matrix (number = what WORLDN held).
//
// vita/apply_hot_natives.py splices the two calls below into the generated 0x089B2DE8, at the bone loop
// (0x089B3E80) and the world matrix (0x089B3D04); the hand-written drawer (d012_native_draw.hpp) calls them
// at the same points. A call returns false without writing anything for an address that isn't 4-aligned or
// a number that doesn't fit, and the code makes the commands as usual.
//
// Bone matrices drawn through sub-lists (bit 17 of the submesh's +40: 12 BONE words and a RET, run with CALL
// after a BOFS in the main list) have no index word to carry a marker, so their 12 words hold a bone run
// instead: a NOP whose data is kBoneRunTag << 16, then the 12 values packed three bytes each (the floats' top
// 24 bits, little-endian, in 9 words), then two zero words. The reader stores them at the bone index the
// BOFS before the CALL set, exactly as the 12 BONE commands would; the game's RET follows as before.
#pragma once

#include "psprecomp/corpus_abi.hpp"

#include <cstdint>

namespace d012 {
namespace bypass {

inline constexpr std::uint32_t kMatrixTag = 0xA6u;   // = portablekit::gpu::GeState::kMatrixTag
inline constexpr std::uint32_t kBoneRunTag = 0xA7u;  // = portablekit::gpu::GeState::kBoneRunTag
inline constexpr std::uint32_t kKindBones = 0u, kKindWorld = 1u;

[[nodiscard]] constexpr std::uint32_t marker(std::uint32_t kind, std::uint32_t number) noexcept {
    return (kMatrixTag << 16u) | (kind << 15u) | number;
}

// The twelve words of a 3x4 matrix taken from a 4x4 (skipping each row's fourth float), in the order the
// game writes them.
inline constexpr std::uint8_t kFrom[12] = {0, 4, 8, 16, 20, 24, 32, 36, 40, 48, 52, 56};

// Writes the 12 floats at `list`, and leaves t2-t4 the way the game's lwr sequence does (command in the top
// byte, then the float's top three bytes, for the last three words).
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

// The bone loop's block (0x089B3E80). `sublist` is the loop's mode (s2; nonzero means the bones go to a
// sub-list as a bone run and the RET written after it). `list` is where the twelve BONE words go; in the
// normal mode the BOFS word is the one before it. `matrix` is the bone's 4x4 (204(sp)), `number` the BOFS
// word's data (s3).
template <typename View>
[[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE bool bones(const View &memory, std::uint32_t sublist, std::uint32_t list,
                                                      std::uint32_t matrix, std::uint32_t number, std::uint32_t &t2,
                                                      std::uint32_t &t3, std::uint32_t &t4) {
    if (sublist != 0u) {   // a bone run: the BOFS before the CALL numbers it
        if (((list | matrix) & 3u) != 0u) return false;
        std::uint32_t f[12];
        for (unsigned k = 0; k < 12u; ++k) f[k] = memory.aot_load32(matrix + kFrom[k]);
        std::uint32_t packed[9]{};
        for (unsigned k = 0; k < 12u; ++k)
            for (unsigned b = 0; b < 3u; ++b) {
                const unsigned at = 3u * k + b;
                packed[at / 4u] |= ((f[k] >> (8u + 8u * b)) & 0xFFu) << (8u * (at % 4u));
            }
        memory.aot_store32(list, kBoneRunTag << 16u);
        for (unsigned j = 0; j < 9u; ++j) memory.aot_store32(list + 4u + 4u * j, packed[j]);
        memory.aot_store32(list + 40u, 0u);
        memory.aot_store32(list + 44u, 0u);
        t2 = (0x2Bu << 24u) | (f[9] >> 8u);
        t3 = (0x2Bu << 24u) | (f[10] >> 8u);
        t4 = (0x2Bu << 24u) | (f[11] >> 8u);
        return true;
    }
    if (((list | matrix) & 3u) != 0u || number > 0x7FFFu) return false;
    memory.aot_store32(list - 4u, marker(kKindBones, number));
    floats(memory, list, matrix, 0x2Bu, t2, t3, t4);
    return true;
}

// The world matrix's block (0x089B3D04). `list` is where the WORLDN word goes, `matrix` the 4x4, and
// `number_word` the WORLDN word the game was about to store (0x3A000000).
template <typename View>
[[nodiscard]] PSPRECOMP_CORPUS_FORCEINLINE bool world(const View &memory, std::uint32_t list, std::uint32_t matrix,
                                                      std::uint32_t number_word, std::uint32_t &t2,
                                                      std::uint32_t &t3, std::uint32_t &t4) {
    const std::uint32_t number = number_word & 0x00FFFFFFu;
    if (((list | matrix) & 3u) != 0u || (number_word >> 24u) != 0x3Au || number > 0x7FFFu) return false;
    memory.aot_store32(list, marker(kKindWorld, number));
    floats(memory, list + 4u, matrix, 0x3Bu, t2, t3, t4);
    return true;
}

} // namespace bypass
} // namespace d012
