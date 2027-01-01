// Choosing the CPU opponent's look (costume) in Quick Battle.
//
// How the game picks a fighter's look (docs/research/character-assets.md, section 6): each side of a battle
// has a record at 0x09AFB8A0 + 0x1060 * side, with the character id at +0x1058 and the costume at +0x1059.
// The battle turns those into an object row with 0x088FB934(character, costume, assist), which scans
// objentry.bin (0x08846CCC) and falls back to costume 1 when the pair has no row. A Quick Battle CPU's
// costume byte is 0xFF, so it always ends up as costume 1.
//
// Recognizing the CPU Select screen (docs/research/roster-and-save.md 1.5): the menu overlay is loaded (its
// first word, 0x089DD4C0, is 2), the select screen's layout row list exists, the select screen object
// (its +0x28 points at the workspace below) has 6 at +4 (CPU Select, its confirmation, or after a
// battle; 2 on Player Select), and the u16 at 0x08B8DAB4 (main BSS) isn't 1 (1 on Player Select; 0, or 4
// after a second battle, on CPU Select). Neither check alone works in every case, but together they do.
// Single words that were tried earlier followed the cursor or changed after a battle; they're still logged.
// Where the screen object is: menu heap memory, so not at a fixed address (0x09705540 in most sessions, but
// 0x09745580 in one of test 234's snapshots, and elsewhere with DLC model mods: test 332's and 334's logs).
// Five menu functions build a select screen (menu 0x08A80D8C(screen, ...)); each keeps it in its own state.
// The menu's scene object is at [0x08A87EAC] (menu data); the screen is found through it:
//   [[scene + 0x710 + 0x154] + 0x92C]: the build called at menu 0x08AA0F10 (its state at scene + 0x710 keeps a
//     block at +0x154, which keeps the screen at +0x92C); every select screen snapshot (z1, z2) has it so;
//   [[scene + 0x14C] + 0x920]: the build called at menu 0x08A87B28 (read from the code; no snapshot has it).
// A candidate counts only if its +0x28 points at a workspace whose layout row list starts 0, 1, 2.
// The screen's workspace (the one the public Chaos cheat writes into, at 0x097055C0 in most sessions): +0x608
// is the cursor's column and +0x60C its row in the 4 x 10 grid (both are needed), the cells start at +0x678 at
// row * 10 + column ({u16 flags, s16 sprite, s16 layout row, u16 level}), and the layout rows are at menu
// 0x08A864D0 (12 bytes each, character id at +8). On the stage screen the list is empty.
//
// Square on CPU Select steps through the highlighted character's looks: Normal, Alt 1, Alt 2, then the DLC
// looks that have a fighter row (costumes 1, 2, 3, 4..12, named as on Player Select), and around again. The
// choice is remembered per character. "LOOK : <name>" is drawn on the panel where Player Select shows the
// player's (platform/screen_text.hpp). A replace hook at the entry of 0x088FB934 (vita/perf/hooks.txt,
// vita/natives/d012_costume_hook.hpp) swaps the chosen costume in for a CPU fighter's 0xFF, then the game's
// own lookup runs. A DLC row whose model file is missing still falls back to costume 1 in the loader
// (0x08844FE4), the same as the game does on its own.
//
// MIT licence; see port-src/LICENSE.

#include "d012_costume.hpp"
#include "d012_replay_maths.hpp"
#include "d012_input.hpp"

#include "hle/hle_common.hpp"
#include "portablekit/hle_extension.hpp"
#include "state/save_state.hpp"
#include "psprecomp/runtime.hpp"

#if defined(__vita__)
#include "platform/screen_text.hpp"
#include "platform/vita_settings.hpp"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

extern "C" {
// Not 0 arms the hook (vita/natives/d012_costume_hook.hpp): how many characters
// have a look chosen, plus one while "Identical costumes" is on.
int d012_costume_choice = 0;
}

