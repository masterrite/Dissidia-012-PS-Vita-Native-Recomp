// The CPU opponent's costume (test 230).
//
// How the game keys a fighter's look (docs/research/character-assets.md,
// section 6): each side of a battle has a record at 0x09AFB8A0 + 0x1060 * side
// whose +0x1058 is the character id and +0x1059 the costume; the battle turns
// them into an object row with 0x088FB934(character, costume, assist), which
// scans objentry.bin (0x08846CCC) and falls back to costume 1 when the pair has
// no row. A Quick Battle CPU's costume byte is 0xFF (seen in every battle
// snapshot of tests 227 and 228: "1e ff 10 01", "1b ff 0c 01", ...), so it
// always ends up in costume 1.
//
// Here Square, pressed while the menu overlay is in (its first word, at
// 0x089DD4C0, is 2; the battle overlay's is 1), steps a choice: 0 is the
// game's own, and choice k is the k-th other costume the character has a
// fighter row for: 2P, 3P, then the DLC costumes (4..12) that have rows,
// round again. Manikins (costume 0) are skipped. A replace hook at the entry of
// 0x088FB934 (vita/perf/hooks.txt; vita/natives/d012_costume_hook.hpp) swaps
// the costume argument when it is the CPU's 0xFF, for a fighter (not an
// assist), and the choice is not 0; then the game's own lookup runs. A DLC row
// whose model file is missing still falls back to costume 1 in the loader
// (0x08844FE4), as the game does for itself.
//
// Not known yet: which menu screen Square is pressed on (it counts in every
// menu, and the game's own use of Square is left alone), and whether the
// opponent preview on the selection screen goes through 0x088FB934 too. The
// log says every change and every swap, with the caller.
//
// MIT licence; see port-src/LICENSE.

#include "d012_costume.hpp"
#include "d012_input.hpp"

#include "hle/hle_common.hpp"
#include "psprecomp/runtime.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>

extern "C" {
// The choice: 0 the game's own; read by the hook's guard.
int d012_costume_choice = 0;
}

namespace d012::costume {
namespace {

constexpr std::uint32_t kSceCtrlReadBufferPositive = 0x1F803938u;
constexpr std::uint32_t kSquare = 0x8000u;
constexpr std::uint32_t kOverlayWord = 0x089DD4C0u;   // 2: the menu overlay is in
constexpr std::uint32_t kObjentryHeader = 0x089D4968u; // -> header -> {?, count, rows of 68 bytes}
constexpr std::uint32_t kRamMask = 0x03FFFFFFu;
constexpr int kChoices = 12;                            // 0, then up to 11 others (2, 3, 4..12)

std::uint32_t g_last_buttons = 0u;
std::uint32_t g_logged = 0xFFFFFFFFu;

std::uint8_t u8(const std::uint8_t *ram, std::uint32_t address) { return ram[address & kRamMask]; }
std::uint32_t u32(const std::uint8_t *ram, std::uint32_t address) {
    std::uint32_t value;
    std::memcpy(&value, ram + (address & kRamMask), 4);
    return value;
}

// The costumes the character has a fighter row for, as 0x08846CCC tests a row:
// character byte +6, costume byte +7, assist bit 3 of +8 clear, a name at +36
// that starts "P_" and does not end "_W". In order 2, 3, 4..12 (1 is the
// game's own choice; 0, the manikin, is left out).
int costumes(const std::uint8_t *ram, int character, std::array<int, 16> &out) {
    const std::uint32_t header = u32(ram, kObjentryHeader);
    if (header < 0x08800000u || header >= 0x0A000000u) return 0;
    const std::uint32_t block = u32(ram, header);
    if (block < 0x08800000u || block >= 0x0A000000u) return 0;
    const std::uint32_t count = u32(ram, block + 4u);
    if (count > 8192u) return 0;
    std::uint32_t have = 0u;   // bit c: costume c has a row
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t row = block + 8u + i * 68u;
        if (static_cast<std::int8_t>(u8(ram, row + 6u)) != character) continue;
        if ((u8(ram, row + 8u) & 8u) != 0u) continue;
        const std::uint32_t name = row + 36u;
        if (u8(ram, name) != 'P' || u8(ram, name + 1u) != '_') continue;
        std::uint32_t length = 0;
        while (length < 31u && u8(ram, name + length) != 0u) ++length;
        if (length >= 2u && u8(ram, name + length - 2u) == '_' && u8(ram, name + length - 1u) == 'W') continue;
        const int costume = static_cast<std::int8_t>(u8(ram, row + 7u));
        if (costume >= 0 && costume < 16) have |= 1u << costume;
    }
    int n = 0;
    for (int c = 2; c < 16; ++c)
        if ((have >> c) & 1u) out[n++] = c;
    return n;
}

} // namespace

void install(portablekit::HleRegistrar &hle) {
    static bool installed = false;
    if (installed) return;
    installed = true;
    const portablekit::HleFunction previous = hle.bound_function("sceCtrl", kSceCtrlReadBufferPositive);
    if (!previous) {
        std::cerr << "[costume] sceCtrlReadBufferPositive is not bound; Square cannot pick the CPU's costume\n";
        return;
    }
    hle.bind("sceCtrl", kSceCtrlReadBufferPositive, [previous](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
        previous(rt, ctx);
        const std::uint32_t buttons = input::current().player1.buttons;
        const bool pressed = (buttons & kSquare) != 0u && (g_last_buttons & kSquare) == 0u;
        g_last_buttons = buttons;
        if (!pressed || rt.memory().load32(kOverlayWord) != 2u) return;
        d012_costume_choice = (d012_costume_choice + 1) % kChoices;
        std::cout << "[costume] Square: the next CPU fighter's costume is "
                  << (d012_costume_choice == 0 ? std::string("the game's own (1P)")
                                               : "choice " + std::to_string(d012_costume_choice) +
                                                     " (2P, 3P, the DLC costumes it has, in turn)")
                  << std::endl;
    });
    std::cout << "[costume] Square in the menus picks the CPU opponent's costume (test 230)" << std::endl;
}

} // namespace d012::costume

// The hook at 0x088FB934 (vita/natives/d012_costume_hook.hpp): 0 = go on with
// the game's code, the costume argument (a1) perhaps swapped.
extern "C" int d012_costume_resolve(psprecomp::AllegrexContext *ctx, std::uint8_t *ram) {
    using namespace d012::costume;
    const int choice = d012_costume_choice;
    const auto character = static_cast<std::int32_t>(ctx->gpr[4]);
    if (choice == 0 || (ctx->gpr[5] & 0xFFu) != 0xFFu || (ctx->gpr[6] & 0xFFu) != 0u || character <= 0 ||
        character >= 64)
        return 0;
    std::array<int, 16> list{};
    const int n = costumes(ram, character, list);
    if (n == 0) return 0;
    const int costume = list[static_cast<std::size_t>((choice - 1) % n)];
    ctx->gpr[5] = static_cast<std::uint32_t>(costume);
    const std::uint32_t key = static_cast<std::uint32_t>(character) << 16 | static_cast<std::uint32_t>(costume) << 8 |
                              static_cast<std::uint32_t>(choice);
    if (key != g_logged) {
        g_logged = key;
        std::cout << "[costume] CPU character " << character << ": costume " << costume << " (choice " << choice
                  << " of " << n << " others), asked from 0x" << std::hex << ctx->gpr[31] << std::dec << std::endl;
    }
    return 0;
}