namespace d012::costume {
namespace {

constexpr std::uint32_t kSceCtrlReadBufferPositive = 0x1F803938u;
constexpr std::uint32_t kSquare = 0x8000u;
constexpr std::uint32_t kOverlayWord = 0x089DD4C0u;    // 2: the menu overlay is in
constexpr std::uint32_t kCursorWord = 0x08B977C4u;     // u16: follows the cursor (logged only)
constexpr std::uint32_t kSideA = 0x08B979F4u;          // u16: logged only (1 after a battle on CPU Select too)
constexpr std::uint32_t kSideB = 0x08B97B98u;          // u16: logged only (2 with the cursor on the player's)
constexpr std::uint32_t kPlayerPanel = 0x08B8DAB4u;    // u16: 1 on Player Select, 0 or 4 on CPU Select
constexpr std::uint32_t kMenuScene = 0x08A87EACu;     // menu data: -> the menu's scene object
// Where the scene keeps a select screen: {the block's field in the scene, the screen's field in the block}.
constexpr std::uint32_t kScreenHolders[][2] = {{0x710u + 0x154u, 0x92Cu}, {0x14Cu, 0x920u}};
// The game's same-look check, 0x088FB434(side), run as a battle is set up. For
// the other side it compares, by object row, its fighter with this side's
// fighter and assist, and its assist with this side's assist and fighter; on a
// match it gives the other side's one the next costume (1 -> 2 -> 3, else 1).
// Its lookups of 0x088FB934, by return address: the replacement costume for a
// fighter (s2 the row being replaced) and for an assist (the same); this side's
// assist looked up as a fighter, and the other side's assist looked up as a
// fighter, to compare. "Identical costumes" makes each a no-op: a replacement
// is the row's own costume, a comparison looks up character 0 (-1, no row).
constexpr std::uint32_t kSameFighterReplace = 0x088FB4CCu;
constexpr std::uint32_t kSameAssistReplace = 0x088FB578u;
constexpr std::uint32_t kAssistAsFighter = 0x088FB508u;
constexpr std::uint32_t kOtherAssistAsFighter = 0x088FB590u;
// The side record's builder: the lookup's caller then stores its s1 as the record's costume (+0x1059).
// Changing only the lookup left the VS screen's portrait at the default, so it may read the record instead.
constexpr std::uint32_t kRecordBuilderCall = 0x088FA3D8u;
constexpr std::uint32_t kLayout = 0x08A864D0u;         // menu: layout rows of 12 bytes, character id at +8
constexpr std::uint32_t kObjentryHeader = 0x089D4968u; // -> header -> {?, count, rows of 68 bytes}
constexpr std::uint32_t kRamMask = 0x03FFFFFFu;
constexpr int kChaos = 0x17;                            // no looks (the game's own special case)

// Where Player Select draws "LOOK : DLC 6", in screen pixels (960x544):
// "LOOK" in a bold serif, the colon and the value in the game's font.
constexpr int kLabelX = 288, kColonX = 367, kValueX = 382, kLabelBaseline = 176;
// Sizes as requested from the font scaler; they come out matching Player Select's 16 and 15.5 pixel capitals.
constexpr float kLabelCap = 20.0f, kValueCap = 16.5f;
// Its button prompt at the top right ("[square] Look"): a dark badge, then the
// word in dark blue, without a shadow.
constexpr int kPromptBadgeX = 871, kPromptBadgeY = 31, kPromptTextX = 890, kPromptBaseline = 38;
constexpr float kPromptBadgeSize = 20.0f, kPromptCap = 14.0f;
constexpr std::uint32_t kPromptInk = 0xFF482C28u;    // 0xAABBGGRR: rgb(40, 44, 72)
constexpr std::uint32_t kBadgeDisc = 0xFF462E2Cu;    // rgb(44, 46, 70)
constexpr std::uint32_t kBadgeMark = 0xFFF0E6E6u;    // rgb(230, 230, 240)
// Player Select's line, measured on the user's screenshot: "LOOK" a pale
// lavender (rgb 197, 208, 248 at the stems) and the look white, each over a
// near-black drop shadow two pixels right and two down (soft under LOOK, hard
// under the look).
constexpr std::uint32_t kLabelInk = 0xFFF8D0C5u;     // rgb(197, 208, 248)
constexpr std::uint32_t kLabelShadow = 0xFF1C1010u;  // rgb(16, 16, 28)
// The game's sound effect call (main 0x088D4BF4(id), id < 41; the select
// screen plays 0 when the cursor moves). Played for Square on CPU Select, at
// the next pad read; D012_LOOK_SOUND (env.txt) picks another id, -1 none.
constexpr std::uint32_t kPlaySound = 0x088D4BF4u;

std::array<std::int8_t, 64> g_look{};   // per character: 0 the game's own (Normal), else the costume
std::uint32_t g_last_buttons = 0u;
std::uint32_t g_logged = 0xFFFFFFFFu;
bool g_label = false;
bool g_sound_pending = false;  // Square changed a look: the game's sound at the next pad read
std::atomic<bool> g_identical{true};   // "Identical costumes": the game's same-look check off

void count_choices() {
    int chosen = 0;
    for (const std::int8_t look : g_look) chosen += look > 1 ? 1 : 0;
    d012_costume_choice = chosen + (g_identical.load() ? 1 : 0);
}

// The costumes `character` has a fighter row for, a bit each, as 0x08846CCC
// tests a row: character byte +6, costume byte +7, assist bit 3 of +8 clear,
// a name at +36 that starts "P_" and does not end "_W".
template <typename Read8, typename Read32> std::uint32_t looks(Read8 u8, Read32 u32, int character) {
    const std::uint32_t header = u32(kObjentryHeader);
    if (header < 0x08800000u || header >= 0x0C000000u) return 0u;
    const std::uint32_t block = u32(header);
    if (block < 0x08800000u || block >= 0x0C000000u) return 0u;
    const std::uint32_t count = u32(block + 4u);
    if (count > 8192u) return 0u;
    std::uint32_t have = 0u;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t row = block + 8u + i * 68u;
        if (static_cast<std::int8_t>(u8(row + 6u)) != character) continue;
        if ((u8(row + 8u) & 8u) != 0u) continue;
        const std::uint32_t name = row + 36u;
        if (u8(name) != 'P' || u8(name + 1u) != '_') continue;
        std::uint32_t length = 0;
        while (length < 31u && u8(name + length) != 0u) ++length;
        if (length >= 2u && u8(name + length - 2u) == '_' && u8(name + length - 1u) == 'W') continue;
        const int costume = static_cast<std::int8_t>(u8(row + 7u));
        if (costume >= 1 && costume <= 12) have |= 1u << costume;
    }
    return have | 2u;   // (Normal, costume 1, always: the game falls back to it)
}

// The game's names for the looks (Player Select's "LOOK" line).
std::string look_name(int costume) {
    if (costume <= 1) return "Normal";
    if (costume <= 3) return "Alt " + std::to_string(costume - 1);
    return "DLC " + std::to_string(costume - 3);
}

// What the select screen's memory says, for the decision and for the log.
struct Screen {
    std::uint32_t overlay = 0u;
    unsigned step = 0u;      // (the cursor word, for the log)
    unsigned side_a = 0u, side_b = 0u, panel = 0u, phase = 0u;
    bool cpu = false;        // CPU Select or its confirmation
    std::uint32_t screen = 0u;   // the select screen object, 0 when none was found
    unsigned list[3] = {};
    std::uint32_t column = 0u, grid_row = 0u, cell = 0u;
    unsigned flags = 0u;
    int row = -1;
    int character = -1;   // the highlighted character on CPU Select or its confirmation, else -1
};

template <typename Read16, typename Read32> Screen read_screen(Read16 load16, Read32 load32) {
    Screen s;
    s.overlay = load32(kOverlayWord);
    if (s.overlay != 2u) return s;
    s.step = load16(kCursorWord);
    s.side_a = load16(kSideA);
    s.side_b = load16(kSideB);
    s.panel = load16(kPlayerPanel);
    // The select screen (+4: 2 Player Select, 6 CPU Select) and its workspace.
    const auto ram = [](std::uint32_t a) { return a >= 0x08800000u && a < 0x0C000000u; };
    const std::uint32_t scene = load32(kMenuScene);
    std::uint32_t screen = 0u, w = 0u;
    for (const auto &holder : kScreenHolders) {
        if (!ram(scene)) break;
        const std::uint32_t block = load32(scene + holder[0]);
        if (!ram(block)) continue;
        const std::uint32_t candidate = load32(block + holder[1]);
        if (!ram(candidate)) continue;
        const std::uint32_t workspace = load32(candidate + 0x28u);
        if (!ram(workspace) || load32(workspace + 0x628u) != 0x00010000u || load16(workspace + 0x62Cu) != 2u) continue;
        screen = candidate;
        w = workspace;
        break;
    }
    s.screen = screen;
    if (screen == 0u) return s;
    s.phase = load32(screen + 4u);
    // The screen's list of layout rows starts 0, 1, 2 (roster-and-save.md 1.5).
    for (unsigned i = 0; i < 3u; ++i) s.list[i] = load16(w + 0x628u + 2u * i);
    s.column = load32(w + 0x608u);
    s.grid_row = load32(w + 0x60Cu);
    if (s.column >= 10u || s.grid_row >= 4u) return s;
    s.cell = s.grid_row * 10u + s.column;
    const std::uint32_t at = w + 0x678u + 8u * s.cell;
    s.flags = load16(at);
    s.row = static_cast<std::int16_t>(load16(at + 4u));
    if (s.phase != 6u || s.panel == 1u) return s;   // Player Select
    if (s.list[0] != 0u || s.list[1] != 1u || s.list[2] != 2u || s.flags == 0u) return s;
    if (s.row < 0 || s.row >= 32) return s;   // (32: the Random cell)
    const auto character = static_cast<std::int16_t>(load16(kLayout + 12u * static_cast<std::uint32_t>(s.row) + 8u));
    if (character <= 0 || character >= 64 || character == kChaos) return s;
    s.cpu = true;
    s.character = character;
    return s;
}

template <typename Read16, typename Read32> int highlighted(Read16 load16, Read32 load32, unsigned &step) {
    const Screen s = read_screen(load16, load32);
    step = s.step;
    return s.character;
}

void show(int character) {
#if defined(__vita__)
    namespace text = portablekit::screen_text;
    const int costume = g_look[static_cast<std::size_t>(character)];
    text::Style label;
    label.cap_height = kLabelCap;
    label.ink = kLabelInk;
    label.face = text::Face::serif_bold;
    label.shade = kLabelShadow;
    label.shade_strength = 235u;
    label.shadow_dx = 2;
    label.shadow_dy = 2;
    label.shadow_blur = 1;
    text::Style value;
    value.cap_height = kValueCap;
    value.shade = kLabelShadow;
    value.shade_strength = 255u;
    value.shadow_dx = 2;
    value.shadow_dy = 2;
    value.shadow_blur = 0;
    bool drawn = text::set(0, "LOOK", kLabelX, kLabelBaseline, label);
    drawn = text::set(1, ":", kColonX, kLabelBaseline, value) && drawn;
    drawn = text::set(2, look_name(costume), kValueX, kLabelBaseline, value) && drawn;
    text::Style badge;
    badge.badge = text::Badge::square;
    badge.cap_height = kPromptBadgeSize;
    badge.ink = kBadgeMark;
    badge.shade = kBadgeDisc;
    badge.shade_strength = 255u;
    text::set(3, "", kPromptBadgeX, kPromptBadgeY, badge);
    text::Style prompt;
    prompt.cap_height = kPromptCap;
    prompt.ink = kPromptInk;
    prompt.shade_strength = 0u;
    drawn = text::set(4, "Look", kPromptTextX, kPromptBaseline, prompt) && drawn;
    static bool reported = false;
    if (!reported && !drawn) {
        reported = true;
        std::cout << "[costume] the label has no pixels (the font is not ready?)" << std::endl;
    }
    g_label = true;
#else
    (void)character;
#endif
}

void hide() {
#if defined(__vita__)
    if (!g_label) return;
    for (int slot = 0; slot < 5; ++slot) portablekit::screen_text::clear(slot);
    g_label = false;
#endif
}

int look_sound() {
    static const int id = [] {
        const char *text = std::getenv("D012_LOOK_SOUND");
        return text != nullptr && *text != '\0' ? std::atoi(text) : 0;
    }();
    return id;
}

} // namespace

void install(portablekit::HleRegistrar &hle) {
    static bool installed = false;
    if (installed) return;
    installed = true;
    portablekit::save_state::add({"costumes", 1u, [](portablekit::save_state::Archive &a) {
        a(g_look);
        replay_maths::state(a);   // (here, so that states need no part more)
        if (a.reading()) count_choices();
    }});
#if defined(__vita__)
    portablekit::vita::settings::add({"game.identical_costumes", "Identical costumes",
                                      "On: fighters and assists may look exactly alike. Off: the game gives one of "
                                      "them another costume.",
                                      [] { return g_identical.load(); },
                                      [](bool on) {
                                          g_identical.store(on);
                                          count_choices();
                                      }});
#endif
    count_choices();
    const portablekit::HleFunction previous = hle.bound_function("sceCtrl", kSceCtrlReadBufferPositive);
    if (!previous) {
        std::cerr << "[costume] sceCtrlReadBufferPositive is not bound; Square cannot pick the CPU's look\n";
        return;
    }
    // The read itself, after the game's sound for the last Square if there is one.
    static portablekit::HleFunction read;
    read = [previous](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
        const std::uint32_t buffer = ctx.gpr[4];
        const std::uint32_t count = std::clamp<std::uint32_t>(ctx.gpr[5], 1u, 64u);
        previous(rt, ctx);
        const std::uint32_t buttons = input::current().player1.buttons;
        const bool pressed = (buttons & kSquare) != 0u && (g_last_buttons & kSquare) == 0u;
        g_last_buttons = buttons;
        psprecomp::GuestMemory &memory = rt.memory();
        const Screen screen = read_screen([&memory](std::uint32_t a) { return memory.load16(a); },
                                          [&memory](std::uint32_t a) { return memory.load32(a); });
        const int character = screen.character;
        if (character < 0) {
            hide();
            return;
        }
        if (screen.cpu && buffer != 0u) {
            // Square is this choice's on CPU Select: the game does not see it (it
            // would change the player's own look).
            for (std::uint32_t i = 0; i < count; ++i) {
                const std::uint32_t at = buffer + i * 16u + 4u;
                memory.store32(at, memory.load32(at) & ~kSquare);
            }
        }
        if (pressed && screen.cpu) {
            const std::uint32_t have = looks([&memory](std::uint32_t a) { return memory.load8(a); },
                                             [&memory](std::uint32_t a) { return memory.load32(a); }, character);
            std::int8_t &look = g_look[static_cast<std::size_t>(character)];
            int next = look <= 1 ? 2 : look + 1;
            while (next <= 12 && ((have >> next) & 1u) == 0u) ++next;
            look = static_cast<std::int8_t>(next > 12 ? 0 : next);
            count_choices();
            std::cout << "[costume] CPU character " << character << ": " << look_name(look) << " (costume "
                      << (look > 1 ? look : 1) << ")" << std::endl;
            g_sound_pending = look_sound() >= 0;
        }
        show(character);
    };
    hle.bind("sceCtrl", kSceCtrlReadBufferPositive, [](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
        if (!g_sound_pending) {
            read(rt, ctx);
            return;
        }
        // The sound first, in the game's own thread, then the read with its
        // own arguments (the call leaves ctx at the import's return address).
        g_sound_pending = false;
        const std::uint32_t a0 = ctx.gpr[4], a1 = ctx.gpr[5];
        psprecomp::Runtime *runtime = &rt;
        portablekit::hle_extension::call_guest(ctx, kPlaySound, {static_cast<std::uint32_t>(look_sound())},
                                               [runtime, a0, a1](psprecomp::AllegrexContext &back, std::uint32_t) {
                                                   back.gpr[4] = a0;
                                                   back.gpr[5] = a1;
                                                   read(*runtime, back);
                                               });
    });
    std::cout << "[costume] Square on CPU Select picks the CPU's look (test 239)" << std::endl;
}

} // namespace d012::costume

// The hook at 0x088FB934 (vita/natives/d012_costume_hook.hpp): 0 = go on with
// the game's code, the costume argument (a1) perhaps swapped.
extern "C" int d012_costume_resolve(psprecomp::AllegrexContext *ctx, std::uint8_t *ram) {
    using namespace d012::costume;
    const auto character = static_cast<std::int32_t>(ctx->gpr[4]);
    const std::uint32_t costume_in = ctx->gpr[5] & 0xFFu, assist = ctx->gpr[6] & 0xFFu;
    const std::uint32_t caller = ctx->gpr[31];
    // "Identical costumes": the same-look check changes nothing.
    if (g_identical.load(std::memory_order_relaxed)) {
        if (caller == kSameFighterReplace || caller == kSameAssistReplace) {
            const std::uint32_t row = ctx->gpr[18];
            ctx->gpr[5] = static_cast<std::uint32_t>(static_cast<std::int8_t>(ram[(row + 7u) & kRamMask]));
            std::cout << "[costume] same-look check: character " << character << " keeps costume " << ctx->gpr[5]
                      << (assist != 0u ? " (assist)" : "") << std::endl;
            return 0;
        }
        if (caller == kAssistAsFighter || caller == kOtherAssistAsFighter) {
            ctx->gpr[4] = 0u;
            return 0;
        }
    }
    if (assist != 0u || character <= 0 || character >= 64) return 0;
    const int look = g_look[static_cast<std::size_t>(character)];
    if (look <= 1) return 0;
    // The CPU: costume 0xFF (a player's costume is explicit).
    if (costume_in != 0xFFu) return 0;
    const int costume = look;
    const auto u8 = [ram](std::uint32_t a) { return ram[a & kRamMask]; };
    const auto u32 = [ram](std::uint32_t a) {
        std::uint32_t value;
        std::memcpy(&value, ram + (a & kRamMask), 4);
        return value;
    };
    if (((looks(u8, u32, character) >> costume) & 1u) == 0u) return 0;
    ctx->gpr[5] = static_cast<std::uint32_t>(costume);
    // The record keeps the look too (for whatever reads it, the portrait perhaps).
    if (caller == kRecordBuilderCall && (ctx->gpr[17] & 0xFFu) == 0xFFu) ctx->gpr[17] = static_cast<std::uint32_t>(costume);
    const std::uint32_t key = static_cast<std::uint32_t>(character) << 8 | static_cast<std::uint32_t>(costume);
    if (key != g_logged) {
        g_logged = key;
        std::cout << "[costume] CPU character " << character << " loads in " << look_name(costume) << " (costume "
                  << costume << "), asked from 0x" << std::hex << caller << std::dec << std::endl;
    }
    return 0;
}
